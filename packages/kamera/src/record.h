/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Video recording: camera images -> video chip (H.264), microphone -> AAC, both into an MP4 file */
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

typedef struct _GstElement GstElement;
typedef struct _GstBuffer GstBuffer;
class Converter; class Loudness;
struct Preview;

class Recorder
{
public:
	Recorder(); ~Recorder();
	/* rotation: how far the picture has to be turned clockwise to be upright */
	bool start(const std::string &path, int inWidth, int inHeight, int rotation, bool sound, int bitrate = 20000000);
	/* Get the memory for the next video, or give it back */
	void prepare(int inWidth, int inHeight); void letGo();
	static constexpr int kWidth = 1920, kHeight = 1080;	/* of the video, the camera's images have to be a bit larger */
	void setZoom(float zoom) { zoom_ = zoom; }
	/* From the camera's thread: XRGB8888 image, the same in the memory of this program, and its time (CLOCK_MONOTONIC, ns). true: it's still needed until done() is called */
	bool push(const Preview &view, const uint8_t *image, int64_t time, std::function<void()> done);
	/* Finishes the file, then calls done(ok) in the main loop */
	void stop(std::function<void(bool)> done);
	/* Called in the main loop when a recording ends by itself: the chip refused, the storage is full. Nobody called stop() then */
	std::function<void(bool ok)> ended;
	bool running() const { return running_; }
	int64_t started() const { return first_; }	/* time of the first image, 0 before */
	int images() const { return images_; } int lost() const { return lost_; } int full() const { return full_; } int late() const { return late_; }	/* lost: missing in the video; full: because the video chip was too slow; late: never came from the camera */ const std::string &speed() const { return speed_; } std::string state();
	std::string error() const { return error_; }
	/* A small copy of the first image, RGB, not turned */
	std::vector<uint8_t> small; int smallWidth = 0, smallHeight = 0;

private:
	void finish(bool ok); void send(GstBuffer *b, int64_t time); std::unique_ptr<Converter> gpu_; std::unique_ptr<Loudness> loud_; int readyWidth_ = 0, readyHeight_ = 0; std::atomic<float> zoom_{ 1 };
	GstElement *pipeline_ = nullptr, *source_ = nullptr; int width_ = 0, height_ = 0; unsigned watch_ = 0, timer_ = 0; int64_t base_ = 0;
	std::atomic<bool> running_{ false }; std::atomic<int64_t> first_{ 0 }; std::atomic<int> images_{ 0 }, lost_{ 0 }, full_{ 0 }, late_{ 0 }; int64_t seen_ = 0; std::atomic<double> convert_{ 0 }; int64_t last_ = -1;
	std::function<void(bool)> done_; std::string error_, path_, speed_; std::mutex lock_;	/* push() against the end */
};

/* BGRX in memory -> NV12, BT.709, 16..235 */
void toNv12(const uint8_t *image, int stride, int width, int height, uint8_t *y, int yStride, uint8_t *uv, int uvStride);
