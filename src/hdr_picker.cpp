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

#include "hdr_picker.h"

#include <algorithm>
#include <cmath>

namespace {
/// Makes steps of the saturation look similar, like in a picker for SDR
constexpr double GAMMA = 2.2;

inline double clamp_safe(double value, double lo, double hi) {
	return value > lo ? (value < hi ? value : hi) : lo;
}

uint16_t to_16bit(double value) {
	return static_cast<uint16_t>(std::lround(clamp_safe(value, 0., 1.) * 65535));
}
}

namespace agi::hdr {
PickerModel::PickerModel(int primaries, int transfer)
: primaries(primaries)
, max_brightness(transfer == TRANSFER_HLG ? HLG_PEAK : PQ_PEAK)
, max_position(LinearToPQ(max_brightness))
, to_linear(primaries, transfer, primaries, TRANSFER_LINEAR, PQ_PEAK)
, from_linear(primaries, TRANSFER_LINEAR, primaries, transfer, PQ_PEAK)
{
	GetPrimariesMatrix(primaries, PRIMARIES_BT709, to_bt709);
	GetPrimariesMatrix(primaries, PRIMARIES_DISPLAY_P3, to_p3);
}

std::array<double, 3> PickerModel::GetLinear(Color16 color) const {
	float rgb[] = {color.r / 65535.f, color.g / 65535.f, color.b / 65535.f};
	to_linear.Convert(rgb);
	return {rgb[0] * PQ_PEAK, rgb[1] * PQ_PEAK, rgb[2] * PQ_PEAK};
}

PickerColor PickerModel::Get(Color16 color, PickerColor const& previous) const {
	auto rgb = GetLinear(color);
	double const max = std::max({rgb[0], rgb[1], rgb[2]});
	PickerColor result = previous;
	result.brightness = max;
	if (!(max > 0)) return result;

	for (auto& value : rgb) value = std::pow(value / max, 1 / GAMMA);
	result.saturation = 1 - std::min({rgb[0], rgb[1], rgb[2]});
	// Shades of gray don't have a hue. Others can be so close to them that nothing is left after rounding.
	if ((color.r == color.g && color.g == color.b) || !(result.saturation > 0)) {
		result.saturation = 0;
		return result;
	}

	// The same as for HSV
	double hue;
	if (rgb[0] >= 1)
		hue = (rgb[1] - rgb[2]) / result.saturation;
	else if (rgb[1] >= 1)
		hue = 2 + (rgb[2] - rgb[0]) / result.saturation;
	else
		hue = 4 + (rgb[0] - rgb[1]) / result.saturation;
	result.hue = hue < 0 ? hue / 6 + 1 : hue / 6;
	return result;
}

Color16 PickerModel::GetColor(PickerColor const& color) const {
	double const hue = (color.hue - std::floor(color.hue)) * 6;
	double const saturation = clamp_safe(color.saturation, 0., 1.);
	double const brightness = clamp_safe(color.brightness, 0., max_brightness);

	auto get_component = [&](double offset) {
		// Distance to the next pure color with this component
		double const distance = std::abs(std::fmod(hue - offset + 9, 6) - 3);
		double const value = 1 - saturation * std::clamp(distance - 1, 0., 1.);
		return static_cast<float>(std::pow(value, GAMMA) * brightness / PQ_PEAK);
	};
	float rgb[] = {get_component(0), get_component(2), get_component(4)};
	from_linear.Convert(rgb);
	return {to_16bit(rgb[0]), to_16bit(rgb[1]), to_16bit(rgb[2])};
}

double PickerModel::GetPosition(double brightness) const {
	return clamp_safe(LinearToPQ(std::max(brightness, 0.)) / max_position, 0., 1.);
}

double PickerModel::GetBrightness(double position) const {
	if (position >= 1) return max_brightness;
	return position > 0 ? PQToLinear(position * max_position) : 0;
}

int PickerModel::GetRange(Color16 color) const {
	auto const rgb = GetLinear(color);
	// Colors with 10 bits are never exact
	double const tolerance = 0.002 * std::max({rgb[0], rgb[1], rgb[2]});
	auto fits = [&](Matrix const& matrix) {
		return std::ranges::all_of(matrix, [&](std::array<double, 3> const& row) {
			return row[0] * rgb[0] + row[1] * rgb[1] + row[2] * rgb[2] >= -tolerance;
		});
	};
	if (primaries == PRIMARIES_BT709 || fits(to_bt709))
		return PRIMARIES_BT709;
	// Only report Display P3 when the script's primaries are at least as wide as P3
	bool const wider_than_p3 = primaries == PRIMARIES_BT2020 || primaries == PRIMARIES_XYZ
		|| primaries == PRIMARIES_DCI_P3 || primaries == PRIMARIES_DISPLAY_P3;
	if (wider_than_p3 && fits(to_p3))
		return PRIMARIES_DISPLAY_P3;
	return primaries;
}

Color16 GetFrameColor(const uint16_t *rgb, int width, int height, int x, int y, int radius) {
	std::array<double, 3> sum{};
	int count = 0;
	for (int row = std::max(y - radius, 0); row <= std::min(y + radius, height - 1); ++row) {
		for (int col = std::max(x - radius, 0); col <= std::min(x + radius, width - 1); ++col) {
			for (int i = 0; i < 3; ++i) sum[i] += rgb[(size_t(row) * width + col) * 3 + i];
			++count;
		}
	}
	if (!count) return {};
	auto get = [&](int i) { return static_cast<uint16_t>(std::lround(sum[i] / count)); };
	return {get(0), get(1), get(2)};
}
}
