/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "record.h"
#include "cam.h"
#include "convert.h"
#include "loud.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <gst/app/gstappsrc.h>
#include <gst/gst.h>
#include <gst/video/video.h>
#include <glib/gstdio.h>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

void toNv12(const uint8_t *image, int stride, int width, int height, uint8_t *yOut, int yStride, uint8_t *uvOut, int uvStride)
{
	for (int row = 0; row + 1 < height; row += 2) {
		const uint8_t *a = image + static_cast<size_t>(row) * stride, *b = a + stride; uint8_t *y0 = yOut + static_cast<size_t>(row) * yStride, *y1 = y0 + yStride, *uv = uvOut + static_cast<size_t>(row / 2) * uvStride; int x = 0;
#ifdef __ARM_NEON
		const uint8x8_t yr = vdup_n_u8(47), yg = vdup_n_u8(157), yb = vdup_n_u8(16); const uint8x16_t low = vdupq_n_u8(16);
		for (; x + 16 <= width; x += 16) {
			const uint8x16x4_t p = vld4q_u8(a + x * 4), q = vld4q_u8(b + x * 4);
			auto luma = [&](const uint8x16x4_t &v) {
				uint16x8_t l = vmull_u8(vget_low_u8(v.val[2]), yr), h = vmull_u8(vget_high_u8(v.val[2]), yr);
				l = vmlal_u8(l, vget_low_u8(v.val[1]), yg); h = vmlal_u8(h, vget_high_u8(v.val[1]), yg); l = vmlal_u8(l, vget_low_u8(v.val[0]), yb); h = vmlal_u8(h, vget_high_u8(v.val[0]), yb);
				return vaddq_u8(vcombine_u8(vrshrn_n_u16(l, 8), vrshrn_n_u16(h, 8)), low);
			};
			vst1q_u8(y0 + x, luma(p)); vst1q_u8(y1 + x, luma(q));
			/* sums of 2x2 pixels, 0..1020 */
			auto four = [&](int c) { return vreinterpretq_s16_u16(vaddq_u16(vpaddlq_u8(p.val[c]), vpaddlq_u8(q.val[c]))); };
			const int16x8_t B = four(0), G = four(1), R = four(2);
			auto chroma = [&](int r, int g, int b) {
				int32x4_t l = vmull_n_s16(vget_low_s16(R), r), h = vmull_n_s16(vget_high_s16(R), r); l = vmlal_n_s16(l, vget_low_s16(G), g); h = vmlal_n_s16(h, vget_high_s16(G), g); l = vmlal_n_s16(l, vget_low_s16(B), b); h = vmlal_n_s16(h, vget_high_s16(B), b);
				return vqmovun_s16(vaddq_s16(vcombine_s16(vrshrn_n_s32(l, 10), vrshrn_n_s32(h, 10)), vdupq_n_s16(128)));
			};
			const uint8x8x2_t c = { { chroma(-26, -87, 112), chroma(112, -102, -10) } }; vst2_u8(uv + x, c);
		}
#endif
		for (; x + 1 < width; x += 2) {
			int s[3] = {}; for (const uint8_t *line : { a, b }) for (int i = 0; i < 2; i++) { const uint8_t *v = line + (x + i) * 4; for (int c = 0; c < 3; c++) s[c] += v[c]; (line == a ? y0 : y1)[x + i] = 16 + ((47 * v[2] + 157 * v[1] + 16 * v[0] + 128) >> 8); }
			uv[x] = std::clamp(128 + ((-26 * s[2] - 87 * s[1] + 112 * s[0] + 512) >> 10), 0, 255); uv[x + 1] = std::clamp(128 + ((112 * s[2] - 102 * s[1] - 10 * s[0] + 512) >> 10), 0, 255);
		}
	}
}

namespace { void sync(int fd, uint64_t flags) { dma_buf_sync s{ flags }; ioctl(fd, DMA_BUF_IOCTL_SYNC, &s); } }

Recorder::Recorder() = default;
Recorder::~Recorder() { if (pipeline_) finish(false); }

/* The GPU's part of the work needs 160 MB, and getting them takes half a second: do that before the first image comes */
void Recorder::prepare(int inWidth, int inHeight)
{
	if (pipeline_ || (gpu_ && inWidth == readyWidth_ && inHeight == readyHeight_)) return;
	const char *plain = getenv("KAMERA_PLAIN"); gpu_.reset(); readyWidth_ = inWidth; readyHeight_ = inHeight;
	if (!getenv("KAMERA_NO_GPU")) gpu_ = Converter::create(inWidth, inHeight, kWidth, kHeight, { .calm = !plain, .clean = !plain, .tone = !plain }, [this](GstBuffer *b, int64_t time, const Converter::Info &) { send(b, time); });
}

void Recorder::letGo() { if (!pipeline_) gpu_.reset(); }

bool Recorder::start(const std::string &path, int inWidth, int inHeight, int rotation, bool sound, int bitrate)
{
	if (pipeline_) return false;
	static bool ready = false; if (!ready) { gst_init(nullptr, nullptr); ready = true; }
	prepare(inWidth, inHeight); if (!gpu_) fprintf(stderr, "recording: without the GPU\n");
	const int width = gpu_ ? kWidth : inWidth & ~1, height = gpu_ ? kHeight : inHeight & ~1; width_ = width; height_ = height; path_ = path; error_.clear(); first_ = 0; images_ = lost_ = full_ = late_ = 0; seen_ = 0; convert_ = 0; last_ = -1;
	const char *turn = rotation == 90 ? "rotate-90" : rotation == 180 ? "rotate-180" : rotation == 270 ? "rotate-270" : "rotate-0";
	/* The camera decides about the pace, so nothing may wait for the encoder: rather lose an image */
	g_autofree char *text = g_strdup_printf(
		"appsrc name=camera is-live=true format=time max-buffers=8 max-bytes=0 leaky-type=downstream caps=video/x-raw,format=NV12,width=%d,height=%d,framerate=30/1,colorimetry=bt709,interlace-mode=progressive"
		" ! v4l2h264enc name=chip output-io-mode=%s extra-controls=\"controls,%svideo_bitrate_mode=0,video_bitrate=%d,video_peak_bitrate=%d,video_gop_size=30\" ! video/x-h264,profile=(string)high,level=(string)4.2"
		" ! h264parse ! taginject tags=\"image-orientation=%s\" scope=stream ! queue max-size-time=4000000000 max-size-bytes=0 max-size-buffers=0 ! mp4mux name=mux faststart=false ! filesink name=file %s",
		width, height, gpu_ ? "dmabuf-import" : "auto", getenv("KAMERA_CHIP") ? getenv("KAMERA_CHIP") : "", bitrate, bitrate * 3 / 2, turn,
		sound ? "pulsesrc client-name=Camera buffer-time=200000 ! audio/x-raw,rate=48000 ! queue max-size-time=2000000000 max-size-bytes=0 max-size-buffers=0 ! audioconvert ! audio/x-raw,format=S16LE,layout=interleaved,rate=48000,channels=2 ! identity name=voice ! fdkaacenc bitrate=160000 ! aacparse ! queue ! mux." : "");
	GError *e = nullptr; pipeline_ = gst_parse_launch(text, &e);
	if (e) { error_ = e->message; g_error_free(e); if (pipeline_) { gst_object_unref(pipeline_); pipeline_ = nullptr; } return false; }
	source_ = gst_bin_get_by_name(GST_BIN(pipeline_), "camera"); GstElement *file = gst_bin_get_by_name(GST_BIN(pipeline_), "file"); g_object_set(file, "location", path.c_str(), nullptr); gst_object_unref(file);
	/* The memory of the video chip is slow to read. One copy in one go, instead of searching in it byte by byte */
	GstElement *chip = gst_bin_get_by_name(GST_BIN(pipeline_), "chip"); GstPad *out = gst_element_get_static_pad(chip, "src");
	gst_pad_add_probe(out, GST_PAD_PROBE_TYPE_BUFFER, +[](GstPad *, GstPadProbeInfo *i, gpointer) -> GstPadProbeReturn { GstBuffer *slow = GST_PAD_PROBE_INFO_BUFFER(i), *b = gst_buffer_copy_deep(slow); if (b) { i->data = b; gst_buffer_unref(slow); } return GST_PAD_PROBE_OK; }, nullptr, nullptr);
	gst_object_unref(out); gst_object_unref(chip);
	loud_.reset(); if (GstElement *voice = gst_bin_get_by_name(GST_BIN(pipeline_), "voice")) {
		loud_ = std::make_unique<Loudness>(48000, 2); GstPad *pad = gst_element_get_static_pad(voice, "src");
		gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, +[](GstPad *, GstPadProbeInfo *i, gpointer l) -> GstPadProbeReturn { GstBuffer *b = gst_buffer_make_writable(GST_PAD_PROBE_INFO_BUFFER(i)); i->data = b; GstMapInfo m; if (gst_buffer_map(b, &m, GST_MAP_READWRITE)) { static_cast<Loudness *>(l)->run(reinterpret_cast<int16_t *>(m.data), m.size / 4); gst_buffer_unmap(b, &m); } return GST_PAD_PROBE_OK; }, loud_.get(), nullptr);
		gst_object_unref(pad); gst_object_unref(voice);
	}
	/* The same clock as the camera's time stamps */
	GstClock *clock = GST_CLOCK(g_object_new(GST_TYPE_SYSTEM_CLOCK, "clock-type", GST_CLOCK_TYPE_MONOTONIC, nullptr)); gst_pipeline_use_clock(GST_PIPELINE(pipeline_), clock);
	GstBus *bus = gst_element_get_bus(pipeline_);
	watch_ = gst_bus_add_watch(bus, +[](GstBus *, GstMessage *m, gpointer p) -> gboolean {
		auto *r = static_cast<Recorder *>(p);
		if (GST_MESSAGE_TYPE(m) == GST_MESSAGE_EOS) { r->watch_ = 0; r->finish(true); return G_SOURCE_REMOVE; }
		if (GST_MESSAGE_TYPE(m) == GST_MESSAGE_ERROR) { GError *e = nullptr; gst_message_parse_error(m, &e, nullptr); r->error_ = e->message; fprintf(stderr, "recording: %s\n", e->message); g_error_free(e); r->watch_ = 0; r->finish(false); return G_SOURCE_REMOVE; }
		return G_SOURCE_CONTINUE; }, this);
	gst_object_unref(bus);
	if (gst_element_set_state(pipeline_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) { gst_object_unref(clock); if (watch_) { g_source_remove(watch_); watch_ = 0; } error_ = "The recording couldn't start"; finish(false); return false; }
	base_ = gst_element_get_base_time(pipeline_); if (!base_) base_ = gst_clock_get_time(clock);
	gst_object_unref(clock); running_ = true; return true;
}

bool Recorder::push(const Preview &view, const uint8_t *image, int64_t time, std::function<void()> done)
{
	std::lock_guard<std::mutex> g(lock_); if (!running_) return false;
	const int64_t base = gst_element_get_base_time(pipeline_), start = base ? base : base_; if (time < start || time <= seen_) return false; /* taken before the start */
	if (seen_ && time - seen_ > GST_SECOND * 5 / 90) late_ += std::lround((time - seen_) * 30.0 / GST_SECOND) - 1;
	seen_ = time; const int stride = view.stride;
	if (!first_) {
		const int step = std::max<int>(view.width / 320, 1); smallWidth = view.width / step; smallHeight = view.height / step; small.resize(static_cast<size_t>(smallWidth) * smallHeight * 3); sync(view.fd, DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ);
		for (int y = 0; y < smallHeight; y++) for (int x = 0; x < smallWidth; x++) { const uint8_t *v = image + static_cast<size_t>(y) * step * stride + x * step * 4; uint8_t *o = &small[(static_cast<size_t>(y) * smallWidth + x) * 3]; o[0] = v[2]; o[1] = v[1]; o[2] = v[0]; }
		sync(view.fd, DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ); first_ = time;
	}
	if (gpu_) { if (gpu_->add(view, time, zoom_, std::move(done))) return true; full_++; return false; }
	const gint64 begin = g_get_monotonic_time(); GstBuffer *b = gst_buffer_new_allocate(nullptr, static_cast<size_t>(width_) * height_ * 3 / 2, nullptr); GstMapInfo m; if (!b || !gst_buffer_map(b, &m, GST_MAP_WRITE)) return false;
	sync(view.fd, DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ); toNv12(image, stride, width_, height_, m.data, width_, m.data + static_cast<size_t>(width_) * height_, width_); sync(view.fd, DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ); gst_buffer_unmap(b, &m);
	convert_ = convert_ + (g_get_monotonic_time() - begin) / 1000.0; send(b, time); return false;
}

void Recorder::send(GstBuffer *b, int64_t time)
{
	const int64_t base = gst_element_get_base_time(pipeline_), t = time - (base ? base : base_); GST_BUFFER_PTS(b) = t; GST_BUFFER_DURATION(b) = GST_SECOND / 30; if (last_ >= 0 && t - last_ > GST_SECOND * 5 / 90) lost_ += std::lround((t - last_) * 30.0 / GST_SECOND) - 1;
	last_ = t; images_++; gst_app_src_push_buffer(GST_APP_SRC(source_), b);
}

void Recorder::stop(std::function<void(bool)> done)
{
	if (!pipeline_) { if (done) done(false); return; }
	{ std::lock_guard<std::mutex> g(lock_); running_ = false; }
	if (gpu_) gpu_->finish();	/* the picture runs behind the camera: the last images are still in there */
	done_ = std::move(done); gst_element_send_event(pipeline_, gst_event_new_eos());
	timer_ = g_timeout_add(6000, [](gpointer p) -> gboolean { auto *r = static_cast<Recorder *>(p); r->timer_ = 0; r->error_ = "The recording didn't end properly"; r->finish(false); return G_SOURCE_REMOVE; }, this);
}

void Recorder::finish(bool ok)
{
	bool was; { std::lock_guard<std::mutex> g(lock_); was = running_; running_ = false; } if (timer_) { g_source_remove(timer_); timer_ = 0; } if (watch_) { g_source_remove(watch_); watch_ = 0; }
	if (gpu_) {
		const auto t = gpu_->times(); char text[200]; snprintf(text, sizeof(text), "GPU %.1f + %.1f + %.1f ms, motion %.1f ms per image, %d without memory%s", t.small, t.mixing, t.picture, t.motion, t.noMemory, t.simple ? ", too slow for the noise reduction" : ""); speed_ = text; full_ += t.noMemory; gpu_.reset();
	} else if (images_) speed_ = "conversion " + std::to_string(convert_ / images_) + " ms per image";
	if (pipeline_) { gst_element_set_state(pipeline_, GST_STATE_NULL); if (source_) gst_object_unref(source_); gst_object_unref(pipeline_); pipeline_ = source_ = nullptr; }
	if (loud_) { char text[90]; snprintf(text, sizeof(text), "; sound %.0f dB louder (speech %.0f, room %.0f)", loud_->gain(), loud_->speech(), loud_->noise()); speed_ += text; loud_.reset(); }
	/* A recording that never got anything leaves no empty file in the gallery */
	if (GStatBuf s; !ok && !path_.empty() && !g_stat(path_.c_str(), &s) && !s.st_size) g_unlink(path_.c_str());
	if (auto d = std::move(done_)) { done_ = nullptr; d(ok); } else if (was && ended) ended(ok);
}

std::string Recorder::state() { return gpu_ ? gpu_->state() : ""; }
