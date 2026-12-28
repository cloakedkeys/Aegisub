// Copyright (c) 2010, Amar Takhar <verm@aegisub.org>
//
// Permission to use, copy, modify, and distribute this software for any
// purpose with or without fee is hereby granted, provided that the above
// copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
// WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
// ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
// WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
// ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
// OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

#include <gtest/gtest.h>

#include <libaegisub/dispatch.h>
#include <libaegisub/fs.h>
#include <libaegisub/log.h>
#include <libaegisub/util.h>

#include <condition_variable>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <queue>
#include <thread>

namespace {
class TestMainLoop {
	std::mutex mutex;
	std::condition_variable cv;
	std::queue<agi::dispatch::Thunk> queue;
	bool stop = false;
	std::thread worker;

public:
	TestMainLoop() : worker([this] {
		while (true) {
			agi::dispatch::Thunk thunk;
			{
				std::unique_lock lock(mutex);
				cv.wait(lock, [this] { return stop || !queue.empty(); });
				if (stop && queue.empty())
					return;
				thunk = std::move(queue.front());
				queue.pop();
			}
			thunk();
		}
	}) { }

	~TestMainLoop() { Stop(); }

	void Post(agi::dispatch::Thunk thunk) {
		{
			std::lock_guard lock(mutex);
			if (stop) return;
			queue.push(std::move(thunk));
		}
		cv.notify_one();
	}

	void Stop() {
		{
			std::lock_guard lock(mutex);
			if (stop) return;
			stop = true;
		}
		cv.notify_one();
		if (worker.joinable())
			worker.join();
	}
};
}

int main(int argc, char **argv) {
	// There is no UI event loop, so run main-thread callbacks on a dedicated
	// serial worker thread and drain/join it before tearing down logging.
	TestMainLoop main_loop;
	agi::dispatch::Init([&main_loop](agi::dispatch::Thunk thunk) {
		main_loop.Post(std::move(thunk));
	});
	agi::util::InitLocale();

	agi::log::log = new agi::log::LogSink;
	agi::log::log->Subscribe(std::make_unique<agi::log::JsonEmitter>("./"));
	::testing::InitGoogleTest(&argc, argv);

	srand(time(nullptr));

	int retval = RUN_ALL_TESTS();

	main_loop.Stop();
	delete agi::log::log;

	return retval;
}

