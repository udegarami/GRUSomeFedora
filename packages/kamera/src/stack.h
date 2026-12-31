/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Merge a burst of raw images into one picture with less noise and more dynamic range. */
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

struct StackParams {
	int width = 0, height = 0, stride = 0;	/* 10 bit packed Bayer data (MIPI) */
	int redX = 0, redY = 0;			/* position of the red pixel in the 2x2 block */
	float black = 64;			/* of 1023 */
	float blackOffset[4] = {};		/* measured deviation at 16x gain: top left, top right, bottom left, bottom right pixel */
	float shading[3][3] = {};		/* r, g, b: factors of r2, r2^2, r2^3 */
	float corner[2] = { 0.8f, 0.6f };	/* position of the image corner, 1 = corner of the sensor */
	float wb[3] = { 2, 1, 2 };
	float ccm[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	float gain = 1;				/* total gain, for the strength of the noise reduction */
	float meter[4] = {};			/* x, y, width, height of the part which matters, 0..1; no width: the whole image */
	float ev = 0;				/* brighter or darker, in stops */
	std::vector<std::pair<uint8_t, uint8_t>> focusPixels;	/* x, y in each block of 64x64: pixels for focus detection, without their colour filter */
	int threads = 0;
};

struct StackInfo {
	int reference = 0;			/* frame used as reference */
	float used = 1;				/* average number of frames merged per pixel */
	float noise[2] = {};			/* variance = noise[0] * signal + noise[1] */
	float exposure = 1;			/* brightening applied to the picture */
	float haze = 0;				/* stray light taken away, relative to the median brightness */
	float white = 0, black = 0;		/* brightest and darkest areas after the tone mapping, 1 = white without the soft shoulder */
	int defects = 0;			/* defective pixels repaired */
	std::string times;
};

/* Returns width * height * 3 bytes sRGB */
std::vector<uint8_t> stackFrames(const std::vector<const uint8_t *> &frames, const StackParams &params, StackInfo *info = nullptr,
				 const std::function<void(float)> &progress = {});

/* rotation: 0, 90, 180, 270 degrees clockwise, stored in the EXIF data */
struct ExifInfo { int rotation = 0; bool mirror = false; double exposureTime = 0; double gain = 1; double fNumber = 0, focalLength = 0; int focalLength35 = 0; std::string lens, dateTime, offset, description; };
bool writeJpeg(const std::string &path, const std::vector<uint8_t> &rgb, int width, int height, int quality, const ExifInfo &exif);
