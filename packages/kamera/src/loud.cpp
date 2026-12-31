/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "loud.h"
#include <algorithm>
#include <cmath>

Loudness::Loudness(int rate, int channels) : channels_(channels), size_(rate / 200)
{
	seconds_ = static_cast<float>(size_) / rate; low_ = std::exp(-2 * static_cast<float>(M_PI) * 80 / rate); release_ = std::pow(10.f, 40 * seconds_ / 20);
	now_.assign(size_ * channels_, 0); state_.assign(channels_ * 4, 0); out_.assign(size_ * channels_, 0);	/* with the block that waits for the limiter: 10 ms */
}

/* level: of these 5 ms, in dB */
void Loudness::follow(float level)
{
	if (level < -85) return;	/* digital silence: the microphone isn't there yet */
	if (first_) { noise_ = std::min(level, -50.f); first_ = false; }
	noise_ = level < noise_ ? noise_ + (level - noise_) * .1f : std::min(noise_ + 1.5f * seconds_, -40.f);
	if (level > noise_ + 9 && level > speech_ - 14) speech_ += (level - speech_) * (level > speech_ ? .02f : .004f);	/* towards the loud parts of the words */
	else if (level > noise_ + 9) speech_ -= 3 * seconds_;	/* somebody speaks, but much softer than before */
	const float want = std::clamp(std::min(kTarget - speech_, std::max(kNoiseLimit - noise_, 10.f)), 0.f, kMost);
	gain_ += std::clamp(want - gain_, -20 * seconds_, 5 * seconds_);
}

void Loudness::block()
{
	/* rumble and wind below 80 Hz away, twice 6 dB per octave */
	double sum = 0; for (size_t i = 0; i < size_; i++) for (int c = 0; c < channels_; c++) {
		float *s = &state_[c * 4], &v = in_[i * channels_ + c]; const float a = low_ * (s[1] + v - s[0]); s[0] = v; s[1] = a; const float b = low_ * (s[3] + a - s[2]); s[2] = a; s[3] = b; v = b; sum += b * b;
	}
	follow(10 * std::log10(static_cast<float>(sum / (size_ * channels_)) + 1e-12f));
	/* the slow gain goes in a straight line through the block, then the limiter's value for it */
	const float from = std::pow(10.f, applied_ / 20), to = std::pow(10.f, gain_ / 20); applied_ = gain_; float peak = 0;
	for (size_t i = 0; i < size_; i++) for (int c = 0; c < channels_; c++) { float &v = in_[i * channels_ + c]; v *= from + (to - from) * (i + 1) / size_; peak = std::max(peak, std::abs(v)); }
	const float need = peak > kCeiling ? kCeiling / peak : 1;
	/* between two blocks the smaller of both values holds, so inside a block it's never more than that block can bear */
	const float next = std::min({ need_, need, last_ * release_ });
	for (size_t i = 0; i < size_; i++) for (int c = 0; c < channels_; c++) out_.push_back(static_cast<int16_t>(std::lrint(std::clamp(now_[i * channels_ + c] * (last_ + (next - last_) * (i + 1) / size_), -1.f, 1.f) * 32767)));
	last_ = next; need_ = need; now_.swap(in_); in_.clear();
}

void Loudness::run(int16_t *samples, size_t frames)
{
	const size_t n = frames * channels_, full = size_ * channels_;
	for (size_t i = 0; i < n; i++) { in_.push_back(samples[i] / 32768.f); if (in_.size() == full) block(); }
	for (size_t i = 0; i < n; i++) samples[i] = read_ < out_.size() ? out_[read_++] : 0;
	if (read_ > 48000) { out_.erase(out_.begin(), out_.begin() + read_); read_ = 0; }
}
