/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Speech-like sound at several levels: how loud does it come out, does anything clip, how does it start */
#include "loud.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
static double dB(double v) { return 20 * std::log10(v + 1e-9); }
int main()
{
	int bad = 0; struct Case { const char *name; double speech, noise; bool bang; double low, high; } cases[] = {
		{ "speech far away", -46, -68, false, -24, -17 }, { "speech", -36, -62, false, -23, -17 }, { "speech in a loud room", -36, -50, false, -26, -17 },
		{ "speech close", -22, -60, false, -23, -16 }, { "already loud", -14, -50, false, -18, -11 }, { "with bangs", -36, -62, true, -26, -12 }, { "nobody speaks", -200, -60, false, -50, -34 } };
	for (const auto &c : cases) for (int piece : { 480, 441, 1024 }) {
		Loudness l; std::mt19937 r(1); std::normal_distribution<double> g; double hum = 0, sum = 0, early = 0; long n = 0, ne = 0; int top = 0, clipped = 0; std::vector<int16_t> b; double least = 99, most = -99;
		for (long t = 0; t < 48000 * 12;) {
			b.assign(piece * 2, 0);
			for (int i = 0; i < piece; i++, t++) {
				const double s = t / 48000.; hum = .9 * hum + .1 * g(r); const bool word = std::fmod(s, 3) < 2.2 && std::fmod(s, .28) < .2;	/* syllables, sentences with pauses */
				double v = std::pow(10, c.noise / 20) * g(r) + (word ? std::pow(10, c.speech / 20) * hum * 4.36 * std::sin(M_PI * std::fmod(s, .28) / .2) * 1.41 : 0);
				if (c.bang && t % 96000 < 300) v += .7 * std::sin(t * .3);
				b[i * 2] = b[i * 2 + 1] = std::lrint(std::max(-1., std::min(1., v)) * 32767);
			}
			l.run(b.data(), piece);
			for (int i = 0; i < piece; i++) { const long p = t - piece + i; const double s = (p - 480) / 48000.; const int v = b[i * 2]; top = std::max(top, std::abs(v)); clipped += std::abs(v) >= 32760; const bool word = c.speech < -100 || (s > 0 && std::fmod(s, 3) < 2.2 && std::fmod(s, .28) < .2);
				if (word && s > 6) { sum += double(v) * v; n++; } if (word && s > .3 && s < 2) { early += double(v) * v; ne++; } }
			if (t > 48000 * 6) { least = std::min<double>(least, l.gain()); most = std::max<double>(most, l.gain()); }
		}
		const double out = dB(std::sqrt(sum / n) / 32768), start = dB(std::sqrt(early / ne) / 32768); const bool ok = out > c.low && out < c.high && !clipped && (c.bang || most - least < 4); bad += !ok;
		if (piece == 480 || !ok) printf("%-22s in %6.0f  out %6.1f  first seconds %6.1f  gain %4.1f..%4.1f  peak %5.1f dB  %s\n", c.name, c.speech, out, start, least, most, dB(top / 32768.), ok ? "ok" : "BAD");
	}
	printf("%d bad\n", bad); return bad != 0;
}
