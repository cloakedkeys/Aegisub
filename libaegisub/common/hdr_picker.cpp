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

#include "libaegisub/hdr_picker.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr double PEAK = 10000;
/// Makes steps of the saturation look similar, like in a picker for SDR
constexpr double GAMMA = 2.2;

double convert_gray(agi::hdr::ColorConverter const& converter, double value) {
	float rgb[] = {float(value), float(value), float(value)};
	converter.Convert(rgb);
	return rgb[0];
}

/// PQ is made for equal steps, so it's used for the slider with any transfer function
double to_pq(double brightness) {
	static const agi::hdr::ColorConverter converter(9, agi::hdr::TRANSFER_LINEAR, 9, agi::hdr::TRANSFER_PQ, PEAK);
	return convert_gray(converter, brightness / PEAK);
}

double from_pq(double value) {
	static const agi::hdr::ColorConverter converter(9, agi::hdr::TRANSFER_PQ, 9, agi::hdr::TRANSFER_LINEAR, PEAK);
	return convert_gray(converter, value) * PEAK;
}

uint16_t to_16bit(double value) {
	return static_cast<uint16_t>(std::lround(std::clamp(value, 0., 1.) * 65535));
}
}

namespace agi::hdr {
PickerModel::PickerModel(int primaries, int transfer)
: primaries(primaries)
, max_brightness(transfer == TRANSFER_HLG ? 1000 : PEAK)
, max_position(to_pq(max_brightness))
, to_linear(primaries, transfer, primaries, TRANSFER_LINEAR, PEAK)
, from_linear(primaries, TRANSFER_LINEAR, primaries, transfer, PEAK)
{
	GetPrimariesMatrix(primaries, 1, to_bt709);
	GetPrimariesMatrix(primaries, 12, to_p3);
}

std::array<double, 3> PickerModel::GetLinear(Color16 color) const {
	float rgb[] = {color.r / 65535.f, color.g / 65535.f, color.b / 65535.f};
	to_linear.Convert(rgb);
	return {rgb[0] * PEAK, rgb[1] * PEAK, rgb[2] * PEAK};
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
	double const saturation = std::clamp(color.saturation, 0., 1.);
	double const brightness = std::clamp(color.brightness, 0., max_brightness);

	auto get_component = [&](double offset) {
		// Distance to the next pure color with this component
		double const distance = std::abs(std::fmod(hue - offset + 9, 6) - 3);
		double const value = 1 - saturation * std::clamp(distance - 1, 0., 1.);
		return static_cast<float>(std::pow(value, GAMMA) * brightness / PEAK);
	};
	float rgb[] = {get_component(0), get_component(2), get_component(4)};
	from_linear.Convert(rgb);
	return {to_16bit(rgb[0]), to_16bit(rgb[1]), to_16bit(rgb[2])};
}

double PickerModel::GetPosition(double brightness) const {
	return std::clamp(to_pq(std::max(brightness, 0.)) / max_position, 0., 1.);
}

double PickerModel::GetBrightness(double position) const {
	if (position >= 1) return max_brightness;
	return position > 0 ? from_pq(position * max_position) : 0;
}

int PickerModel::GetRange(Color16 color) const {
	auto const rgb = GetLinear(color);
	// Colors with 10 bits are never exact
	double const tolerance = 0.002 * std::max({rgb[0], rgb[1], rgb[2]});
	auto fits = [&](Matrix const& matrix) {
		return std::all_of(matrix.begin(), matrix.end(), [&](std::array<double, 3> const& row) {
			return row[0] * rgb[0] + row[1] * rgb[1] + row[2] * rgb[2] >= -tolerance;
		});
	};
	return fits(to_bt709) ? 1 : fits(to_p3) ? 12 : primaries;
}

Color16 ConvertColor(ColorConverter const& converter, Color16 color, bool *fits) {
	// This is exact if nothing has to be converted
	float rgb[] = {color.r / 65535.f, color.g / 65535.f, color.b / 65535.f};
	bool const result = converter.Convert(rgb);
	if (fits) *fits = result;
	return {to_16bit(rgb[0]), to_16bit(rgb[1]), to_16bit(rgb[2])};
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
