/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The cameras: live preview plus raw images for the pictures */
#pragma once
#include <atomic>
#include <chrono>
#include <functional>
#include <libcamera/libcamera.h>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct Lens {
	std::shared_ptr<libcamera::Camera> camera; std::string model, name; bool front = false; float zoom = 1; int rotation = 0; double fNumber = 0; int focal35 = 0; float black[4] = {};
	libcamera::Size active, rawSize;
};

/* One raw image, copied out of the camera's memory */
struct Shot { std::vector<uint8_t> data; int32_t exposure = 0; float gain = 1; };

struct Burst {
	std::vector<Shot> shots; int width = 0, height = 0, stride = 0, redX = 0, redY = 0; float wbR = 2, wbB = 2; float ccm[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	float shading[3][3] = {}; float corner[2] = { .8f, .6f }; float black[4] = {}; float meter[4] = {}, ev = 0; double exposureTime = 0, gain = 1; Lens lens;
};

struct Preview { int fd; unsigned offset, stride, width, height, fourcc; };

class Cam
{
public:
	Cam(); ~Cam();
	const std::vector<Lens> &lenses() const { return lenses_; }
	bool start(int index, bool video = false); void stop();	/* video: 16:9 images of 2240x1260, otherwise 1440x1080 */
	int current() const { return current_; }

	/* Called from the camera's thread: a preview image is ready, give it back with release(token) */
	std::function<void(const Preview &, uint64_t token)> onPreview;
	/* Called from the camera's thread while recording: XRGB8888 image, the same in the memory of this program, time in ns (CLOCK_MONOTONIC). To be given back with release(token) as well */
	std::function<void(const Preview &, const uint8_t *, int64_t, uint64_t token)> onImage; std::atomic<bool> recording{ false };
	int imageWidth() const { return config_ ? config_->at(0).size.width : 0; } int imageHeight() const { return config_ ? config_->at(0).size.height : 0; }
	/* Called from the camera's thread: all raw images of a picture are there */
	std::function<void(std::unique_ptr<Burst>)> onBurst;

	void release(uint64_t token);
	bool busy() { std::lock_guard<std::mutex> g(lock_); return burst_ != nullptr; }	/* raw images are being collected */
	bool shoot(int frames = 0, bool lit = false);	/* 0: depending on the light; lit: the flash LED was just switched on */
	bool canFocus() const; void focusAt(float x, float y);	/* focus and exposure for this spot, 0..1 in the sensor's image */
	void setBrightness(float ev);			/* in stops, until focusContinuous() */
	void focusContinuous();
	int focusState() const { return afState_; }
	/* How long ago the camera delivered something, in ms, 0 if it's off; and who has its images */
	int silence(); bool flowing(); std::string holders();
	double lightLevel() const { return light_; }	/* exposure time in ms times the gain */

private:
	bool has(const libcamera::ControlId *id) const; void completed(libcamera::Request *request); void queue(libcamera::Request *request);
	std::unique_ptr<libcamera::CameraManager> manager_; std::vector<Lens> lenses_; int current_ = -1;
	std::unique_ptr<libcamera::CameraConfiguration> config_; std::unique_ptr<libcamera::FrameBufferAllocator> allocator_; std::vector<std::unique_ptr<libcamera::Request>> requests_;
	int uses_[16] = {};	/* who has the image of this request: the preview, the recorder */ libcamera::Stream *view_ = nullptr, *raw_ = nullptr; std::map<const libcamera::FrameBuffer *, const uint8_t *> maps_; std::vector<std::pair<void *, size_t>> mapped_;
	std::mutex lock_; libcamera::ControlList pending_{ libcamera::controls::controls }; bool running_ = false; uint32_t session_ = 0; std::unique_ptr<Burst> burst_; int wanted_ = 0; std::chrono::steady_clock::time_point since_; float meter_[4] = {}, ev_ = 0;
	/* The colour of the light as the main camera saw it, for the others */
	int refCt_ = 0; double refLight_ = 0; std::chrono::steady_clock::time_point refTime_, started_; bool hinted_ = false;
	bool fixed_ = false;				/* the number of images was given */
	bool triggered_ = false, scanned_ = false;	/* shoot() has started the autofocus, and it's running */
	bool lit_ = false; int steady_ = 0; double lastLight_ = 0;	/* waiting for the exposure with the flash LED */
	std::chrono::steady_clock::time_point last_;
	std::atomic<int> afState_{ 0 }; std::atomic<double> light_{ 0 };
};
