// QR codes and barcodes in the preview picture. SPDX-License-Identifier: GPL-3.0-or-later
#include "code.h"
#include <ZXing/ReadBarcode.h>
#include <glib.h>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

namespace {
const long long kEvery = 350000; /* µs between two looks */
struct Found { std::function<void(const std::string &)> call; std::string text; };
}

CodeReader::CodeReader(std::function<void(const std::string &)> found) : found_(std::move(found)) { thread_ = std::thread([this] { work(); }); }
CodeReader::~CodeReader() { { std::lock_guard<std::mutex> g(lock_); quit_ = true; } ready_.notify_one(); thread_.join(); }

std::string CodeReader::read(const uint8_t *grey, int width, int height)
{
	ZXing::ReaderOptions o; o.setTryHarder(false); o.setTryRotate(true); o.setTryInvert(false); o.setTryDownscale(true);
	const auto code = ZXing::ReadBarcode(ZXing::ImageView(grey, width, height, ZXing::ImageFormat::Lum), o);
	return code.isValid() ? code.text() : std::string();
}

void CodeReader::look(const Preview &p)
{
	const long long now = g_get_monotonic_time(); if (now - last_ < kEvery) return;
	{ std::lock_guard<std::mutex> g(lock_); if (busy_ || have_) return; }
	last_ = now;
	/* Half the size is enough for codes that fill a part of the picture, and green alone is as good as grey for black on white */
	const size_t length = p.offset + static_cast<size_t>(p.stride) * p.height; void *m = mmap(nullptr, length, PROT_READ, MAP_SHARED, p.fd, 0); if (m == MAP_FAILED) return;
	dma_buf_sync s = { DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ }; ioctl(p.fd, DMA_BUF_IOCTL_SYNC, &s);
	const int w = p.width / 2, h = p.height / 2; next_.resize(static_cast<size_t>(w) * h); const uint8_t *base = static_cast<const uint8_t *>(m) + p.offset;
	for (int y = 0; y < h; y++) { const uint8_t *row = base + static_cast<size_t>(2 * y) * p.stride + 1; uint8_t *out = next_.data() + static_cast<size_t>(y) * w; for (int x = 0; x < w; x++) out[x] = row[8 * x]; }
	s.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ; ioctl(p.fd, DMA_BUF_IOCTL_SYNC, &s); munmap(m, length);
	{ std::lock_guard<std::mutex> g(lock_); grey_.swap(next_); width_ = w; height_ = h; have_ = true; } ready_.notify_one();
}

void CodeReader::work()
{
	std::vector<uint8_t> grey; int w, h;
	for (;;) {
		{ std::unique_lock<std::mutex> g(lock_); busy_ = false; ready_.wait(g, [this] { return have_ || quit_; }); if (quit_) return; grey.swap(grey_); w = width_; h = height_; have_ = false; busy_ = true; }
		std::string text; try { text = read(grey.data(), w, h); } catch (const std::exception &) {}
		if (!text.empty()) g_idle_add_once([](gpointer d) { auto *f = static_cast<Found *>(d); f->call(f->text); delete f; }, new Found{ found_, text });
	}
}
