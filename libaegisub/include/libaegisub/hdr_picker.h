// Copyright (c) 2026, cloakedkeys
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
// Aegisub Project https://aegisub.org/

#pragma once

#include <libaegisub/color.h>
#include <libaegisub/hdr.h>

/// Everything needed to choose HDR colors, apart from the window
namespace agi::hdr {
	/// A color as shown in the picker
	struct PickerColor {
		/// 0 to 1: red, yellow, green, cyan, blue, magenta and red again
		double hue = 0;
		/// 0 to 1
		double saturation = 0;
		/// Luminance of the brightest component in cd/m^2, as used for tone mapping
		/// and "Peak Luminance"
		double brightness = 0;
	};

	/// Converts colors of a script for HDR to those shown in the picker. Going there
	/// and back can change the last bits, so exact colors have to be kept.
	class PickerModel {
		int primaries;
		double max_brightness;
		double max_position;
		ColorConverter to_linear, from_linear;
		/// Matrices to BT.709 and P3
		Matrix to_bt709, to_p3;

		std::array<double, 3> GetLinear(Color16 color) const;

	public:
		/// @param primaries, transfer Numbers of ITU-T H.273
		PickerModel(int primaries, int transfer);

		/// Get the largest possible brightness. Saturated colors can't be that bright in HLG.
		double GetMaxBrightness() const { return max_brightness; }

		/// @param previous Hue and saturation for colors which don't have any
		PickerColor Get(Color16 color, PickerColor const& previous = {}) const;
		Color16 GetColor(PickerColor const& color) const;

		/// Position of a brightness on a slider from 0 to 1, where equal steps look equal
		double GetPosition(double brightness) const;
		double GetBrightness(double position) const;

		/// Get the smallest color space with this color: BT.709 (1), P3 (12), or the one
		/// of the script
		int GetRange(Color16 color) const;
	};

	/// Convert a color. It stays exactly the same if this isn't needed.
	/// @param[out] fits False if the color doesn't exist in the target, so that the result is another one
	Color16 ConvertColor(ColorConverter const& converter, Color16 color, bool *fits = nullptr);

	/// Get a color from a frame, or the average of a square around it
	/// @param rgb R, G and B for each pixel, without padding
	/// @param radius 0 for a single pixel, 2 for 5x5. Those outside of the frame are left out.
	Color16 GetFrameColor(const uint16_t *rgb, int width, int height, int x, int y, int radius = 0);
}
