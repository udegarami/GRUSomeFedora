/* SPDX-License-Identifier: GPL-3.0-or-later */
/* JPEG file with EXIF data (camera, time, exposure, orientation) */
#include "stack.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <jpeglib.h>

namespace {
struct Tiff {
	std::vector<uint8_t> head, data; unsigned count = 0; uint32_t base;
	explicit Tiff(uint32_t offset) : base(offset) {}	/* offset of this directory */
	std::vector<std::pair<uint16_t, std::vector<uint8_t>>> entries; std::vector<std::pair<size_t, std::vector<uint8_t>>> blobs;
	static void p16(std::vector<uint8_t> &v, uint16_t x) { v.push_back(x); v.push_back(x >> 8); }
	static void p32(std::vector<uint8_t> &v, uint32_t x) { p16(v, x); p16(v, x >> 16); }
	void add(uint16_t tag, uint16_t type, uint32_t n, std::vector<uint8_t> value)
	{
		std::vector<uint8_t> e; p16(e, tag); p16(e, type); p32(e, n);
		if (value.size() <= 4) { value.resize(4); e.insert(e.end(), value.begin(), value.end()); }
		else { if (value.size() & 1) value.push_back(0); blobs.push_back({ entries.size(), value }); p32(e, 0); }
		entries.push_back({ tag, e });
	}
	void text(uint16_t tag, const std::string &s) { std::vector<uint8_t> v(s.begin(), s.end()); v.push_back(0); add(tag, 2, v.size(), v); }
	void u16(uint16_t tag, uint16_t x) { std::vector<uint8_t> v; p16(v, x); add(tag, 3, 1, v); }
	void u32(uint16_t tag, uint32_t x) { std::vector<uint8_t> v; p32(v, x); add(tag, 4, 1, v); }
	void ratio(uint16_t tag, uint32_t a, uint32_t b) { std::vector<uint8_t> v; p32(v, a); p32(v, b); add(tag, 5, 1, v); }
	size_t size() const { size_t s = 2 + entries.size() * 12 + 4; for (auto &b : blobs) s += b.second.size(); return s; }
	std::vector<uint8_t> finish()
	{
		uint32_t at = base + 2 + entries.size() * 12 + 4; std::vector<uint8_t> v, tail; p16(v, entries.size());
		for (auto &b : blobs) { auto &e = entries[b.first].second; for (int i = 0; i < 4; i++) e[8 + i] = (at + tail.size()) >> (8 * i); tail.insert(tail.end(), b.second.begin(), b.second.end()); }
		for (auto &e : entries) v.insert(v.end(), e.second.begin(), e.second.end());
		p32(v, 0); v.insert(v.end(), tail.begin(), tail.end()); return v;
	}
};
}

bool writeJpeg(const std::string &path, const std::vector<uint8_t> &rgb, int width, int height, int quality, const ExifInfo &x)
{
	/* The tags of a directory must be in ascending order */
	static const int turned[2][4] = { { 1, 6, 3, 8 }, { 2, 7, 4, 5 } };
	Tiff main(8);
	if (!x.description.empty()) main.text(0x010e, x.description);
	main.text(0x010f, "Xiaomi"); main.text(0x0110, "Mi 9 SE"); main.u16(0x0112, turned[x.mirror][(x.rotation / 90) & 3]); main.ratio(0x011a, 72, 1); main.ratio(0x011b, 72, 1); main.u16(0x0128, 2);
	main.text(0x0131, "Kamera (grus)"); if (!x.dateTime.empty()) main.text(0x0132, x.dateTime); main.u16(0x0213, 1); main.u32(0x8769, 0);
	const uint32_t sub = 8 + main.size(); for (int i = 0; i < 4; i++) main.entries.back().second[8 + i] = sub >> (8 * i);
	Tiff e(sub);
	if (x.exposureTime > 0) { if (x.exposureTime < 0.4) e.ratio(0x829a, 1, std::lround(1 / x.exposureTime)); else e.ratio(0x829a, std::lround(x.exposureTime * 1000), 1000); }
	if (x.fNumber > 0) e.ratio(0x829d, std::lround(x.fNumber * 100), 100);
	e.u16(0x8827, std::min(65535L, std::lround(x.gain * 100))); e.add(0x9000, 7, 4, { '0', '2', '3', '2' });
	if (!x.dateTime.empty()) { e.text(0x9003, x.dateTime); e.text(0x9004, x.dateTime); if (!x.offset.empty()) { e.text(0x9010, x.offset); e.text(0x9011, x.offset); } }
	if (x.focalLength > 0) e.ratio(0x920a, std::lround(x.focalLength * 100), 100);
	e.u16(0xa001, 1); e.u32(0xa002, width); e.u32(0xa003, height); if (x.focalLength35 > 0) e.u16(0xa405, x.focalLength35); if (!x.lens.empty()) e.text(0xa434, x.lens);
	std::vector<uint8_t> app = { 'E', 'x', 'i', 'f', 0, 0, 'I', 'I', 42, 0, 8, 0, 0, 0 }; for (auto *t : { &main, &e }) { const auto v = t->finish(); app.insert(app.end(), v.begin(), v.end()); }

	const std::string temp = path + ".part"; FILE *f = fopen(temp.c_str(), "wb"); if (!f) return false;
	jpeg_compress_struct c; jpeg_error_mgr err; c.err = jpeg_std_error(&err); jpeg_create_compress(&c); jpeg_stdio_dest(&c, f);
	c.image_width = width; c.image_height = height; c.input_components = 3; c.in_color_space = JCS_RGB; jpeg_set_defaults(&c); jpeg_set_quality(&c, quality, TRUE);
	if (quality >= 94) c.comp_info[0].h_samp_factor = c.comp_info[0].v_samp_factor = 1;
	jpeg_start_compress(&c, TRUE); jpeg_write_marker(&c, JPEG_APP0 + 1, app.data(), app.size());
	while (c.next_scanline < c.image_height) { JSAMPROW r = const_cast<uint8_t *>(&rgb[static_cast<size_t>(c.next_scanline) * width * 3]); jpeg_write_scanlines(&c, &r, 1); }
	jpeg_finish_compress(&c); jpeg_destroy_compress(&c); const bool ok = !fflush(f) && !ferror(f); fclose(f);
	return ok && !rename(temp.c_str(), path.c_str());
}
