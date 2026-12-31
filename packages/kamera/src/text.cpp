// Text in the preview picture, read when asked for. SPDX-License-Identifier: GPL-3.0-or-later
#include "text.h"
#include <glib.h>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <algorithm>
#include <tesseract/baseapi.h>
#include <tesseract/resultiterator.h>

namespace {
const float kSure = 40; /* a word below this (0..100) is more likely a pattern than a word */
struct Done { std::function<void(const std::string &)> call; std::string text; };

/* Even light: every point in relation to the average around it. A page with a shadow on it, or lit from one side, is otherwise read
   only where it is bright; light letters on a dark sign stay what they are. */
void flatten(const uint8_t *in, int w, int h, std::vector<uint8_t> &out)
{
	std::vector<uint32_t> sum(static_cast<size_t>(w + 1) * (h + 1), 0);
	for (int y = 0; y < h; y++) { uint32_t row = 0; for (int x = 0; x < w; x++) { row += in[static_cast<size_t>(y) * w + x]; sum[static_cast<size_t>(y + 1) * (w + 1) + x + 1] = sum[static_cast<size_t>(y) * (w + 1) + x + 1] + row; } }
	const int r = std::max(w, h) / 12; out.resize(static_cast<size_t>(w) * h);
	for (int y = 0; y < h; y++) {
		const int y0 = std::max(y - r, 0), y1 = std::min(y + r + 1, h);
		for (int x = 0; x < w; x++) {
			const int x0 = std::max(x - r, 0), x1 = std::min(x + r + 1, w);
			const uint32_t a = sum[static_cast<size_t>(y1) * (w + 1) + x1] - sum[static_cast<size_t>(y0) * (w + 1) + x1] - sum[static_cast<size_t>(y1) * (w + 1) + x0] + sum[static_cast<size_t>(y0) * (w + 1) + x0];
			const uint32_t mean = std::max<uint32_t>(a / static_cast<uint32_t>((y1 - y0) * (x1 - x0)), 12);
			out[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>(std::min<uint32_t>(in[static_cast<size_t>(y) * w + x] * 150u / mean, 255));
		}
	}
}
}

TextReader::TextReader(std::function<void(const std::string &)> done) : done_(std::move(done)) { thread_ = std::thread([this] { work(); }); }
TextReader::~TextReader() { { std::lock_guard<std::mutex> g(lock_); quit_ = true; } ready_.notify_one(); thread_.join(); }

void TextReader::upright(const uint8_t *pixels, int stride, int step, int width, int height, int rotation, double crop, std::vector<uint8_t> &out, int &ow, int &oh)
{
	const int w = std::max(16, static_cast<int>(width / std::max(crop, 1.0))), h = std::max(16, static_cast<int>(height / std::max(crop, 1.0))), x0 = (width - w) / 2, y0 = (height - h) / 2;
	const bool turned = rotation % 180; ow = turned ? h : w; oh = turned ? w : h; out.resize(static_cast<size_t>(ow) * oh);
	for (int y = 0; y < h; y++) {
		const uint8_t *row = pixels + static_cast<size_t>(y0 + y) * stride + static_cast<size_t>(x0) * step;
		switch (((rotation % 360) + 360) % 360) {
		case 90: for (int x = 0; x < w; x++) out[static_cast<size_t>(x) * ow + (h - 1 - y)] = row[static_cast<size_t>(x) * step]; break;
		case 180: for (int x = 0; x < w; x++) out[static_cast<size_t>(h - 1 - y) * ow + (w - 1 - x)] = row[static_cast<size_t>(x) * step]; break;
		case 270: for (int x = 0; x < w; x++) out[static_cast<size_t>(w - 1 - x) * ow + y] = row[static_cast<size_t>(x) * step]; break;
		default: for (int x = 0; x < w; x++) out[static_cast<size_t>(y) * ow + x] = row[static_cast<size_t>(x) * step];
		}
	}
}

std::string TextReader::read(const uint8_t *grey, int width, int height)
{
	/* One reader for the life of the program: loading the model takes longer than reading a picture */
	static std::mutex one; static tesseract::TessBaseAPI *api = nullptr; static bool broken = false; std::lock_guard<std::mutex> g(one);
	if (broken) return {};
	if (!api) {
		api = new tesseract::TessBaseAPI;
		/* The model for everything written in Latin letters: one pass for German, French, Italian, Spanish, Portuguese and English */
		if (api->Init(nullptr, "script/Latin", tesseract::OEM_LSTM_ONLY) && api->Init(nullptr, "eng", tesseract::OEM_LSTM_ONLY)) { delete api; api = nullptr; broken = true; g_warning("text: no model for reading (tesseract-script-latin)"); return {}; }
		api->SetPageSegMode(tesseract::PSM_AUTO); api->SetVariable("debug_file", "/dev/null");
	}
	std::vector<uint8_t> even; flatten(grey, width, height, even);
	api->SetImage(even.data(), width, height, 1, width); api->SetSourceResolution(200);
	std::string text; if (api->Recognize(nullptr) == 0) if (tesseract::ResultIterator *i = api->GetIterator()) {
		bool lineHas = false;
		do {
			if (i->Empty(tesseract::RIL_WORD)) continue;
			const bool newPara = i->IsAtBeginningOf(tesseract::RIL_PARA), newLine = i->IsAtBeginningOf(tesseract::RIL_TEXTLINE);
			if (newLine) { if (lineHas) text += newPara ? "\n\n" : "\n"; lineHas = false; }
			if (i->Confidence(tesseract::RIL_WORD) < kSure) continue;
			char *w = i->GetUTF8Text(tesseract::RIL_WORD); if (!w) continue;
			if (*w) { if (lineHas) text += ' '; text += w; lineHas = true; }
			delete[] w;
		} while (i->Next(tesseract::RIL_WORD));
		delete i;
	}
	api->Clear();
	while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
	/* single letters and marks alone are what a pattern or a face reads as */
	int letters = 0; for (unsigned char c : text) letters += g_ascii_isalnum(c) || c >= 0x80;
	return letters >= 3 ? text : std::string();
}

void TextReader::look(const Preview &p, int rotation, double crop)
{
	if (!wanted_.exchange(false)) return;
	const size_t length = p.offset + static_cast<size_t>(p.stride) * p.height; void *m = mmap(nullptr, length, PROT_READ, MAP_SHARED, p.fd, 0);
	std::vector<uint8_t> grey; int w = 0, h = 0;
	if (m != MAP_FAILED) {
		dma_buf_sync s = { DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ }; ioctl(p.fd, DMA_BUF_IOCTL_SYNC, &s);
		/* green alone is as good as grey for dark on light */
		upright(static_cast<const uint8_t *>(m) + p.offset + 1, p.stride, 4, p.width, p.height, rotation, crop, grey, w, h);
		s.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ; ioctl(p.fd, DMA_BUF_IOCTL_SYNC, &s); munmap(m, length);
	}
	{ std::lock_guard<std::mutex> g(lock_); grey_.swap(grey); width_ = w; height_ = h; have_ = true; } ready_.notify_one();
}

void TextReader::work()
{
	std::vector<uint8_t> grey; int w, h;
	for (;;) {
		{ std::unique_lock<std::mutex> g(lock_); ready_.wait(g, [this] { return have_ || quit_; }); if (quit_) return; grey.swap(grey_); w = width_; h = height_; have_ = false; }
		std::string text; if (w > 0 && h > 0) try { text = read(grey.data(), w, h); } catch (const std::exception &) {}
		g_idle_add_once([](gpointer d) { auto *f = static_cast<Done *>(d); f->call(f->text); delete f; }, new Done{ done_, text });
	}
}
