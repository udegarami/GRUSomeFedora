/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The microphone gives speech at a distance far below full scale, so that nothing distorts next to loud music. For a video the sound is brought to
   a normal loudness: a gain that follows the speech slowly, stays where it is in pauses, and a limiter that looks ahead, so that nothing clips */
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

class Loudness
{
public:
	explicit Loudness(int rate = 48000, int channels = 2);
	/* In place, interleaved samples. The sound comes out 10 ms later */
	void run(int16_t *samples, size_t frames);
	float gain() const { return gain_; }	/* dB */ float speech() const { return speech_; } float noise() const { return noise_; }	/* dB below full scale */

private:
	static constexpr float kTarget = -20, kMost = 26, kStart = 14, kNoiseLimit = -38, kCeiling = 0.89f;
	void block(); void follow(float level);
	int channels_; size_t size_; float low_, last_ = 1, gain_ = kStart, applied_ = kStart, speech_ = kTarget - kStart, noise_ = -60, release_, seconds_; bool first_ = true;
	std::vector<float> in_, now_, state_; std::vector<int16_t> out_; size_t read_ = 0; float need_ = 1;
};
