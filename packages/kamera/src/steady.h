/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Video: how the camera moved between two images, and a calm path for the picture */
#pragma once
#include <cstdint>
#include <vector>

/* Position in one image -> position in the other: q = p + t + turn * (-y, x) + grow * (x, y), measured from the centre, in pixels of the image it was found in */
struct Motion { float x = 0, y = 0, turn = 0, grow = 0; };

class MotionFinder
{
public:
	static constexpr int kWidth = 480, kHeight = 270;
	/* 8 bit brightness image of kWidth x kHeight. Returns the motion from this image to the one before (in pixels of it); false for the first image or if nothing fits */
	bool find(const uint8_t *image, int stride, Motion &motion);
	void reset() { have_ = false; last_ = {}; }
	float gain() const { return gain_; }		/* brightness of this image compared to the one before */
	float noise() const { return noise_; }		/* what's left between two images, standard deviation of one of them, 0..255 */
	float fitting() const { return fitting_; }	/* part of the image which moves like the camera */

private:
	static constexpr int kLevels = 4;
	struct Level { int w = 0, h = 0; std::vector<float> v; }; std::vector<Level> now_, before_; bool have_ = false; Motion last_; float noise_ = 0, fitting_ = 0, gain_ = 1;
	bool refine(const Level &cur, const Level &prev, float gain, int step, int rounds, Motion &m, float &spread, float &part, float &left, float &cost) const;
};

/* White things should be white, and dark ones black: the camera alone gives a dull picture, to be safe with bright lamps.
 * y = gain * x / (1 + (gain - 1) * x * x) with x = (image - black) / (1 - black): what's white stays white, the rest gets brighter */
struct Tone {
	float black = 0, gain = 1;
	/* What fits this small brightness image. noise: standard deviation, 0..255 */
	static Tone of(const uint8_t *image, int stride, int width, int height, float noise);
};

/* The picture shows a part of the camera's image. This moves the part against the shaking, without ever leaving the image.
 * It runs behind the camera by some images: so it knows where the camera goes to, and doesn't have to jerk when the shaking gets stronger. */
class Stabiliser
{
public:
	explicit Stabiliser(int ahead = 12) : ahead_(ahead) {}
	/* The next image: how it moved (see above, in pixels of the camera's image), and how far the picture may go from the middle: to the sides, up and down, when it's not turned */
	struct Room { float x = 0, y = 0, turn = 0, w = 0, h = 0; };
	void add(const Motion &motion, const Room &room) { waiting_.push_back({ motion, room }); }
	static Room roomFor(float width, float height, float partX, float partY);
	/* Is there a place for the oldest image? At the end of the video also with less knowledge */
	bool ready(bool end) const { return waiting_.size() > (end ? 0 : static_cast<size_t>(ahead_)); }
	/* Its place: image = picture + shift */
	Motion take();
private:
	struct Image { Motion motion; Room room; }; int ahead_; std::vector<Image> waiting_; Motion shift_[2], lastMotion_; int done_ = 0;	/* the places of the last two images */
};
