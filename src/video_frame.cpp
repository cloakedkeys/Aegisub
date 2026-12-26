// Copyright (c) 2013, Thomas Goyne <plorkyeran@aegisub.org>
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
//
// Aegisub Project http://www.aegisub.org/

#include "video_frame.h"

#include <boost/gil.hpp>
#include <memory>
#include <mutex>
#include <wx/image.h>

namespace {
	// We actually have bgr_, not bgra, so we need a custom converter which ignores the alpha channel
	struct color_converter {
		template <typename P1, typename P2>
		void operator()(P1 const& src, P2& dst) const {
			using namespace boost::gil;
			dst = rgb8_pixel_t(
				get_color(src, red_t()),
				get_color(src, green_t()),
				get_color(src, blue_t()));
		}
	};
}

void ToneMap(VideoFrame &frame) {
	if (frame.hdr.empty()) return;

	// The tables only change with the video
	static std::mutex mutex;
	static std::shared_ptr<const agi::hdr::ToneMapper> cached;
	std::shared_ptr<const agi::hdr::ToneMapper> mapper;
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (!cached || cached->GetColorInfo() != frame.hdr_color)
			cached = std::make_shared<agi::hdr::ToneMapper>(frame.hdr_color);
		mapper = cached;
	}

	frame.pitch = frame.width * 4;
	frame.flipped = false;
	frame.data.resize(size_t(frame.pitch) * frame.height);
	agi::hdr::ParallelFor(frame.height, [&](int start, int end) {
		mapper->Convert(&frame.hdr[size_t(start) * frame.width * 3], &frame.data[size_t(start) * frame.pitch], size_t(end - start) * frame.width);
	});
	frame.hdr.clear();
}

wxImage GetImage(VideoFrame const& frame) {
	using namespace boost::gil;

	wxImage img(frame.width, frame.height);
	auto src = interleaved_view(frame.width, frame.height, (bgra8_pixel_t*)frame.data.data(), frame.pitch);
	auto dst = interleaved_view(frame.width, frame.height, (rgb8_pixel_t*)img.GetData(), 3 * frame.width);
	if (frame.flipped)
		src = flipped_up_down_view(src);
	copy_and_convert_pixels(src, dst, color_converter());
	return img;
}

wxImage GetImageWithAlpha(VideoFrame const &frame) {
	wxImage img = GetImage(frame);
	img.InitAlpha();
	uint8_t *dst = img.GetAlpha();
	for (int y = 0; y < frame.height; y++) {
		int src_y = frame.flipped ? (frame.height - 1 - y) : y;
		const uint8_t *src = frame.data.data() + src_y * frame.pitch + 3;
		for (int x = 0; x < frame.width; x++) {
			*(dst++) = *src;
			src += 4;
		}
	}
	return img;
}
