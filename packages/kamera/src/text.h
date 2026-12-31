// Text in the preview picture, read when asked for. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "cam.h"

class TextReader
{
public:
	/* done is called in the main loop with the text of the picture, "" if there is none */
	explicit TextReader(std::function<void(const std::string &)> done); ~TextReader();
	/* Main thread: read the next preview picture */
	void ask() { wanted_ = true; }
	bool wanted() const { return wanted_; }
	/* Main thread, with a preview picture that is still held: if asked, the part that is shown (crop: the zoom, 1 for all of it) is copied
	   upright (rotation: how far the picture is turned clockwise for showing it) and read on another thread. Returns at once. */
	void look(const Preview &p, int rotation, double crop);
	/* The text of an upright picture given as grey values: for tests */
	static std::string read(const uint8_t *grey, int width, int height);
	/* The same picture turned and cut as look() does it: for tests */
	static void upright(const uint8_t *pixels, int stride, int step, int width, int height, int rotation, double crop, std::vector<uint8_t> &out, int &outWidth, int &outHeight);
private:
	void work();
	std::function<void(const std::string &)> done_; std::thread thread_; std::mutex lock_; std::condition_variable ready_;
	std::vector<uint8_t> grey_; int width_ = 0, height_ = 0; bool have_ = false, quit_ = false; std::atomic<bool> wanted_{ false };
};
