/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "cam.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <linux/dma-buf.h>
#include <regex>
#include <sstream>
#include <sys/ioctl.h>
#include <sys/mman.h>

using namespace libcamera;

namespace {
struct Known { const char *model, *name; float zoom, fNumber; int focal35; Size raw; float black[4]; };
/* The Mi 9 SE. The main camera combines 2x2 pixels, its full 48 megapixels only add noise.
 * The front camera's full size mode (5184x3880) has blocks of 2x2 pixels of the same colour, not the normal pattern.
 * The last four numbers: measured black level (at 16x gain, 2026-12-27) minus 64 for the pixels of a 2x2 block. */
constexpr Known kKnown[] = { { "s5k3l6", "Ultra wide", 0.6f, 2.4f, 15, { 4160, 3120 }, { -.37f, -.22f, -.23f, -.09f } }, { "imx586", "Main camera", 1, 1.75f, 27, { 4000, 3000 }, { .13f, .13f, .25f, .26f } }, { "ov8856", "Telephoto", 2, 2.4f, 52, { 3280, 2464 }, { .01f, -.08f, -.04f, .17f } }, { "s5k3t1", "Front camera", 1, 2.0f, 24, { 2592, 1940 }, {} } };

/* The shading correction isn't part of the image's metadata, read it from libcamera's tuning file */
void readShading(const std::string &model, float (&shading)[3][3])
{
	const char *dir = getenv("LIBCAMERA_IPA_CONFIG_PATH"); std::ifstream f(std::string(dir ? dir : "/usr/share/libcamera/ipa") + "/simple/" + model + ".yaml");
	std::stringstream s; s << f.rdbuf(); const std::string t = s.str(); const size_t at = t.find("bright:"); if (at == std::string::npos) return;
	const std::regex line("([rgb]):\\s*\\[\\s*([-0-9.]+)\\s*,\\s*([-0-9.]+)\\s*,\\s*([-0-9.]+)\\s*\\]"); auto i = std::sregex_iterator(t.begin() + at, t.end(), line);
	for (int c = 0; c < 3 && i != std::sregex_iterator(); ++c, ++i) for (int k = 0; k < 3; k++) shading[c][k] = std::stof((*i)[2 + k]);
}
void sync(int fd, uint64_t flags) { dma_buf_sync s{ flags }; ioctl(fd, DMA_BUF_IOCTL_SYNC, &s); }
}

Cam::Cam() : manager_(std::make_unique<CameraManager>())
{
	manager_->start();
	for (const auto &c : manager_->cameras()) {
		Lens l; l.camera = c; l.model = c->properties().get(properties::Model).value_or(""); l.front = c->properties().get(properties::Location).value_or(properties::CameraLocationFront) == properties::CameraLocationFront;
		l.rotation = c->properties().get(properties::Rotation).value_or(0); l.active = c->properties().get(properties::PixelArraySize).value_or(Size()); l.name = l.model;
		for (const Known &k : kKnown) if (l.model == k.model) { l.name = k.name; l.zoom = k.zoom; l.fNumber = k.fNumber; l.focal35 = k.focal35; l.rawSize = k.raw; std::copy(k.black, k.black + 4, l.black); }
		lenses_.push_back(l);
	}
	std::stable_sort(lenses_.begin(), lenses_.end(), [](const Lens &a, const Lens &b) { return a.front != b.front ? b.front : a.zoom < b.zoom; });
}

Cam::~Cam() { stop(); lenses_.clear(); manager_->stop(); }

bool Cam::start(int index, bool video)
{
	stop(); if (index < 0 || index >= static_cast<int>(lenses_.size())) return false;
	Lens &l = lenses_[index]; if (l.camera->acquire()) { fprintf(stderr, "camera is busy\n"); return false; }
	auto fail = [&](const char *what) { fprintf(stderr, "%s: %s failed\n", l.model.c_str(), what); maps_.clear(); for (auto &m : mapped_) munmap(m.first, m.second); mapped_.clear(); requests_.clear(); allocator_.reset(); config_.reset(); l.camera->release(); return false; };
	config_ = l.camera->generateConfiguration({ StreamRole::Viewfinder, StreamRole::Raw }); if (!config_ || config_->size() != 2) return fail("generating a configuration");
	StreamConfiguration &v = config_->at(0), &r = config_->at(1);
	/* The beginning of a video takes the GPU a moment, more memory bridges that */
	if (!l.rawSize.isNull()) r.size = l.rawSize; r.bufferCount = video ? 10 : 7; v.pixelFormat = formats::XRGB8888; v.size = video ? Size(2240, 1260) : Size(1440, 1080); v.bufferCount = r.bufferCount;
	if (config_->validate() == CameraConfiguration::Invalid || l.camera->configure(config_.get())) return fail("configuring");
	l.rawSize = r.size; view_ = v.stream(); raw_ = r.stream(); allocator_ = std::make_unique<FrameBufferAllocator>(l.camera);
	if (allocator_->allocate(view_) < 0 || allocator_->allocate(raw_) < 0) return fail("allocating memory");
	for (const auto &b : allocator_->buffers(raw_)) {
		const auto &p = b->planes()[0]; const size_t size = p.offset + p.length; void *m = mmap(nullptr, size, PROT_READ, MAP_SHARED, p.fd.get(), 0); if (m == MAP_FAILED) return fail("mapping the raw images");
		mapped_.push_back({ m, size }); maps_[b.get()] = static_cast<uint8_t *>(m) + p.offset;
	}
	for (const auto &b : allocator_->buffers(view_)) {
		const auto &p = b->planes()[0]; const size_t size = p.offset + p.length; void *m = mmap(nullptr, size, PROT_READ, MAP_SHARED, p.fd.get(), 0); if (m == MAP_FAILED) return fail("mapping the images");
		mapped_.push_back({ m, size }); maps_[b.get()] = static_cast<uint8_t *>(m) + p.offset;
	}
	const size_t n = std::min(allocator_->buffers(view_).size(), allocator_->buffers(raw_).size());
	for (size_t i = 0; i < n; i++) {
		auto q = l.camera->createRequest(i); if (!q || q->addBuffer(view_, allocator_->buffers(view_)[i].get()) || q->addBuffer(raw_, allocator_->buffers(raw_)[i].get())) return fail("creating requests");
		requests_.push_back(std::move(q));
	}
	l.camera->requestCompleted.connect(this, &Cam::completed); current_ = index;
	{ std::lock_guard<std::mutex> g(lock_); running_ = true; session_++; pending_.clear(); burst_.reset(); wanted_ = 0; std::fill(meter_, meter_ + 4, 0.0f); ev_ = 0; afState_ = controls::AfStateIdle; triggered_ = scanned_ = lit_ = false; }
	if (l.camera->start()) { { std::lock_guard<std::mutex> g(lock_); running_ = false; } l.camera->requestCompleted.disconnect(this); current_ = -1; return fail("starting"); }
	{
		/* The rear lenses see different parts of a room, yet the light is the same. Not for the front: it looks the other way */
		std::lock_guard<std::mutex> g(lock_); started_ = std::chrono::steady_clock::now(); hinted_ = refCt_ > 0 && !l.front && l.zoom != 1 && started_ - refTime_ < std::chrono::minutes(3) && has(&controls::ColourTemperature);
		if (hinted_) requests_[0]->controls().set(controls::ColourTemperature, refCt_);
	}
	/* A video needs 30 images per second, even in the dark */
	if (video && has(&controls::FrameDurationLimits)) requests_[0]->controls().set(controls::FrameDurationLimits, Span<const int64_t, 2>({ 33333, 33400 }));
	for (auto &q : requests_) l.camera->queueRequest(q.get());
	return true;
}

void Cam::stop()
{
	if (current_ < 0) return;
	{ std::lock_guard<std::mutex> g(lock_); running_ = false; session_++; burst_.reset(); }
	auto camera = lenses_[current_].camera; camera->stop(); camera->requestCompleted.disconnect(this);
	requests_.clear(); maps_.clear(); for (auto &m : mapped_) munmap(m.first, m.second);
	mapped_.clear(); allocator_.reset(); config_.reset(); camera->release(); current_ = -1;
}

/* With the lock held */
void Cam::queue(Request *q)
{
	q->reuse(Request::ReuseBuffers); if (!pending_.empty()) { q->controls().merge(pending_); pending_.clear(); }
	lenses_[current_].camera->queueRequest(q);
}

bool Cam::flowing() { std::lock_guard<std::mutex> g(lock_); return running_ && last_ > started_ + std::chrono::milliseconds(1500); }
int Cam::silence() { std::lock_guard<std::mutex> g(lock_); return running_ ? std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - std::max(last_, started_)).count() : 0; }
std::string Cam::holders() { std::lock_guard<std::mutex> g(lock_); std::string s; for (size_t i = 0; i < requests_.size(); i++) s += (i ? " " : "") + requests_[i]->toString() + "/" + std::to_string(uses_[i]); return s; }

void Cam::release(uint64_t token)
{
	std::lock_guard<std::mutex> g(lock_); if (!running_ || (token >> 32) != session_) return;
	if (--uses_[token & 15] > 0) return;
	queue(requests_[token & 0xffffffff].get());
}

bool Cam::shoot(int frames, bool lit)
{
	std::lock_guard<std::mutex> g(lock_); if (!running_ || burst_) return false;
	fixed_ = frames > 0; wanted_ = fixed_ ? frames : 10; burst_ = std::make_unique<Burst>(); burst_->shots.reserve(wanted_); since_ = std::chrono::steady_clock::now();
	lit_ = lit; steady_ = 0; lastLight_ = 0; triggered_ = scanned_ = false;
	/* Not focused yet, for instance right after changing the lens: begin now instead of waiting for a calm moment. And in the dark the light helps */
	if (has(&controls::AfMode) && (lit || (afState_ != controls::AfStateFocused && afState_ != controls::AfStateFailed))) { pending_.set(controls::AfMode, controls::AfModeAuto); pending_.set(controls::AfTrigger, controls::AfTriggerStart); triggered_ = true; }
	return true;
}

/* The ultra wide and the front camera have no focus motor */
bool Cam::has(const ControlId *id) const { return current_ >= 0 && lenses_[current_].camera->controls().count(id); }
bool Cam::canFocus() const { return has(&controls::AfMode); }

void Cam::focusAt(float x, float y)
{
	std::lock_guard<std::mutex> g(lock_); if (!running_ || !has(&controls::AfWindows)) return;
	const Size s = config_->at(1).size; constexpr float half = 0.09f; meter_[0] = std::clamp(x - half, 0.0f, 1 - 2 * half); meter_[1] = std::clamp(y - half, 0.0f, 1 - 2 * half); meter_[2] = meter_[3] = 2 * half;
	const Rectangle window[] = { Rectangle(meter_[0] * s.width, meter_[1] * s.height, meter_[2] * s.width, meter_[3] * s.height) };
	pending_.set(controls::AfMetering, controls::AfMeteringWindows); pending_.set(controls::AfWindows, Span<const Rectangle>(window));
	if (canFocus()) { pending_.set(controls::AfMode, controls::AfModeAuto); pending_.set(controls::AfTrigger, controls::AfTriggerStart); }
}

void Cam::setBrightness(float ev)
{
	std::lock_guard<std::mutex> g(lock_); if (!running_ || !has(&controls::ExposureValue)) return;
	ev_ = ev; pending_.set(controls::ExposureValue, ev);
}

void Cam::focusContinuous()
{
	std::lock_guard<std::mutex> g(lock_); if (!running_) return;
	std::fill(meter_, meter_ + 4, 0.0f); if (ev_ != 0 && has(&controls::ExposureValue)) pending_.set(controls::ExposureValue, 0.0f);
	ev_ = 0; if (has(&controls::AfMetering)) pending_.set(controls::AfMetering, controls::AfMeteringAuto);
	if (canFocus()) pending_.set(controls::AfMode, controls::AfModeContinuous);
}

void Cam::completed(Request *q)
{
	if (q->status() == Request::RequestCancelled) return;
	{ std::lock_guard<std::mutex> g(lock_); last_ = std::chrono::steady_clock::now(); }
	const ControlList &m = q->metadata(); const float gain = m.get(controls::AnalogueGain).value_or(1.0f); const int32_t exposure = m.get(controls::ExposureTime).value_or(0);
	afState_ = m.get(controls::AfState).value_or(0); light_ = exposure / 1000.0 * gain;

	std::unique_ptr<Burst> finished; const FrameBuffer *raw = q->findBuffer(raw_);
	{
		std::lock_guard<std::mutex> g(lock_); if (!running_) return;
		const auto now = std::chrono::steady_clock::now(); const Lens &used = lenses_[current_];
		if (!used.front && used.zoom == 1 && now - started_ > std::chrono::milliseconds(700)) { refCt_ = m.get(controls::ColourTemperature).value_or(0); refLight_ = light_; refTime_ = now; }
		/* Much brighter or darker: probably a different place */
		if (hinted_ && now - started_ > std::chrono::milliseconds(1500) && refLight_ > 0 && std::abs(std::log2(light_ / refLight_)) > 3.5) { hinted_ = false; pending_.set(controls::ColourTemperature, 0); }
		/* Wait until the lens is in focus, but not for ever. An image from the middle of a scan is always blurred, that's worth more patience */
		if (afState_ == controls::AfStateScanning) scanned_ = true;
		const bool settled = !has(&controls::AfMode) || ((!triggered_ || scanned_) && (afState_ == controls::AfStateFocused || afState_ == controls::AfStateFailed));
		/* With the flash LED also until exposure and colours have followed */
		if (std::abs(light_ - lastLight_) < light_ * 0.02) steady_++; else steady_ = 0;
		lastLight_ = light_;
		const bool bright = !lit_ || (steady_ >= 3 && now - since_ > std::chrono::milliseconds(900));
		const bool ready = (settled && bright) || (burst_ && now - since_ > std::chrono::milliseconds(lit_ || (afState_ == controls::AfStateScanning && scanned_) ? 6000 : 3500));
		/* The darker, the more images. Right after the start the exposure isn't known when the shutter is pressed */
		if (burst_ && !fixed_ && burst_->shots.empty()) wanted_ = lit_ ? 6 : light_ < 12 ? 4 : light_ < 80 ? 6 : light_ < 500 ? 8 : 10;
		if (burst_ && !ready) burst_->shots.clear();
		if (burst_ && ready && raw->metadata().status == FrameMetadata::FrameSuccess) {
			Burst &b = *burst_; const StreamConfiguration &r = config_->at(1); const Lens &l = lenses_[current_];
			/* Images with a different exposure can't be merged, begin again */
			if (!b.shots.empty() && (std::abs(b.shots[0].exposure - exposure) > exposure / 50 + 20 || std::abs(b.shots[0].gain - gain) > gain * 0.02f)) { if (b.shots.size() >= 3) wanted_ = b.shots.size(); else b.shots.clear(); }
			if (static_cast<int>(b.shots.size()) < wanted_) {
				Shot s; s.exposure = exposure; s.gain = gain; const size_t size = static_cast<size_t>(r.stride) * r.size.height; s.data.resize(size); const int fd = raw->planes()[0].fd.get();
				sync(fd, DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ); memcpy(s.data.data(), maps_.at(raw), std::min<size_t>(size, raw->planes()[0].length)); sync(fd, DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ);
				b.shots.push_back(std::move(s));
			}
			if (static_cast<int>(b.shots.size()) >= wanted_) {
				b.width = r.size.width; b.height = r.size.height; b.stride = r.stride; b.lens = l; b.gain = b.shots[0].gain; b.exposureTime = b.shots[0].exposure / 1e6; std::copy(meter_, meter_ + 4, b.meter); b.ev = ev_;
				if (auto wb = m.get(controls::ColourGains)) { b.wbR = (*wb)[0]; b.wbB = (*wb)[1]; }
				if (auto c = m.get(controls::ColourCorrectionMatrix)) std::copy(c->begin(), c->end(), b.ccm);
				const std::string f = r.pixelFormat.toString(); b.redX = f.starts_with("SBGGR") || f.starts_with("SGRBG"); b.redY = f.starts_with("SBGGR") || f.starts_with("SGBRG");
				const double d = std::hypot(r.size.width, r.size.height); std::copy(l.black, l.black + 4, b.black); b.corner[0] = r.size.width / d; b.corner[1] = r.size.height / d; readShading(l.model, b.shading); finished = std::move(burst_);
				if (triggered_ && meter_[2] <= 0) pending_.set(controls::AfMode, controls::AfModeContinuous);
				triggered_ = lit_ = false;
			}
		}
	}
	if (finished && onBurst) onBurst(std::move(finished));

	const FrameBuffer *view = q->findBuffer(view_);
	const uint64_t token = static_cast<uint64_t>(session_) << 32 | q->cookie(); const StreamConfiguration &v = config_->at(0); const bool good = view->metadata().status == FrameMetadata::FrameSuccess;
	const Preview p = { view->planes()[0].fd.get(), view->planes()[0].offset, v.stride, v.size.width, v.size.height, v.pixelFormat.fourcc() };
	/* The raw image knows when it was taken, the finished one when it was ready */
	const bool record = recording && onImage && good, show = good && onPreview; { std::lock_guard<std::mutex> g(lock_); uses_[token & 15] = record + show; }
	if (record) onImage(p, maps_.at(view), raw->metadata().timestamp ? raw->metadata().timestamp : view->metadata().timestamp, token);
	if (show) onPreview(p, token);
	if (!record && !show) release(token);
}
