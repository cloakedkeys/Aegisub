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

#pragma once

#include <libaegisub/hdr.h>

#include <stddef.h>
#include <vector>

class wxImage;

struct VideoFrame {
	std::vector<unsigned char> data;
	int width;
	int height;
	int pitch;
	bool flipped;

	/// HDR video before tone mapping: R, G and B with 16 bits for each pixel,
	/// without padding and never flipped. Empty for everything else. As long as
	/// it's used, data isn't valid.
	std::vector<uint16_t> hdr;

	/// Color space of the video, as far as it's known
	agi::hdr::ColorInfo color;
};

/// Convert HDR to SDR, so that data is valid. Does nothing for SDR.
void ToneMap(VideoFrame &frame);

wxImage GetImage(VideoFrame const& frame);
wxImage GetImageWithAlpha(VideoFrame const& frame);
