/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "steady.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
/* Four pixels at once, the compiler makes NEON of it */
typedef float Four __attribute__((vector_size(16))); typedef int FourInt __attribute__((vector_size(16)));
inline Four four(float v) { return Four{ v, v, v, v }; }
inline Four size(Four v) { return reinterpret_cast<Four>(reinterpret_cast<FourInt>(v) & 0x7fffffff); }
inline float sum(Four v) { return v[0] + v[1] + v[2] + v[3]; }
}

bool MotionFinder::refine(const Level &cur, const Level &prev, float gain, int step, int rounds, Motion &m, float &spread, float &part, float &left, float &cost) const
{
	const int W = cur.w, H = cur.h; const float cx = W * .5f - .5f, cy = H * .5f - .5f, toUnit = 2.0f / W;	/* turn and grow in units of similar size as the shift */
	for (int round = 0; round < rounds; round++) {
		double A[4][4] = {}, b[4] = {}; int n = 0, good = 0; int histogram[256] = {}, plain[256] = {}, total = 0; float misfit = 0;
		const float limit = std::max(spread * 2.2f, 1.0f), a11 = 1 + m.grow, a12 = -m.turn; const Four end = four(limit * 2), toEnd = four(1 / (limit * 2));
		for (int y = 2; y < H - 2; y += step) {
			Four sums[14] = {}; const float *c = &cur.v[static_cast<size_t>(y) * W]; const float dy = y - cy; int first = 2 + (y / step & 1) * (step / 2), last = (W - 3 - first) / step, begin = 0;	/* positions in steps */
			/* The part of the line which lies in the other image */
			auto cut = [&](float at0, float slope, float low, float high) { if (std::abs(slope) < 1e-6f) { if (at0 < low || at0 > high) last = -1; return; } float u = (low - at0) / slope, v = (high - at0) / slope; if (u > v) std::swap(u, v); const int from = static_cast<int>(std::ceil(std::clamp(u, 0.0f, 1e4f))), to = static_cast<int>(std::floor(std::clamp(v, -1.0f, 1e4f))); begin = std::max(begin, from); last = std::min(last, to); };
			const float px0 = cx + m.x + a11 * (first - cx) + a12 * dy, py0 = cy + m.y - a12 * (first - cx) + a11 * dy, sx = a11 * step, sy = -a12 * step;
			cut(px0, sx, 1.01f, W - 2.01f); cut(py0, sy, 1.01f, H - 2.01f);
			const Four ramp = { 0, 1, 2, 3 };
			for (int i = begin; i + 3 <= last; i += 4) {
				const Four k = four(i) + ramp, px = four(px0) + k * sx, py = four(py0) + k * sy, dx = four(first - cx) + k * static_cast<float>(step); const FourInt ix = __builtin_convertvector(px, FourInt), iy = __builtin_convertvector(py, FourInt); const Four fx = px - __builtin_convertvector(ix, Four), fy = py - __builtin_convertvector(iy, Four);
				Four p0, p1, q0, q1, v, l, rr, u, d; for (int e = 0; e < 4; e++) { const float *p = &prev.v[iy[e] * W + ix[e]]; p0[e] = p[0]; p1[e] = p[1]; q0[e] = p[W]; q1[e] = p[W + 1]; const float *o = c + first + (i + e) * step; v[e] = o[0]; l[e] = o[-1]; rr[e] = o[1]; u[e] = o[-W]; d[e] = o[W]; }
				const Four top = p0 + (p1 - p0) * fx, low = q0 + (q1 - q0) * fx, res = (top + (low - top) * fy) * gain - v, far = size(res), gx = (rr - l) * .5f, gy = (d - u) * .5f;
				/* Flat parts fit to every motion, they mustn't decide what an exception is */
				const Four sq = gx * gx + gy * gy, detail = sq < 200.0f ? sq : four(200); const Four bins = far * 8.0f; const FourInt bin = __builtin_convertvector(bins < 255.0f ? bins : four(255), FourInt), weight = __builtin_convertvector(detail, FourInt);
				for (int e = 0; e < 4; e++) { plain[bin[e]]++; histogram[bin[e]] += weight[e]; total += weight[e]; }
				n += 4; misfit += sum((detail + 2.0f) * (far < 16.0f ? far : four(16)));
				/* Something else moves here, or it was covered: less and less weight, then none (Tukey) */
				const Four q = res * toEnd, h = 1.0f - q * q; const Four w = far < end ? h * h : four(0); const FourInt fits = far < limit; good -= fits[0] + fits[1] + fits[2] + fits[3];
				const Four gt = (gy * dx - gx * dy) * toUnit, gg = (gx * dx + gy * dy) * toUnit, wx = w * gx, wy = w * gy, wt = w * gt, wg = w * gg;
				sums[0] += wx * gx; sums[1] += wx * gy; sums[2] += wx * gt; sums[3] += wx * gg; sums[4] += wy * gy; sums[5] += wy * gt; sums[6] += wy * gg; sums[7] += wt * gt; sums[8] += wt * gg; sums[9] += wg * gg;
				sums[10] += wx * res; sums[11] += wy * res; sums[12] += wt * res; sums[13] += wg * res;
			}
			int k = 0; for (int i = 0; i < 4; i++) for (int j = i; j < 4; j++) A[i][j] += sum(sums[k++]);
			for (int i = 0; i < 4; i++) b[i] += sum(sums[10 + i]);
		}
		if (n < 200) return false;
		auto middle = [](const int *h, int64_t all) { int64_t half = 0; int at = 0; while (at < 255 && (half += h[at]) * 2 < all) at++; return (at + .5f) / 8 * 1.4826f; };
		spread = total > n / 4 ? middle(histogram, total) : middle(plain, n); left = middle(plain, n); cost = misfit / (total + 2 * n); part = static_cast<float>(good) / n;
		/* Without any structure in the image the result has to be "no motion", not a random one */
		const double least = n * .02; for (int i = 0; i < 4; i++) { A[i][i] += least * (i < 2 ? 1 : 4); for (int j = 0; j < i; j++) A[i][j] = A[j][i]; }
		double d[4] = {}; for (int i = 0; i < 4; i++) {	/* Gauss elimination, the matrix is positive definite */
			for (int k = i + 1; k < 4; k++) { const double f = A[k][i] / A[i][i]; for (int j = i; j < 4; j++) A[k][j] -= f * A[i][j]; b[k] -= f * b[i]; }
		}
		for (int i = 3; i >= 0; i--) { double s = b[i]; for (int j = i + 1; j < 4; j++) s -= A[i][j] * d[j]; d[i] = s / A[i][i]; }
		m.x -= d[0]; m.y -= d[1]; m.turn -= d[2] * toUnit; m.grow -= d[3] * toUnit;
		if (std::abs(d[0]) + std::abs(d[1]) + std::abs(d[2]) + std::abs(d[3]) < .01) break;
	}
	return std::abs(m.x) < W * .4f && std::abs(m.y) < H * .4f && std::abs(m.turn) < .3f && std::abs(m.grow) < .3f;
}

Tone Tone::of(const uint8_t *image, int stride, int width, int height, float noise)
{
	int count[256] = {}, all = 0; double mean = 0; for (int y = 0; y < height; y += 2) { const uint8_t *s = image + static_cast<size_t>(y) * stride; for (int x = 0; x < width; x += 2) count[s[x]]++; }
	for (int i = 0; i < 256; i++) { all += count[i]; mean += i * static_cast<double>(count[i]); } mean /= 255.0 * std::max(all, 1);
	auto at = [&](double part) { int sum = 0; for (int i = 0; i < 256; i++) if ((sum += count[i]) >= part * all) return i / 255.0f; return 1.0f; };
	/* The darkest hundredth becomes nearly black, the brightest parts get to 0.86, but on average not more than a medium grey. With much noise less of everything */
	Tone t; t.black = std::clamp(at(.01) - .03f, 0.0f, .09f); auto wanted = [&](float from, float to) { from = std::clamp((from - t.black) / (1 - t.black), .02f, .98f); return to * (1 - from * from) / std::max(from * (1 - to * from), 1e-3f); };
	const float most = std::clamp(2.15f - .12f * noise, 1.3f, 1.9f); t.gain = std::clamp(std::min(wanted(at(.96), .86f), wanted(static_cast<float>(mean), .52f)), 1.0f, most); return t;
}

bool MotionFinder::find(const uint8_t *image, int stride, Motion &motion)
{
	now_.resize(kLevels); double mean = 0, meanBefore = 0;
	for (int l = 0; l < kLevels; l++) {
		Level &o = now_[l]; o.w = kWidth >> l; o.h = kHeight >> l; o.v.resize(static_cast<size_t>(o.w) * o.h);
		if (!l) { for (int y = 0; y < o.h; y++) { const uint8_t *s = image + static_cast<size_t>(y) * stride; float *d = &o.v[static_cast<size_t>(y) * o.w]; for (int x = 0; x < o.w; x++) d[x] = s[x]; } continue; }
		const Level &i = now_[l - 1]; for (int y = 0; y < o.h; y++) { const float *a = &i.v[static_cast<size_t>(y) * 2 * i.w], *b = a + i.w; float *d = &o.v[static_cast<size_t>(y) * o.w]; for (int x = 0; x < o.w; x++) d[x] = (a[2 * x] + a[2 * x + 1] + b[2 * x] + b[2 * x + 1]) * .25f; }
	}
	bool ok = false; motion = {}; gain_ = 1;
	if (have_) {
		for (float v : now_[3].v) mean += v;
		for (float v : before_[3].v) meanBefore += v;
		const float gain = std::clamp(static_cast<float>((mean + 100) / (meanBefore + 100)), .5f, 2.0f); gain_ = gain;
		/* Look everywhere in the small image. What doesn't fit counts only up to a limit, it may be something else that moves */
		const Level &c = now_[3], &p = before_[3]; constexpr int kRange = 8, kSide = 2 * kRange + 1; float costs[kSide][kSide];
		for (int sy = -kRange; sy <= kRange; sy++) for (int sx = -kRange; sx <= kRange; sx++) {
			float sum = 0; int n = 0; for (int y = std::max(0, -sy); y < std::min(c.h, c.h - sy); y++) { const float *a = &c.v[static_cast<size_t>(y) * c.w], *b = &p.v[static_cast<size_t>(y + sy) * c.w + sx]; for (int x = std::max(0, -sx); x < std::min(c.w, c.w - sx); x++, n++) sum += std::min(std::abs(b[x] * gain - a[x]), 14.0f); }
			costs[sy + kRange][sx + kRange] = sum / n * (1 + .004f * (std::abs(sx) + std::abs(sy))) + .02f;
		}
		/* The best two places and the motion before (a hand moves on), whichever fits best with twice the size; then finer and finer */
		Motion tries[3]; for (int k = 0; k < 2; k++) {
			int bx = 0, by = 0; float least = 1e30f; for (int y = 0; y < kSide; y++) for (int x = 0; x < kSide; x++) if (costs[y][x] < least) { least = costs[y][x]; bx = x; by = y; }
			tries[k].x = bx - kRange; tries[k].y = by - kRange; tries[k].turn = last_.turn; for (int y = std::max(by - 1, 0); y <= std::min(by + 1, kSide - 1); y++) for (int x = std::max(bx - 1, 0); x <= std::min(bx + 1, kSide - 1); x++) costs[y][x] = 1e30f;
		}
		tries[2] = last_; tries[2].x /= 8; tries[2].y /= 8;
		Motion m; float spread = 0, part = 0, left = 0, least = 1e30f;
		for (Motion t : tries) {
			float sp = 8, pa = 0, le = 0, cost = 0; if (!refine(now_[3], before_[3], gain, 1, 4, t, sp, pa, le, cost)) continue;
			t.x *= 2; t.y *= 2; sp = std::max(sp * 1.6f, 1.5f); if (refine(now_[2], before_[2], gain, 2, 4, t, sp, pa, le, cost) && cost < least) { least = cost; m = t; spread = sp; }
		}
		ok = least < 1e29f; const int steps[] = { 3, 2 }, rounds[] = { 6, 4 };
		for (int l = 1; l >= 0 && ok; l--) { float cost; m.x *= 2; m.y *= 2; spread = std::max(spread * 1.6f, 1.5f); ok = refine(now_[l], before_[l], gain, steps[l], rounds[l], m, spread, part, left, cost); }
		noise_ = left * .7071f; fitting_ = part; ok = ok && part > .35f; if (ok) motion = m;
	}
	last_ = ok ? motion : Motion{}; have_ = true; std::swap(now_, before_); return ok;
}

Stabiliser::Room Stabiliser::roomFor(float width, float height, float partX, float partY)
{
	Room r; r.w = width * partX; r.h = height * partY; r.x = std::max((width - r.w) / 2 - 1, 0.0f); r.y = std::max((height - r.h) / 2 - 1, 0.0f); r.turn = std::min(.05f, .5f * std::min(r.x * 2 / r.h, r.y * 2 / r.w)); return r;
}

namespace {
/* The calmest path s[0..n): as little acceleration as possible, a weak pull to the middle p, never further away than most. s1 and s2 are the places before it.
 * Where the limit is reached it's an equation instead of the pull; which ones that are shows itself after a few rounds. */
void calmPath(const std::vector<double> &p, const std::vector<double> &most, double s1, double s2, bool begin, std::vector<double> &s)
{
	const int n = p.size(); constexpr double kPull = 1.3e-5, kLimit = 3; std::vector<int> side(n, 0);
	for (int round = 0; round < 12; round++) {
		std::vector<double> d(n), e(n), f(n), b(n);	/* a matrix with five diagonals: d, e (one off), f (two off) */
		for (int i = 0; i < n; i++) { const double w = side[i] ? kLimit : kPull; d[i] = w; b[i] = w * (p[i] + side[i] * most[i]); }
		/* (s[i] - 2 s[i-1] + s[i-2])^2 */
		for (int i = begin ? 2 : 0; i < n; i++) {
			d[i] += 1; double k = 0; if (i >= 1) { d[i - 1] += 4; e[i - 1] += -2; } else k += -2 * s1;
			if (i >= 2) { d[i - 2] += 1; f[i - 2] += 1; e[i - 2] += -2; } else k += i == 1 ? s1 : s2;
			b[i] -= k; if (i >= 1) b[i - 1] += 2 * k;
		}
		/* Cholesky without roots, then forwards and backwards */
		std::vector<double> l1(n), l2(n); for (int i = 0; i < n; i++) { if (i >= 1) d[i] -= l1[i - 1] * l1[i - 1] * d[i - 1]; if (i >= 2) d[i] -= l2[i - 2] * l2[i - 2] * d[i - 2]; if (i + 1 < n) l1[i] = (e[i] - (i >= 1 ? l1[i - 1] * l2[i - 1] * d[i - 1] : 0)) / d[i]; if (i + 2 < n) l2[i] = f[i] / d[i]; }
		s = b; for (int i = 0; i < n; i++) { if (i >= 1) s[i] -= l1[i - 1] * s[i - 1]; if (i >= 2) s[i] -= l2[i - 2] * s[i - 2]; }
		for (int i = 0; i < n; i++) s[i] /= d[i];
		for (int i = n - 1; i >= 0; i--) { if (i + 1 < n) s[i] -= l1[i] * s[i + 1]; if (i + 2 < n) s[i] -= l2[i] * s[i + 2]; }
		bool same = true; for (int i = 0; i < n; i++) {
			const double off = s[i] - p[i]; int now = side[i]; if (!side[i]) { if (std::abs(off) > most[i]) now = off > 0 ? 1 : -1; } else if ((off - side[i] * most[i]) * side[i] < 0) now = 0; /* it stays inside by itself */
			same = same && now == side[i]; side[i] = now;
		}
		if (same) break;
	}
}
}

Motion Stabiliser::take()
{
	/* Everything seen from the image whose place is wanted: where are the images after it, and where the pictures of the two before it? */
	const int n = std::min<int>(waiting_.size(), ahead_ + 1); std::vector<double> x(n), y(n), a(n), mx(n), my(n), ma(n), s; double X = 0, Y = 0, A = 0;
	for (int i = 0; i < n; i++) {
		if (i) { const Motion &m = waiting_[i].motion; X += std::cos(A) * m.x - std::sin(A) * m.y; Y += std::sin(A) * m.x + std::cos(A) * m.y; A += m.turn; }
		const Room &r = waiting_[i].room; x[i] = X; y[i] = Y; a[i] = A; ma[i] = r.turn;
	}
	Motion old[2]; { /* image 0 -> -1 -> -2, backwards */
		const Motion &m = waiting_[0].motion; double c = std::cos(-m.turn), k = std::sin(-m.turn); const double bx = -(c * m.x - k * m.y), by = -(k * m.x + c * m.y), ba = -m.turn;
		old[0] = { static_cast<float>(bx + c * shift_[0].x - k * shift_[0].y), static_cast<float>(by + k * shift_[0].x + c * shift_[0].y), static_cast<float>(ba + shift_[0].turn), 0 };
		const Motion &l = lastMotion_; const double a2 = ba - l.turn, c2 = std::cos(a2), k2 = std::sin(a2), dx = bx - (c2 * l.x - k2 * l.y), dy = by - (k2 * l.x + c2 * l.y);
		old[1] = { static_cast<float>(dx + c2 * shift_[1].x - k2 * shift_[1].y), static_cast<float>(dy + k2 * shift_[1].x + c2 * shift_[1].y), static_cast<float>(a2 + shift_[1].turn), 0 };
	}
	const bool begin = done_ < 2; Motion place;
	if (ma[0] > 0) { calmPath(a, ma, old[0].turn, old[1].turn, begin, s); } else s.assign(n, 0);
	/* A turned picture has less room */
	for (int i = 0; i < n; i++) { const Room &r = waiting_[i].room; const double t = std::abs(std::clamp(s[i] - a[i], -ma[i], ma[i])) + (i ? .1 * ma[i] : 0); mx[i] = std::max(r.x - t * r.h / 2, 0.0); my[i] = std::max(r.y - t * r.w / 2, 0.0); }
	place.turn = std::clamp(s[0], -ma[0], ma[0]);
	if (waiting_[0].room.x > 0) { calmPath(x, mx, old[0].x, old[1].x, begin, s); place.x = std::clamp(s[0], -mx[0], mx[0]); }
	if (waiting_[0].room.y > 0) { calmPath(y, my, old[0].y, old[1].y, begin, s); place.y = std::clamp(s[0], -my[0], my[0]); }
	lastMotion_ = waiting_[0].motion; waiting_.erase(waiting_.begin()); shift_[1] = shift_[0]; shift_[0] = place; done_++; return place;
}
