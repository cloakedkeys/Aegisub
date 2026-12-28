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

#include <main.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>

using namespace agi::hdr;
using agi::Color16;

namespace {
const int PQ = TRANSFER_PQ;
const int HLG = TRANSFER_HLG;
const int SRGB = TRANSFER_SRGB;

double pq(double value) {
	double const x = std::pow(value, 32 / 2523.);
	return 10000 * std::pow(std::max(x - 3424 / 4096., 0.) / (2413 / 128. - 2392 / 128. * x), 16384 / 2610.);
}

int difference(Color16 a, Color16 b) {
	return std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)});
}

Color16 from_float(float r, float g, float b) {
	return {uint16_t(std::lround(r * 65535)), uint16_t(std::lround(g * 65535)), uint16_t(std::lround(b * 65535))};
}

std::string to_string(Color16 color) { return color.GetAssFormatted(); }
}

TEST(lagi_hdr_picker, known_colors) {
	PickerModel const model(9, PQ);
	EXPECT_EQ(10000, model.GetMaxBrightness());
	EXPECT_EQ(1000, PickerModel(9, HLG).GetMaxBrightness());

	auto color = model.Get({0x9000, 0x2000, 0x2000});
	EXPECT_NEAR(pq(0x9000 / 65535.), color.brightness, 0.05);
	EXPECT_NEAR(0, color.hue, 1e-6);
	EXPECT_GT(color.saturation, 0.5);

	// Pure colors, from red to magenta
	const Color16 pure[] = {{0x8000, 0, 0}, {0x8000, 0x8000, 0}, {0, 0x8000, 0}, {0, 0x8000, 0x8000}, {0, 0, 0x8000}, {0x8000, 0, 0x8000}};
	for (int i = 0; i < 6; ++i) {
		color = model.Get(pure[i]);
		EXPECT_NEAR(i / 6., color.hue, 1e-6) << i;
		EXPECT_NEAR(1, color.saturation, 1e-6) << i;
		EXPECT_EQ(to_string(pure[i]), to_string(model.GetColor(color))) << i;
	}

	EXPECT_EQ(to_string({65535, 65535, 65535}), to_string(model.GetColor({0.3, 0, 10000})));
	EXPECT_EQ(to_string({0, 0, 0}), to_string(model.GetColor({0.3, 1, 0})));
	// 203 cd/m^2 are 58 % in PQ and 75 % in HLG
	EXPECT_NEAR(0.58069 * 65535, model.GetColor({0, 0, 203}).g, 3);
	EXPECT_NEAR(0.75 * 65535, PickerModel(9, HLG).GetColor({0, 0, 203}).g, 40);
	// Anything outside of the range is limited
	EXPECT_EQ(to_string({65535, 65535, 65535}), to_string(model.GetColor({7.3, -1, 99999})));
}

TEST(lagi_hdr_picker, there_and_back) {
	std::mt19937 rng(1);
	for (auto [primaries, transfer] : {std::pair(9, PQ), {9, HLG}, {12, PQ}, {1, PQ}}) {
		PickerModel const model(primaries, transfer);
		for (int i = 0; i < 5000; ++i) {
			Color16 const color(rng() % 65536, rng() % 65536, rng() % 65536);
			auto const picked = model.Get(color);
			ASSERT_GE(picked.hue, 0);
			ASSERT_LT(picked.hue, 1);
			ASSERT_GE(picked.saturation, 0);
			ASSERT_LE(picked.saturation, 1);
			ASSERT_LE(difference(color, model.GetColor(picked)), 4) << to_string(color) << " " << to_string(model.GetColor(picked));
		}
	}
}

TEST(lagi_hdr_picker, keeps_hue_and_saturation) {
	PickerModel const model(9, PQ);
	PickerColor const previous{0.4, 0.7, 500};
	auto black = model.Get({0, 0, 0}, previous);
	EXPECT_EQ(0.4, black.hue);
	EXPECT_EQ(0.7, black.saturation);
	EXPECT_EQ(0, black.brightness);
	auto gray = model.Get({0x8000, 0x8000, 0x8000}, previous);
	EXPECT_EQ(0.4, gray.hue);
	EXPECT_EQ(0, gray.saturation);
	EXPECT_NEAR(pq(0x8000 / 65535.), gray.brightness, 0.02);
}

TEST(lagi_hdr_picker, almost_gray) {
	for (int transfer : {PQ, HLG}) {
		PickerModel const model(9, transfer);
		for (int i = 0; i < 65535; ++i) {
			for (auto color : {Color16(i, i, i + 1), Color16(i, i + 1, i), Color16(i + 1, i, i), Color16(i, i + 1, i + 1)}) {
				auto const picked = model.Get(color);
				ASSERT_TRUE(picked.hue >= 0 && picked.hue < 1) << to_string(color) << " " << picked.hue;
				ASSERT_TRUE(picked.saturation >= 0 && picked.saturation <= 1) << to_string(color) << " " << picked.saturation;
			}
		}
	}
}

TEST(lagi_hdr_picker, slider) {
	for (int transfer : {PQ, HLG}) {
		PickerModel const model(9, transfer);
		double const max = model.GetMaxBrightness();
		EXPECT_EQ(0, model.GetBrightness(0));
		EXPECT_EQ(max, model.GetBrightness(1));
		EXPECT_EQ(max, model.GetBrightness(2));
		EXPECT_NEAR(0, model.GetPosition(0), 1e-6);
		EXPECT_NEAR(1, model.GetPosition(max), 1e-6);
		EXPECT_EQ(1, model.GetPosition(20000));
		double last = -1;
		for (int i = 0; i <= 255; ++i) {
			double const brightness = model.GetBrightness(i / 255.);
			EXPECT_GT(brightness, last);
			EXPECT_NEAR(i / 255., model.GetPosition(brightness), 1e-5);
			last = brightness;
		}
	}
	EXPECT_NEAR(0.58069, PickerModel(9, PQ).GetPosition(203), 1e-4);
}

TEST(lagi_hdr_picker, range) {
	PickerModel const model(9, PQ);
	auto get = [&](int primaries, Color16 color, int transfer = SRGB) {
		return model.GetRange(ConvertColor({primaries, transfer, 9, PQ}, color));
	};
	const Color16 pure[] = {{65535, 0, 0}, {0, 65535, 0}, {0, 0, 65535}, {65535, 65535, 0}, {0, 65535, 65535}};
	for (auto color : pure) {
		EXPECT_EQ(1, get(1, color)) << to_string(color);
		// Both have the same blue
		EXPECT_EQ(color == Color16(0, 0, 65535) ? 1 : 12, get(12, color)) << to_string(color);
		EXPECT_EQ(9, get(9, color)) << to_string(color);
	}
	EXPECT_EQ(1, model.GetRange({0, 0, 0}));
	EXPECT_EQ(1, model.GetRange({0x8000, 0x8000, 0x8000}));
	// Rounded to 10 bits
	EXPECT_EQ(1, model.GetRange({0x8000, 0x8040, 0x7FC0}));
	EXPECT_EQ(1, PickerModel(1, PQ).GetRange({0x8000, 0, 0}));
	EXPECT_EQ(12, PickerModel(12, PQ).GetRange({0x8000, 0, 0}));
	// BT.601-625 green is outside BT.709 and must report BT.601-625, not Display P3
	EXPECT_EQ(PRIMARIES_BT601_625, PickerModel(PRIMARIES_BT601_625, PQ).GetRange({0, 0x8000, 0}));

	double const nan = std::numeric_limits<double>::quiet_NaN();
	EXPECT_EQ(to_string({0, 0, 0}), to_string(model.GetColor({nan, nan, nan})));
	EXPECT_EQ(0, model.GetBrightness(nan));
	EXPECT_NEAR(0, model.GetPosition(nan), 1e-6);
}

TEST(lagi_hdr_picker, convert) {
	bool fits = false;
	// Exactly the same if both color spaces are the same
	for (int i = 0; i < 65536; ++i) {
		Color16 const color(i, 65535 - i, i ^ 0x5555);
		ASSERT_EQ(to_string(color), to_string(ConvertColor({9, PQ, 9, PQ}, color, &fits)));
		ASSERT_TRUE(fits);
	}

	// White of SDR
	EXPECT_LE(difference(from_float(0.58069f, 0.58069f, 0.58069f), ConvertColor({1, SRGB, 9, PQ}, {65535, 65535, 65535}, &fits)), 2);
	EXPECT_TRUE(fits);
	EXPECT_EQ(agi::Color(255, 255, 255), ConvertColor({9, PQ, 1, SRGB}, ConvertColor({1, SRGB, 9, PQ}, {65535, 65535, 65535}), &fits).ToColor());
	EXPECT_TRUE(fits);

	// These don't exist in the target
	for (auto [converter, color] : std::initializer_list<std::pair<ColorConverter, Color16>>{
		{{9, PQ, 1, PQ}, {0x8000, 0, 0}},        // too saturated
		{{9, PQ, 12, PQ}, {0, 0x8000, 0}},
		{{9, PQ, 9, HLG}, {0xD000, 0xD000, 0xD000}}, // brighter than 1000 cd/m^2
		{{9, PQ, 9, HLG}, {0xC000, 0, 0}},       // too bright for pure red
		{{9, PQ, 1, SRGB}, {0x9800, 0x9800, 0x9800}}, // brighter than white
	}) {
		ConvertColor(converter, color, &fits);
		EXPECT_FALSE(fits) << to_string(color);
	}
	for (auto [converter, color] : std::initializer_list<std::pair<ColorConverter, Color16>>{
		{{9, PQ, 1, PQ}, {0x8000, 0x8000, 0x8000}},
		{{1, PQ, 9, PQ}, {0x8000, 0, 0}},
		{{12, PQ, 9, PQ}, {0, 0xFFFF, 0}},
		{{9, PQ, 9, HLG}, {0xC000, 0xC000, 0xC000}},
		{{9, HLG, 9, PQ}, {0xFFFF, 0, 0}},
		{{9, PQ, 1, SRGB}, {0x9400, 0x9400, 0x9400}},
	}) {
		ConvertColor(converter, color, &fits);
		EXPECT_TRUE(fits) << to_string(color);
	}
}

TEST(lagi_hdr_picker, frame_color) {
	std::vector<uint16_t> frame;
	for (int y = 0; y < 4; ++y)
		for (int x = 0; x < 6; ++x)
			for (int i = 0; i < 3; ++i) frame.push_back(uint16_t(y * 1000 + x * 100 + i));
	auto get = [&](int x, int y, int radius = 0) { return to_string(GetFrameColor(frame.data(), 6, 4, x, y, radius)); };
	EXPECT_EQ(to_string({0, 1, 2}), get(0, 0));
	EXPECT_EQ(to_string({3500, 3501, 3502}), get(5, 3));
	EXPECT_EQ(to_string({1200, 1201, 1202}), get(2, 1, 1));
	// Only what is inside of the frame
	EXPECT_EQ(to_string({550, 551, 552}), get(0, 0, 1));
	EXPECT_EQ(to_string({1100, 1101, 1102}), get(0, 0, 2));
	EXPECT_EQ(to_string({1750, 1751, 1752}), get(3, 2, 99));
	EXPECT_EQ(to_string({0, 0, 0}), get(50, 50, 2));

	std::vector<uint16_t> const bright(5 * 5 * 3, 65535);
	EXPECT_EQ(to_string({65535, 65535, 65535}), to_string(GetFrameColor(bright.data(), 5, 5, 2, 2, 2)));
}
