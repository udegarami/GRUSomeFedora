// QR codes and barcodes in the preview picture. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "cam.h"

class CodeReader
{
public:
	/* found is called in the main loop with what a code says */
	explicit CodeReader(std::function<void(const std::string &)> found); ~CodeReader();
	/* Main thread, with a preview picture that is still held: now and then one is copied (small, grey) and read on another thread. Returns at once. */
	void look(const Preview &p);
	/* What a picture given as grey values says ("" for nothing): for tests */
	static std::string read(const uint8_t *grey, int width, int height);
private:
	void work();
	std::function<void(const std::string &)> found_; std::thread thread_; std::mutex lock_; std::condition_variable ready_;
	std::vector<uint8_t> next_, grey_; int width_ = 0, height_ = 0; bool have_ = false, quit_ = false, busy_ = false; long long last_ = 0;
};
