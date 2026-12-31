/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Merge a burst of raw images.
 *
 * 1. The sharpest of the first frames is the reference.
 * 2. The other frames are aligned to it tile by tile, on three scales.
 * 3. They are averaged with the reference where they show the same (compared to the measured noise), so moving things don't blur.
 * 4. Shading, white balance, demosaicing, colour matrix.
 * 5. Dark parts are brightened locally, the remaining noise is reduced, edges are sharpened.
 */
#include "stack.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <thread>

namespace {

int nThreads = 8;

/* Run f(first, last) for parts of 0..n on all cores */
template<typename F> void parallel(int n, int grain, F f)
{
	std::atomic<int> next{ 0 };
	auto work = [&] { for (int i; (i = next.fetch_add(grain)) < n;) f(i, std::min(i + grain, n)); };
	std::vector<std::thread> t;
	for (int i = 1; i < nThreads; i++) t.emplace_back(work);
	work();
	for (auto &x : t) x.join();
}

template<typename T> struct Plane {
	int w = 0, h = 0; std::unique_ptr<T[]> d;
	Plane() = default;
	Plane(int w_, int h_) : w(w_), h(h_), d(new T[static_cast<size_t>(w_) * h_]) {}
	T *row(int y) { return d.get() + static_cast<size_t>(y) * w; }
	const T *row(int y) const { return d.get() + static_cast<size_t>(y) * w; }
};
using P16 = Plane<uint16_t>;
using PF = Plane<float>;

P16 unpack(const uint8_t *src, int w, int h, int stride)
{
	P16 out(w, h);
	parallel(h, 32, [&](int a, int b) {
		for (int y = a; y < b; y++) {
			const uint8_t *s = src + static_cast<size_t>(y) * stride; uint16_t *o = out.row(y);
			for (int x = 0; x + 3 < w; x += 4, s += 5) {
				const unsigned l = s[4];
				o[x] = s[0] << 2 | (l & 3); o[x + 1] = s[1] << 2 | (l >> 2 & 3); o[x + 2] = s[2] << 2 | (l >> 4 & 3); o[x + 3] = s[3] << 2 | l >> 6;
			}
		}
	});
	return out;
}

/* Defective pixels: they stand out from their neighbours of the same colour while the pixels right next to them do not.
   A real point of light is never that small, the lens spreads it. Returns the positions of a (or those of list which are defective here too) */
std::vector<uint32_t> defects(const P16 &a, const std::vector<uint32_t> *list = nullptr)
{
	const int w = a.w;
	auto bad = [w](const uint16_t *m) {
		const int v = m[0]; int q[8] = { m[-2], m[2], m[-2 * w], m[2 * w], m[-2 * w - 2], m[-2 * w + 2], m[2 * w - 2], m[2 * w + 2] };
		std::sort(q, q + 8); const int e = v > q[6] ? v - q[6] : q[1] - v;	/* one more defect among the neighbours is allowed */
		if (e <= 12 + 4 * (q[6] - q[1])) return false;
		const int side = 3 * (m[-1] + m[1]) - (m[-3] + m[3] + m[-1 - 2 * w] + m[-1 + 2 * w] + m[1 - 2 * w] + m[1 + 2 * w]);	/* 6 x how much they stand out */
		const int above = 3 * (m[-w] + m[w]) - (m[-3 * w] + m[3 * w] + m[-w - 2] + m[-w + 2] + m[w - 2] + m[w + 2]);
		return std::max(std::abs(side), std::abs(above)) < e;
	};
	std::vector<uint32_t> out;
	if (list) { for (uint32_t i : *list) if (bad(a.d.get() + i)) out.push_back(i); return out; }
	std::vector<std::vector<uint32_t>> rows(a.h);
	parallel(a.h, 32, [&](int from, int to) {
		std::vector<uint8_t> maybe(w);
		for (int y = std::max(from, 3); y < std::min(to, a.h - 3); y++) {
			const uint16_t *m = a.row(y), *u = m - 2 * w, *d = m + 2 * w;
			for (int x = 3; x < w - 3; x++) {
				/* at most one of the four may be on the same side */
				const int v = m[x]; const int up = (v > m[x - 2] + 12) + (v > m[x + 2] + 12) + (v > u[x] + 12) + (v > d[x] + 12), down = (v + 12 < m[x - 2]) + (v + 12 < m[x + 2]) + (v + 12 < u[x]) + (v + 12 < d[x]);
				maybe[x] = (up >= 3) | (down >= 3);
			}
			for (int x = 3; x < w - 3; x++) if (maybe[x] && bad(m + x)) rows[y].push_back(static_cast<uint32_t>(y) * w + x);
		}
	});
	for (auto &r : rows) out.insert(out.end(), r.begin(), r.end());
	return out;
}

/* Replace them by the median of the neighbours of the same colour */
void repair(P16 &a, const std::vector<uint32_t> &list)
{
	const int w = a.w;
	for (uint32_t i : list) {
		uint16_t *m = a.d.get() + i; int q[8] = { m[-2], m[2], m[-2 * w], m[2 * w], m[-2 * w - 2], m[-2 * w + 2], m[2 * w - 2], m[2 * w + 2] };
		std::sort(q, q + 8); m[0] = (q[3] + q[4] + 1) / 2;
	}
}

/* Focus detection pixels see another colour through half of their lens: replace them by the two opposite neighbours which differ least */
void fillFocusPixels(P16 &a, const std::vector<std::pair<uint8_t, uint8_t>> &list)
{
	const int w = a.w;
	parallel((a.h + 63) / 64, 4, [&](int from, int to) {
		for (int by = from; by < to; by++) for (auto [px, py] : list) {
			const int y = by * 64 + py; if (y < 2 || y >= a.h - 2) continue;
			for (int x = px; x < w - 2; x += 64) {
				if (x < 2) continue;
				uint16_t *m = a.row(y) + x; int best = 1 << 20, v = m[0];
				for (int d : { 2, 2 * w, 2 * w + 2, 2 * w - 2 }) { const int e = std::abs(m[-d] - m[d]); if (e < best) { best = e; v = (m[-d] + m[d] + 1) / 2; } }
				m[0] = v;
			}
		}
	});
}

/* Sum of each 2x2 block */
P16 blocks(const P16 &in)
{
	P16 out(in.w / 2, in.h / 2);
	parallel(out.h, 32, [&](int a, int b) {
		for (int y = a; y < b; y++) {
			const uint16_t *p = in.row(2 * y), *q = in.row(2 * y + 1); uint16_t *o = out.row(y);
			for (int x = 0; x < out.w; x++) o[x] = p[2 * x] + p[2 * x + 1] + q[2 * x] + q[2 * x + 1];
		}
	});
	return out;
}

/* Red minus blue of each 2x2 block, notices moving things with the same brightness as the background */
Plane<int16_t> redBlue(const P16 &in, int redX, int redY)
{
	Plane<int16_t> out(in.w / 2, in.h / 2);
	parallel(out.h, 32, [&](int a, int b) {
		for (int y = a; y < b; y++) {
			const uint16_t *r = in.row(2 * y + redY) + redX, *q = in.row(2 * y + 1 - redY) + 1 - redX; int16_t *o = out.row(y);
			for (int x = 0; x < out.w; x++) o[x] = r[2 * x] - q[2 * x];
		}
	});
	return out;
}

/* Average of each 4x4 block */
P16 quarter(const P16 &in)
{
	P16 out(in.w / 4, in.h / 4);
	parallel(out.h, 16, [&](int a, int b) {
		for (int y = a; y < b; y++) {
			uint16_t *o = out.row(y);
			for (int x = 0; x < out.w; x++) {
				unsigned s = 0;
				for (int j = 0; j < 4; j++) { const uint16_t *p = in.row(4 * y + j) + 4 * x; s += p[0] + p[1] + p[2] + p[3]; }
				o[x] = s / 16;
			}
		}
	});
	return out;
}

struct Shift { int16_t x = 0, y = 0; };
constexpr int kTile = 16;

unsigned sad(const P16 &a, const P16 &b, int x, int y, int bx, int by, int tw, int th)
{
	unsigned s = 0;
	for (int j = 0; j < th; j++) {
		const uint16_t *p = a.row(y + j) + x, *q = b.row(by + j) + bx;
		for (int i = 0; i < tw; i++) s += std::abs(static_cast<int>(p[i]) - q[i]);
	}
	return s;
}

/* Find the shift of every tile, starting with the shifts found on the coarser scale */
Plane<Shift> align(const P16 &ref, const P16 &alt, const Plane<Shift> *coarse, int radius, float noise)
{
	Plane<Shift> out((ref.w + kTile - 1) / kTile, (ref.h + kTile - 1) / kTile);
	parallel(out.h, 1, [&](int a, int b) {
		for (int ty = a; ty < b; ty++) for (int tx = 0; tx < out.w; tx++) {
			const int x = std::min(tx * kTile, std::max(ref.w - kTile, 0)), y = std::min(ty * kTile, std::max(ref.h - kTile, 0));
			const int tw = std::min(kTile, ref.w), th = std::min(kTile, ref.h);
			auto cost = [&](int dx, int dy) -> unsigned {
				const int bx = x + dx, by = y + dy;
				if (bx < 0 || by < 0 || bx + tw > alt.w || by + th > alt.h) return ~0u;
				return sad(ref, alt, x, y, bx, by, tw, th);
			};
			Shift start; unsigned best = cost(0, 0);
			if (coarse) {
				/* the shift of the coarse tile and of its neighbours */
				const int cx = std::min(tx / 4, coarse->w - 1), cy = std::min(ty / 4, coarse->h - 1);
				const int nx = std::clamp(cx + (tx % 4 < 2 ? -1 : 1), 0, coarse->w - 1), ny = std::clamp(cy + (ty % 4 < 2 ? -1 : 1), 0, coarse->h - 1);
				for (const Shift &s : { coarse->row(cy)[cx], coarse->row(cy)[nx], coarse->row(ny)[cx] }) {
					const unsigned c = cost(s.x * 4, s.y * 4);
					if (c < best) { best = c; start = { static_cast<int16_t>(s.x * 4), static_cast<int16_t>(s.y * 4) }; }
				}
			}
			/* In flat areas noise decides, prefer small changes there */
			const float penalty = noise * tw * th * 0.02f; float bestCost = best; Shift found = start;
			for (int dy = -radius; dy <= radius; dy++) for (int dx = -radius; dx <= radius; dx++) {
				if (!dx && !dy) continue;
				const unsigned c = cost(start.x + dx, start.y + dy); if (c == ~0u) continue;
				const float t = c + penalty * std::sqrt(static_cast<float>(dx * dx + dy * dy));
				if (t < bestCost) { bestCost = t; found = { static_cast<int16_t>(start.x + dx), static_cast<int16_t>(start.y + dy) }; }
			}
			out.row(ty)[tx] = found;
		}
	});
	return out;
}

double sharpness(const P16 &g)
{
	std::atomic<uint64_t> sum{ 0 };
	parallel(g.h / 4, 16, [&](int a, int b) {
		uint64_t s = 0;
		for (int y = a; y < b; y++) { const uint16_t *p = g.row(4 * y); for (int x = 2; x < g.w; x++) { const int d = p[x] - p[x - 2]; s += d * d; } }
		sum += s;
	});
	return sum;
}

/* Box filter with the given radius, edges are repeated */
void box(const PF &in, PF &out, int r)
{
	const int w = in.w, h = in.h; PF tmp(w, h); const float n = 1.0f / (2 * r + 1);
	parallel(h, 16, [&](int a, int b) {
		for (int y = a; y < b; y++) {
			const float *p = in.row(y); float *o = tmp.row(y); float s = p[0] * (r + 1);
			for (int i = 1; i <= r; i++) s += p[std::min(i, w - 1)];
			for (int x = 0; x < w; x++) { o[x] = s * n; s += p[std::min(x + r + 1, w - 1)] - p[std::max(x - r, 0)]; }
		}
	});
	parallel(w, 64, [&](int a, int b) {
		std::vector<float> s(b - a);
		for (int x = a; x < b; x++) s[x - a] = tmp.row(0)[x] * (r + 1);
		for (int i = 1; i <= r; i++) { const float *p = tmp.row(std::min(i, h - 1)); for (int x = a; x < b; x++) s[x - a] += p[x]; }
		for (int y = 0; y < h; y++) {
			float *o = out.row(y); const float *p = tmp.row(std::min(y + r + 1, h - 1)), *q = tmp.row(std::max(y - r, 0));
			for (int x = a; x < b; x++) { o[x] = s[x - a] * n; s[x - a] += p[x] - q[x]; }
		}
	});
}

/* Noise of the 2x2 sums, from the differences between two aligned frames: variance = slope * signal + offset */
void measureNoise(const P16 &ref, const P16 &alt, const Plane<Shift> &shift, float black, float *slope, float *offset)
{
	constexpr int kBins = 24; std::vector<float> d2[kBins];
	for (int y = 2; y < ref.h - 2; y += 5) for (int x = 2; x < ref.w - 2; x += 5) {
		const Shift &s = shift.row(y / kTile)[x / kTile]; const int bx = x + s.x, by = y + s.y;
		if (bx < 0 || by < 0 || bx >= alt.w || by >= alt.h) continue;
		const float level = ref.row(y)[x]; if (level > 3900) continue;
		const float d = level - alt.row(by)[bx]; const int bin = static_cast<int>(std::sqrt(std::max(level - black, 0.0f) / 4096) * kBins);
		if (bin < kBins && d2[bin].size() < 40000) d2[bin].push_back(d * d);
	}
	double sw = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
	for (int i = 0; i < kBins; i++) {
		auto &v = d2[i]; if (v.size() < 200) continue;
		std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
		/* The median of the square of a normal distribution is 0.455 times the variance; a difference has twice the variance */
		const double var = v[v.size() / 2] / 0.455 / 2, x = std::pow((i + 0.5) / kBins, 2) * 4096, w = std::min<double>(v.size(), 4000) / std::pow(var + 1, 2);
		sw += w; sx += w * x; sy += w * var; sxx += w * x * x; sxy += w * x * var;
	}
	const double det = sw * sxx - sx * sx;
	double a = det > 0 ? (sw * sxy - sx * sy) / det : 0, b = sw > 0 ? (sy - a * sx) / sw : 4;
	if (a < 0) { a = 0; b = sw > 0 ? sy / sw : 4; }
	*slope = std::max(a, 0.001); *offset = std::max(b, 1.0);
}

/*
 * Noise reduction on several scales ("a trous" wavelets): structures which are not
 * clearly stronger than the noise are removed. sigma is the noise of each pixel, or
 * 1 if it's empty.
 */
void denoise(PF &q, const PF *sigma, const std::vector<float> &strength)
{
	static const float response[] = { 0.889f, 0.200f, 0.0857f, 0.0413f, 0.0202f, 0.0101f };
	const int w = q.w, h = q.h; PF low(w, h), tmp(w, h), sum(w, h); std::fill_n(sum.d.get(), static_cast<size_t>(w) * h, 0.0f);
	for (size_t level = 0; level < strength.size(); level++) {
		const int s = 1 << level; const float limit = strength[level] * response[level];
		auto mirror = [](int i, int n) { i = i < 0 ? -i : i; return i >= n ? std::max(2 * n - 2 - i, 0) : i; };
		parallel(h, 16, [&](int a, int b) {
			for (int y = a; y < b; y++) {
				const float *p = q.row(y); float *o = tmp.row(y); const int l = std::min(2 * s, w), r = std::max(w - 2 * s, l);
				auto edge = [&](int x) { o[x] = 0.375f * p[x] + 0.25f * (p[mirror(x - s, w)] + p[mirror(x + s, w)]) + 0.0625f * (p[mirror(x - 2 * s, w)] + p[mirror(x + 2 * s, w)]); };
				for (int x = 0; x < l; x++) edge(x);
				for (int x = l; x < r; x++) o[x] = 0.375f * p[x] + 0.25f * (p[x - s] + p[x + s]) + 0.0625f * (p[x - 2 * s] + p[x + 2 * s]);
				for (int x = r; x < w; x++) edge(x);
			}
		});
		parallel(h, 16, [&](int a, int b) {
			for (int y = a; y < b; y++) {
				const float *c = tmp.row(y), *u = tmp.row(mirror(y - s, h)), *d = tmp.row(mirror(y + s, h)), *uu = tmp.row(mirror(y - 2 * s, h)), *dd = tmp.row(mirror(y + 2 * s, h));
				float *o = low.row(y); const float *p = q.row(y); float *t = sum.row(y); const float *n = sigma ? sigma->row(y) : nullptr;
				for (int x = 0; x < w; x++) {
					o[x] = 0.375f * c[x] + 0.25f * (u[x] + d[x]) + 0.0625f * (uu[x] + dd[x]);
					const float v = p[x] - o[x], k = n ? limit * n[x] : limit, e = k * k, f = v * v;
					t[x] += f > e ? v * (1 - e / f) : 0.0f;
				}
			}
		});
		std::swap(q.d, low.d);
	}
	parallel(h, 32, [&](int a, int b) { for (int y = a; y < b; y++) { float *o = q.row(y); const float *t = sum.row(y); for (int x = 0; x < w; x++) o[x] += t[x]; } });
}

inline float srgb(float v) { return v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f; }

} /* namespace */

std::vector<uint8_t> stackFrames(const std::vector<const uint8_t *> &frames, const StackParams &p, StackInfo *info, const std::function<void(float)> &progress)
{
	const auto started = std::chrono::steady_clock::now(); auto last = started; StackInfo local; if (!info) info = &local;
	auto lap = [&](const char *name, float done) {
		const auto now = std::chrono::steady_clock::now(); info->times += std::string(name) + " " + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(now - last).count()) + " ms, "; last = now;
		if (progress) progress(done);
	};
	nThreads = p.threads > 0 ? p.threads : std::max(1u, std::thread::hardware_concurrency());
	const int w = p.width & ~3, h = p.height & ~1, n = frames.size(); const int bw = w / 2, bh = h / 2;

	/* ---- reference: the sharpest of the first three frames */
	std::vector<P16> raw(n), g0(n);
	int ref = 0; double bestSharp = -1;
	const int first = std::min(n, 3); std::vector<uint32_t> broken;
	for (int i = 0; i < first; i++) { raw[i] = unpack(frames[i], w, h, p.stride); fillFocusPixels(raw[i], p.focusPixels); broken = defects(raw[i], i ? &broken : nullptr); }
	if (n < 3 || getenv("NODEFECTS")) broken.clear();
	info->defects = broken.size();
	for (int i = 0; i < first; i++) {
		repair(raw[i], broken); g0[i] = blocks(raw[i]); const double s = sharpness(g0[i]);
		if (s > bestSharp * 1.03) { bestSharp = s; ref = i; }
	}
	info->reference = ref; const P16 r1 = quarter(g0[ref]), r2 = quarter(r1); const Plane<int16_t> refColour = redBlue(raw[ref], p.redX, p.redY);
	lap("unpack", 0.05f);

	/* ---- align and merge */
	const float black4 = p.black * 4; float slope = 0.2f, offset = 30; bool measured = false;
	Plane<float> sum(w, h), weight(bw, bh);
	parallel(h, 32, [&](int a, int b) { for (int y = a; y < b; y++) { const uint16_t *s = raw[ref].row(y); float *o = sum.row(y); for (int x = 0; x < w; x++) o[x] = s[x]; } });
	std::fill_n(weight.d.get(), static_cast<size_t>(bw) * bh, 1.0f);
	for (int i = 0; i < n; i++) {
		if (i == ref) continue;
		if (!raw[i].d) { raw[i] = unpack(frames[i], w, h, p.stride); fillFocusPixels(raw[i], p.focusPixels); repair(raw[i], broken); g0[i] = blocks(raw[i]); }
		const P16 a1 = quarter(g0[i]), a2 = quarter(a1); const float nl = std::sqrt(slope * 200 + offset);
		const Plane<Shift> s2 = align(r2, a2, nullptr, 4, nl / 16), s1 = align(r1, a1, &s2, 4, nl / 4), s0 = align(g0[ref], g0[i], &s1, 4, nl);
		if (!measured) { measureNoise(g0[ref], g0[i], s0, black4, &slope, &offset); measured = true; }
		const P16 &A = g0[i], &R = g0[ref], &src = raw[i]; const Plane<int16_t> altColour = redBlue(raw[i], p.redX, p.redY);

		/* Large differences: compare the average of each tile, in brightness and colour */
		Plane<float> trust(s0.w, s0.h);
		parallel(s0.h, 2, [&](int a, int b) {
			for (int ty = a; ty < b; ty++) for (int tx = 0; tx < s0.w; tx++) {
				const Shift s = s0.row(ty)[tx]; const int x0 = std::max(tx * kTile, -s.x), y0 = std::max(ty * kTile, -s.y), x1 = std::min({ (tx + 1) * kTile, bw, bw - s.x }), y1 = std::min({ (ty + 1) * kTile, bh, bh - s.y });
				int64_t level = 0, d = 0, c = 0; const int count = (x1 - x0) * (y1 - y0); if (x1 <= x0 || y1 <= y0 || count < 16) { trust.row(ty)[tx] = 0; continue; }
				for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) { level += R.row(y)[x]; d += A.row(y + s.y)[x + s.x] - R.row(y)[x]; c += altColour.row(y + s.y)[x + s.x] - refColour.row(y)[x]; }
				const float l = std::max(static_cast<float>(level) / count - black4, 0.0f), sd = std::sqrt((slope * l + offset) * 2 / count);
				const float t = std::max(std::abs(static_cast<float>(d)) / count / (3.5f * sd + 0.05f * l), std::abs(static_cast<float>(c)) / count / (3.5f * 0.71f * sd + 0.03f * l));
				trust.row(ty)[tx] = std::clamp(2 - t, 0.0f, 1.0f);
			}
		});

		parallel(bh, 16, [&](int from, int to) {
			std::vector<float> acc(static_cast<size_t>(bw) * 4), wsum(bw), diff(bw + 2);
			for (int y = from; y < to; y++) {
				std::fill(acc.begin(), acc.end(), 0.0f); std::fill(wsum.begin(), wsum.end(), 0.0f);
				const uint16_t *rr = R.row(y);
				/* Two rows of overlapping tiles with raised cosine windows */
				const float fy = (y + 0.5f) / kTile - 0.5f; const int ty0 = static_cast<int>(std::floor(fy)); const float py = fy - ty0, wy1 = 0.5f - 0.5f * std::cos(static_cast<float>(M_PI) * py);
				for (int k = 0; k < 2; k++) {
					const int ty = std::clamp(ty0 + k, 0, s0.h - 1); const float wy = k ? wy1 : 1 - wy1; if (wy < 1e-4f) continue;
					for (int tx = 0; tx < s0.w; tx++) {
						const Shift s = s0.row(ty)[tx]; const float wt = wy * trust.row(ty)[tx]; if (wt < 1e-4f) continue;
						int x0 = tx * kTile - kTile / 2, x1 = x0 + 2 * kTile; if (tx == 0) x0 = 0; if (tx == s0.w - 1) x1 = bw;
						/* limits of the shifted image, with a border of one for the filter */
						const int lx = std::max({ x0, 1 - s.x, 1 }), hx = std::min({ x1, A.w - 1 - s.x, bw - 1 }); const int ay = y + s.y;
						if (ay < 1 || ay >= A.h - 1 || y < 1 || y >= bh - 1) continue;
						for (int x = lx; x < hx; x++) {
							/* Average difference of 3x3 blocks compared to the noise */
							int d = 0, c = 0;
							for (int j = -1; j <= 1; j++) {
								const uint16_t *q = A.row(ay + j) + x + s.x, *t = R.row(y + j) + x; d += q[-1] - t[-1] + q[0] - t[0] + q[1] - t[1];
								const int16_t *qc = altColour.row(ay + j) + x + s.x, *tc = refColour.row(y + j) + x; c += qc[-1] - tc[-1] + qc[0] - tc[0] + qc[1] - tc[1];
							}
							/* The colour difference has half of the variance */
							const float level = std::max(rr[x] - black4, 0.0f), var = slope * level + offset, ratio = std::max(static_cast<float>(d) * d, 2.0f * c * c) / (9 * 2 * 5 * var);
							if (ratio >= 3) continue;
							const float same = ratio <= 1 ? 1 : 1 - (ratio - 1) / 2; const float fx = (x + 0.5f) / kTile - tx - 0.5f;
							const float wx = (fx < 0 && tx == 0) || (fx > 0 && tx == s0.w - 1) ? 1 : 0.5f + 0.5f * std::cos(static_cast<float>(M_PI) * std::clamp(fx, -1.0f, 1.0f)); const float f = wx * wt * same;
							const uint16_t *u = src.row(2 * ay) + 2 * (x + s.x), *v = src.row(2 * ay + 1) + 2 * (x + s.x); float *o = &acc[4 * x];
							o[0] += f * u[0]; o[1] += f * u[1]; o[2] += f * v[0]; o[3] += f * v[1]; wsum[x] += f;
						}
					}
				}
				float *q0 = sum.row(2 * y), *q1 = sum.row(2 * y + 1), *ww = weight.row(y);
				for (int x = 0; x < bw; x++) { q0[2 * x] += acc[4 * x]; q0[2 * x + 1] += acc[4 * x + 1]; q1[2 * x] += acc[4 * x + 2]; q1[2 * x + 1] += acc[4 * x + 3]; ww[x] += wsum[x]; }
			}
		});
		raw[i] = P16(); g0[i] = P16();
		if (progress) progress(0.05f + 0.5f * (i + 1) / n);
	}
	double used = 0; for (int y = 0; y < bh; y += 8) for (int x = 0; x < bw; x += 8) used += weight.row(y)[x];
	info->used = used / (((bh + 7) / 8) * ((bw + 7) / 8)); info->noise[0] = slope; info->noise[1] = offset;
	raw.clear(); g0.clear(); lap("align+merge", 0.55f);

	/* ---- shading and white balance; the smallest gain is 1, so clipped areas stay white */
	PF cfa(w, h); const float dark = std::min(p.gain / 16, 1.0f); const float lo = std::min({ p.wb[0], p.wb[1], p.wb[2] }), scale = 1 / (1023 - p.black);
	parallel(h, 16, [&](int a, int b) {
		for (int y = a; y < b; y++) {
			const float *s = sum.row(y), *ww = weight.row(y / 2); float *o = cfa.row(y); const float py = ((y + 0.5f) * 2 / h - 1) * p.corner[1]; const bool redRow = (y & 1) == p.redY;
			const float black[2] = { p.black + p.blackOffset[(y & 1) * 2] * dark, p.black + p.blackOffset[(y & 1) * 2 + 1] * dark };
			for (int x = 0; x < w; x++) {
				const bool redCol = (x & 1) == p.redX; const int c = redRow ? (redCol ? 0 : 1) : (redCol ? 1 : 2);
				const float px = ((x + 0.5f) * 2 / w - 1) * p.corner[0], r2_ = px * px + py * py, *k = p.shading[c];
				const float g = (1 + r2_ * (k[0] + r2_ * (k[1] + r2_ * k[2]))) * p.wb[c] / lo;
				o[x] = std::min((s[x] / ww[x / 2] - black[x & 1]) * scale * g, 1.0f);
			}
		}
	});
	sum = PF();

	/* ---- demosaicing: green along the edges (Hamilton-Adams), then the colour differences */
	PF G(w, h); auto at = [&](const PF &q, int y, int x) { return q.row(y < 0 ? -y : y >= h ? 2 * h - 2 - y : y)[x < 0 ? -x : x >= w ? 2 * w - 2 - x : x]; };
	parallel(h, 16, [&](int a, int b) {
		for (int y = a; y < b; y++) {
			const float *m = cfa.row(y); float *o = G.row(y); const bool redRow = (y & 1) == p.redY; const bool inside = y >= 2 && y < h - 2;
			const float *u1 = cfa.row(std::max(y - 1, 0)), *d1 = cfa.row(std::min(y + 1, h - 1)), *u2 = cfa.row(inside ? y - 2 : y), *d2 = cfa.row(inside ? y + 2 : y);
			for (int x = 0; x < w; x++) {
				const bool green = redRow != ((x & 1) == p.redX);
				if (green) { o[x] = m[x]; continue; }
				if (!inside || x < 2 || x >= w - 2) { o[x] = 0.25f * (at(cfa, y - 1, x) + at(cfa, y + 1, x) + at(cfa, y, x - 1) + at(cfa, y, x + 1)); continue; }
				const float lh = 2 * m[x] - m[x - 2] - m[x + 2], lv = 2 * m[x] - u2[x] - d2[x];
				const float gh = std::abs(m[x - 1] - m[x + 1]) + std::abs(lh) + 1e-5f, gv = std::abs(u1[x] - d1[x]) + std::abs(lv) + 1e-5f;
				const float eh = 0.5f * (m[x - 1] + m[x + 1]) + 0.25f * lh, ev = 0.5f * (u1[x] + d1[x]) + 0.25f * lv;
				/* Weighted by the inverse squared gradients */
				const float kh = gv * gv, kv = gh * gh; float v = (kh * eh + kv * ev) / (kh + kv);
				const float mn = std::min({ m[x - 1], m[x + 1], u1[x], d1[x] }), mx = std::max({ m[x - 1], m[x + 1], u1[x], d1[x] }); const float slack = 0.5f * (mx - mn);
				o[x] = std::clamp(v, mn - slack, mx + slack);
			}
		}
	});
	/* Colour differences on the block grid, then bilinear interpolation: R - G at the red, B - G at the blue pixels */
	PF cr(bw, bh), cb(bw, bh);
	parallel(bh, 16, [&](int a, int b) {
		for (int y = a; y < b; y++) for (int x = 0; x < bw; x++) {
			const int ry = 2 * y + p.redY, rx = 2 * x + p.redX, by = 2 * y + 1 - p.redY, bx = 2 * x + 1 - p.redX;
			cr.row(y)[x] = cfa.row(ry)[rx] - G.row(ry)[rx]; cb.row(y)[x] = cfa.row(by)[bx] - G.row(by)[bx];
		}
	});
	cfa = PF(); lap("demosaic", 0.65f);

	/* ---- noise reduction. The noise of the merged image is known for every pixel: it depends on the brightness, the
	   number of frames and the shading correction */
	const float varA = slope, varB = offset / 4;	/* variance of a single raw pixel = varA * signal + varB */
	const float frameNoise = std::sqrt((varA * 40 + varB) / std::max(info->used, 1.0f)) * scale, strength = frameNoise * 400;	/* about 1 for a slightly noisy image */
	auto shade = [&](int c, float px, float py) { const float r = px * px + py * py, *k = p.shading[c]; return 1 + r * (k[0] + r * (k[1] + r * k[2])); };
	PF guide(bw, bh), sigma(bw, bh);
	parallel(bh, 16, [&](int a, int b) {
		for (int y = a; y < b; y++) {
			const float *u = G.row(2 * y), *v = G.row(2 * y + 1), *n = weight.row(y); float *o = sigma.row(y); const float py = ((y + 0.5f) * 2 / bh - 1) * p.corner[1];
			for (int x = 0; x < bw; x++) {
				const float px = ((x + 0.5f) * 2 / bw - 1) * p.corner[0], g = shade(1, px, py) / lo, level = std::max(0.25f * (u[2 * x] + u[2 * x + 1] + v[2 * x] + v[2 * x + 1]) / (g * scale), 0.0f);
				o[x] = scale * g * std::sqrt((varA * level + varB) / n[x]);
			}
		}
	});
	{
		PF smooth(bw, bh); box(sigma, smooth, 3); sigma = std::move(smooth);
		/* The noise of the red and blue pixels grows with the white balance */
		const float more = std::clamp(strength / 4, 0.0f, 1.0f); const std::vector<float> k = { 3.5f + more, 3.5f + more, 3.0f + 1.5f * more, 2.5f + 2 * more, 2 + 2 * more, 1 + 2 * more };
		for (int c : { 0, 2 }) {
			PF &q = c ? cb : cr, own(bw, bh); const float factor = std::sqrt(p.wb[c] * p.wb[c] * (c ? 1.0f : 1.1f) + 0.7f);
			parallel(bh, 32, [&](int a, int b) { for (int y = a; y < b; y++) for (int x = 0; x < bw; x++) own.row(y)[x] = sigma.row(y)[x] * factor; });
			denoise(q, &own, k);
		}
		/* Green carries the details: transform to a constant noise level, keep a little grain */
		auto forward = [&](float v, float g) { return 2 / varA * std::sqrt(std::max(varA * v / g + 0.375f * varA * varA + varB, 0.0f)); };
		auto backward = [&](float f, float g) { const float t = f * varA / 2; return (t * t - 0.375f * varA * varA - varB) / varA * g; };
		PF f(w, h), n(w, h);
		parallel(h, 16, [&](int a, int b) { for (int y = a; y < b; y++) { const float py = ((y + 0.5f) * 2 / h - 1) * p.corner[1]; for (int x = 0; x < w; x++) { const float g = shade(1, ((x + 0.5f) * 2 / w - 1) * p.corner[0], py) / lo * scale; f.row(y)[x] = forward(G.row(y)[x], g); n.row(y)[x] = 1 / std::sqrt(weight.row(y / 2)[x / 2]); } } });
		const float some = std::min(strength, 1.0f);
		denoise(f, &n, { 1.3f + 1.4f * some + 1.8f * more, 1.4f + 0.9f * some + 1.4f * more, 1.4f + 0.7f * some + 1.3f * more, 1.2f + 0.6f * some + 1.4f * more, 0.8f + 0.4f * some + 1.5f * more });
		parallel(h, 16, [&](int a, int b) { for (int y = a; y < b; y++) { const float py = ((y + 0.5f) * 2 / h - 1) * p.corner[1]; for (int x = 0; x < w; x++) { const float g = shade(1, ((x + 0.5f) * 2 / w - 1) * p.corner[0], py) / lo * scale; float &o = G.row(y)[x]; if (o < 0.98f) o = 0.12f * o + 0.88f * backward(f.row(y)[x], g); } } });
		weight = PF();
	}
	parallel(bh, 16, [&](int a, int b) { for (int y = a; y < b; y++) { const float *u = G.row(2 * y), *v = G.row(2 * y + 1); float *o = guide.row(y); for (int x = 0; x < bw; x++) o[x] = std::max(0.25f * (u[2 * x] + u[2 * x + 1] + v[2 * x] + v[2 * x + 1]), 0.0f); } });
	sigma = PF(); lap("noise", 0.74f);

	/* ---- brightness: local tone mapping on a small image */
	const int f = 8, sw = (w + f - 1) / f, sh = (h + f - 1) / f; PF small(sw, sh);
	auto luma = [&](float r, float g, float b) { return 0.25f * r + 0.65f * g + 0.10f * b; };
	parallel(sh, 8, [&](int a, int b) {
		for (int y = a; y < b; y++) for (int x = 0; x < sw; x++) {
			float s = 0; int c = 0;
			for (int j = y * f / 2; j < std::min((y + 1) * f / 2, bh); j++) for (int i = x * f / 2; i < std::min((x + 1) * f / 2, bw); i++) { const float g = guide.row(j)[i]; s += luma(g + cr.row(j)[i], g, g + cb.row(j)[i]); c++; }
			small.row(y)[x] = c ? std::max(s / c, 1e-5f) : 1e-5f;
		}
	});
	/* Haze: light scattered in the lens lies evenly over the picture. The darkest spots show how much it is; most of it is
	   taken away, but never more than a tenth of the average brightness, so that real fog stays fog */
	float haze[3] = {};
	{
		std::vector<float> s(small.d.get(), small.d.get() + static_cast<size_t>(sw) * sh); const size_t n = std::max<size_t>(s.size() / 250, 4); std::nth_element(s.begin(), s.begin() + n, s.end()); const float limit = s[n]; std::nth_element(s.begin(), s.begin() + s.size() / 2, s.end()); const float middle = s[s.size() / 2];
		double sum[3] = {}; int c = 0;
		for (int y = 0; y < sh; y++) for (int x = 0; x < sw; x++) if (small.row(y)[x] <= limit) for (int j = y * f / 2; j < std::min((y + 1) * f / 2, bh); j++) for (int i = x * f / 2; i < std::min((x + 1) * f / 2, bw); i++) { const float g = guide.row(j)[i]; sum[0] += g + cr.row(j)[i]; sum[1] += g; sum[2] += g + cb.row(j)[i]; c++; }
		if (c && !getenv("NOHAZE")) for (int i = 0; i < 3; i++) haze[i] = std::max(0.75 * sum[i] / c, 0.0);
		const float all = luma(haze[0], haze[1], haze[2]), most = 0.1f * middle; if (all > most) for (float &v : haze) v *= most / all;
		const float off = luma(haze[0], haze[1], haze[2]); for (size_t i = 0; i < static_cast<size_t>(sw) * sh; i++) small.d.get()[i] = std::max(small.d.get()[i] - off, 1e-5f);
		info->haze = middle > 0 ? off / middle : 0;
	}
	guide = PF();
	std::vector<float> sorted(small.d.get(), small.d.get() + static_cast<size_t>(sw) * sh); std::sort(sorted.begin(), sorted.end());
	double logMean = 0; for (float v : sorted) logMean += std::log2(v + 0.002);
	logMean /= sorted.size();
	if (p.meter[2] > 0 && p.meter[3] > 0) {
		double s = 0; int c = 0; for (int y = std::max(static_cast<int>(p.meter[1] * sh), 0); y < std::min(static_cast<int>((p.meter[1] + p.meter[3]) * sh) + 1, sh); y++) for (int x = std::max(static_cast<int>(p.meter[0] * sw), 0); x < std::min(static_cast<int>((p.meter[0] + p.meter[2]) * sw) + 1, sw); x++) { s += std::log2(small.row(y)[x] + 0.002); c++; }
		if (c) logMean = 0.2 * logMean + 0.8 * s / c;
	}
	const float want = std::exp2(p.ev), p995 = sorted[sorted.size() * 995 / 1000];
	/* Bring the average to a medium grey; bright spots may be compressed, but not more than 1.3 stops beyond white */
	/* and there's no point in brightening something which consists of noise only */
	const float noiseLevel = std::sqrt(offset) / 2 / std::sqrt(info->used) / (1023 - p.black), visible = std::clamp((sorted[sorted.size() / 2] / noiseLevel - 0.3f) / 1.7f, 0.0f, 1.0f), most = 3 + 11 * visible * visible * (3 - 2 * visible);
	float expo = 0.15f * want / std::exp2(static_cast<float>(logMean)); expo = std::clamp(expo, 0.7f * std::min(want, 1.0f), std::max(want, std::min((p.meter[2] > 0 ? 6.0f : 2.5f) * std::max(want, 1.0f) / p995, most))); if (const char *e = getenv("EXPO")) expo = atof(e); info->exposure = expo;
	PF lg(sw, sh), mean(sw, sh), sq(sw, sh), t(sw, sh), ka(sw, sh), kb(sw, sh);
	parallel(sh, 16, [&](int a, int b) { for (int y = a; y < b; y++) for (int x = 0; x < sw; x++) { const float v = std::log2(small.row(y)[x] * expo + 0.002f); lg.row(y)[x] = v; t.row(y)[x] = v * v; } });
	const int gr = std::max(sw / 24, 4); box(lg, mean, gr); box(t, sq, gr);
	parallel(sh, 16, [&](int a, int b) { for (int y = a; y < b; y++) for (int x = 0; x < sw; x++) { const float var = std::max(sq.row(y)[x] - mean.row(y)[x] * mean.row(y)[x], 0.0f), k = var / (var + 0.5f); ka.row(y)[x] = k; kb.row(y)[x] = mean.row(y)[x] * (1 - k); } });
	box(ka, t, gr); std::swap(ka.d, t.d); box(kb, t, gr); std::swap(kb.d, t.d);
	/* Evening out bright and dark areas leaves a bright sky or window light grey. What the sensor saw as (almost) white
	   becomes white again: the brightest areas are raised most, a medium grey hardly. And the darkest spots become black,
	   that takes away the milky look of pictures against the light */
	const float middle = std::log2(0.18f), compress = 0.72f;
	auto balance = [&](float base) { return expo * std::exp2((middle - base) * (1 - compress) * (base < middle ? 0.8f : 1.0f)); };
	float whiteAt = 1, raise = 0, blackAt = 0;
	if (!getenv("NOWHITE")) {
		std::vector<float> m(static_cast<size_t>(sw) * sh);
		parallel(sh, 16, [&](int a, int b) { for (int y = a; y < b; y++) for (int x = 0; x < sw; x++) m[static_cast<size_t>(y) * sw + x] = small.row(y)[x] * balance(ka.row(y)[x] * lg.row(y)[x] + kb.row(y)[x]); });
		std::sort(m.begin(), m.end()); whiteAt = std::max(m[m.size() * 998 / 1000], 0.02f);
		const float top = sorted[sorted.size() * 998 / 1000] * std::max(expo, 1.0f), z = std::clamp((top - 0.25f) / 0.6f, 0.0f, 1.0f);
		raise = (std::clamp(1.3f / whiteAt, 1.0f, 2.2f) - 1) * z * z * (3 - 2 * z);
		blackAt = std::min(0.7f * m[m.size() * 3 / 1000], 0.010f) * std::min(want, 1.0f);
	}
	info->white = whiteAt * (1 + raise); info->black = blackAt;
	lap("tone", 0.78f);

	/* ---- the picture: colour matrix, tone curve */
	std::vector<uint8_t> out(static_cast<size_t>(w) * h * 3); Plane<float> Y(w, h); Plane<float> C1(w, h), C2(w, h);
	std::vector<float> curve(4097);
	for (int i = 0; i <= 4096; i++) {
		/* A soft shoulder up to 2.0 and a slight S-shape on top of sRGB */
		const float x = i / 4096.0f * 2, s = x < 0.6f ? x : 0.6f + 0.4f * (1 - std::exp(-(x - 0.6f) / 0.4f)) / (1 - std::exp(-1.4f / 0.4f)); const float v = srgb(std::min(s, 1.0f));
		curve[i] = v + 0.10f * (v * v * (3 - 2 * v) - v);
	}
	auto tone = [&](float v) { const float x = std::clamp(v, 0.0f, 1.9999f) * 2048; const int i = static_cast<int>(x); return curve[i] + (x - i) * (curve[i + 1] - curve[i]); };
	auto bilinear = [](const PF &q, float x, float y) {
		x = std::clamp(x, 0.0f, q.w - 1.001f); y = std::clamp(y, 0.0f, q.h - 1.001f); const int i = static_cast<int>(x), j = static_cast<int>(y); const float a = x - i, b = y - j; const float *u = q.row(j) + i, *v = q.row(std::min(j + 1, q.h - 1)) + i;
		return (1 - b) * (u[0] + a * (u[1] - u[0])) + b * (v[0] + a * (v[1] - v[0]));
	};
	parallel(h, 8, [&](int a, int b) {
		for (int y = a; y < b; y++) {
			const float *g = G.row(y); float *oy = Y.row(y), *o1 = C1.row(y), *o2 = C2.row(y);
			for (int x = 0; x < w; x++) {
				const float dr = bilinear(cr, (x - p.redX) * 0.5f, (y - p.redY) * 0.5f), db = bilinear(cb, (x - 1 + p.redX) * 0.5f, (y - 1 + p.redY) * 0.5f);
				float R = g[x] + dr - haze[0], Gr = g[x] - haze[1], B = g[x] + db - haze[2];
				/* Close to clipping there's no reliable colour */
				const float top = std::max({ R, Gr, B }); if (top > 0.92f) { const float m = std::min((top - 0.92f) / 0.08f, 1.0f), l = luma(R, Gr, B); R += m * (l - R); Gr += m * (l - Gr); B += m * (l - B); }
				const float l = std::max(luma(R, Gr, B), 0.0f) * expo + 0.002f, sx = (x + 0.5f) / f - 0.5f, sy = (y + 0.5f) / f - 0.5f;
				const float ll = std::log2(l), base = bilinear(ka, sx, sy) * ll + bilinear(kb, sx, sy); float gain = balance(base); const float u = std::min(gain * std::max(luma(R, Gr, B), 0.0f) / whiteAt, 1.0f); gain *= 1 + raise * u * u * std::sqrt(u);
				const float *m = p.ccm, scaleUp = 1 / (1 - blackAt); float r = gain * (m[0] * R + m[1] * Gr + m[2] * B), gg = gain * (m[3] * R + m[4] * Gr + m[5] * B), bb = gain * (m[6] * R + m[7] * Gr + m[8] * B);
				r = (r - blackAt) * scaleUp; gg = (gg - blackAt) * scaleUp; bb = (bb - blackAt) * scaleUp;
				r = tone(r); gg = tone(gg); bb = tone(bb); const float yy = 0.299f * r + 0.587f * gg + 0.114f * bb; oy[x] = yy; o1[x] = r - yy; o2[x] = bb - yy;
			}
		}
	});
	G = PF(); cr = PF(); cb = PF(); lap("colours", 0.88f);

	/* ---- brightness noise and sharpening: a small bilateral filter, and the difference to it */
	const float grain = std::clamp(frameNoise * std::sqrt(expo) * 1.2f, 0.004f, 0.04f), inv = 1 / (2 * grain * grain * 4), sharpen = std::clamp(1.1f - strength * 0.12f, 0.35f, 1.1f), keep = std::clamp(1 - strength * 0.12f, 0.25f, 0.95f);
	static const float space[5][5] = { { .1f, .25f, .35f, .25f, .1f }, { .25f, .6f, .8f, .6f, .25f }, { .35f, .8f, 1, .8f, .35f }, { .25f, .6f, .8f, .6f, .25f }, { .1f, .25f, .35f, .25f, .1f } };
	parallel(h, 8, [&](int a, int b) {
		for (int y = a; y < b; y++) {
			const float *m = Y.row(y), *o1 = C1.row(y), *o2 = C2.row(y); uint8_t *o = &out[static_cast<size_t>(y) * w * 3];
			for (int x = 0; x < w; x++) {
				float v = m[x];
				if (y >= 2 && y < h - 2 && x >= 2 && x < w - 2) {
					float s = 0, k = 0, blur = 0;
					for (int j = -2; j <= 2; j++) { const float *q = Y.row(y + j) + x; for (int i = -2; i <= 2; i++) { const float d = q[i] - v, e = d * d * inv, c = space[j + 2][i + 2], z = c / (1 + e + e * e); s += z * q[i]; k += z; blur += c * q[i]; } }
					const float smooth = s / k, detail = v - smooth, edge = smooth - blur / 10.4f + detail * keep;
					v = smooth + detail * keep + sharpen * std::clamp(edge, -0.08f, 0.08f);
				}
				const float r = v + o1[x], bb = v + o2[x], g = v - (0.299f * o1[x] + 0.114f * o2[x]) / 0.587f;
				o[3 * x] = std::clamp(r, 0.0f, 1.0f) * 255 + 0.5f; o[3 * x + 1] = std::clamp(g, 0.0f, 1.0f) * 255 + 0.5f; o[3 * x + 2] = std::clamp(bb, 0.0f, 1.0f) * 255 + 0.5f;
			}
		}
	});
	lap("sharpen", 1.0f);
	info->times += "total " + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(last - started).count()) + " ms";
	return out;
}
