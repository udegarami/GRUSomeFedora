/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Video recording: the GPU makes a calm picture with little noise out of the camera's images, in the format and in the memory of the video chip.
 * 1. How did the camera move? (steady.h)  2. Every image is mixed with the ones before, moved accordingly.  3. A part of it becomes the picture.
 * Two threads share the work: while the processor looks for the motion of one image, the GPU works on the one before. */
#pragma once
#include "steady.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

typedef struct _GstBuffer GstBuffer;
struct Preview;

class Converter
{
public:
	~Converter();	/* drops what isn't finished yet */
	struct Options { bool calm = true, clean = true, tone = true; };
	struct Info { Motion motion, place; float noise = 0; Tone wanted, tone; };	/* how the camera moved, where the picture was taken from, what the brightness needs and got */
	/* Camera images of inWidth x inHeight, video of width x height. Finished NV12 images go to ready(), in another thread. nullptr if the GPU can't do it */
	static std::unique_ptr<Converter> create(int inWidth, int inHeight, int width, int height, Options options, std::function<void(GstBuffer *, int64_t time, const Info &)> ready);
	/* How much smaller the picture is than the camera's image, as space against the shaking */
	static constexpr float kReserve = 2240.0f / 1920;
	/* The next image of the camera, done() is called (in another thread) when it can be given back. false: too many are waiting, nothing happens. zoom: 1 or more */
	bool add(const Preview &image, int64_t time, float zoom, std::function<void()> done);
	/* No more images: finishes the ones which are still in here */
	void finish();

	struct Times { double small = 0, motion = 0, mixing = 0, picture = 0; int images = 0, noMemory = 0; bool simple = false; }; Times times() const; std::string state();	/* what's it doing? for tests */	/* ms per image; simple: without the mixing, because the GPU was too slow */
private:
	Converter() = default; struct State; std::shared_ptr<State> s_;
};
