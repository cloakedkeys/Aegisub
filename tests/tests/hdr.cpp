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

#include <libaegisub/hdr.h>

#include <main.h>

#include <ass/ass.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <random>
#include <stdexcept>

using namespace agi::hdr;

namespace {
struct Range {
	double luma_offset, luma, chroma_offset, chroma;
};

/// Quantization as in ITU-T H.273
Range get_range(int depth, bool full_range) {
	double const scale = 1 << (depth - 8), max = (1 << depth) - 1;
	if (full_range) return {0, max, double(1 << (depth - 1)), max};
	return {16 * scale, 219 * scale, 128 * scale, 224 * scale};
}

struct Coefficients {
	int matrix;
	double kr, kb;
};
const Coefficients coefficients[] = {{9, 0.2627, 0.0593}, {1, 0.2126, 0.0722}, {6, 0.299, 0.114}, {2, 0.2627, 0.0593}};

/// A frame made of planes with a function for each sample
class Frame {
	std::vector<uint16_t> data[3];

public:
	Planes planes;

	template<typename Func>
	Frame(int width, int height, int depth, bool half_width, bool half_height, int location, Func&& func) {
		planes = {{}, {}, width, height, depth, half_width, half_height, location};
		for (int i = 0; i < 3; ++i) {
			int const w = i && half_width ? (width + 1) / 2 : width, h = i && half_height ? (height + 1) / 2 : height;
			// With padding
			data[i].resize((w + 5) * h, 0xFFFF);
			for (int y = 0; y < h; ++y)
				for (int x = 0; x < w; ++x) data[i][y * (w + 5) + x] = func(i, x, y);
			planes.data[i] = reinterpret_cast<const uint8_t *>(data[i].data());
			planes.stride[i] = (w + 5) * 2;
		}
	}
};

class ReferenceTrack {
	std::unique_ptr<ASS_Library, decltype(&ass_library_done)> library{ass_library_init(), ass_library_done};
	std::unique_ptr<ASS_Track, decltype(&ass_free_track)> track{nullptr, ass_free_track};

public:
	ReferenceTrack(ColorInfo const& color) {
		ass_set_message_cb(library.get(), [](int, const char *, va_list, void *) { }, nullptr);
		track.reset(ass_new_track(library.get()));
		track->TransferFunction = color.transfer == TRANSFER_PQ ? ASS_TRANSFER_PQ : ASS_TRANSFER_HLG;
		track->ColorPrimaries = color.primaries == 12 ? ASS_PRIMARIES_DISPLAY_P3 : color.primaries == 1 ? ASS_PRIMARIES_BT709 : ASS_PRIMARIES_BT2020;
		track->PeakLuminance = color.peak;
	}

	std::array<int, 3> Convert(const uint16_t *rgb) {
		float color[] = {rgb[0] / 65535.f, rgb[1] / 65535.f, rgb[2] / 65535.f};
		ass_track_color_to_sdr(track.get(), color);
		return {int(std::lround(color[0] * 255)), int(std::lround(color[1] * 255)), int(std::lround(color[2] * 255))};
	}
};
}

TEST(lagi_hdr, supported) {
	EXPECT_TRUE((ColorInfo{9, 16, 9}).IsSupported());
	EXPECT_TRUE((ColorInfo{9, 18, 9}).IsSupported());
	EXPECT_TRUE((ColorInfo{9, 16, 0}).IsSupported());
	EXPECT_TRUE((ColorInfo{9, 16, 2}).IsSupported());
	// SDR
	EXPECT_FALSE((ColorInfo{9, 14, 9}).IsSupported());
	EXPECT_FALSE((ColorInfo{}).IsSupported());
	// Constant luminance and ICtCp need more than a matrix
	EXPECT_FALSE((ColorInfo{9, 16, 10}).IsSupported());
	EXPECT_FALSE((ColorInfo{9, 16, 14}).IsSupported());
}

TEST(lagi_hdr, primaries) {
	const int known[] = {1, 4, 5, 6, 7, 8, 9, 10, 11, 12, 22};
	Matrix m;
	for (int from : known) {
		for (int to : known) {
			ASSERT_TRUE(GetPrimariesMatrix(from, to, m));
			for (int i = 0; i < 3; ++i) {
				// White stays white, even with a different white point
				EXPECT_NEAR(1, m[i][0] + m[i][1] + m[i][2], 1e-9) << from << " " << to;
				for (int j = 0; from == to && j < 3; ++j)
					EXPECT_NEAR(i == j, m[i][j], 1e-9);
			}
		}
	}

	// ITU-R BT.2087, the other way around in BT.2407
	ASSERT_TRUE(GetPrimariesMatrix(1, 9, m));
	const double bt709_to_bt2020[3][3] = {{0.6274, 0.3293, 0.0433}, {0.0691, 0.9195, 0.0114}, {0.0164, 0.0880, 0.8956}};
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j) EXPECT_NEAR(bt709_to_bt2020[i][j], m[i][j], 0.00005);
	ASSERT_TRUE(GetPrimariesMatrix(9, 1, m));
	const double bt2020_to_bt709[3][3] = {{1.6605, -0.5876, -0.0728}, {-0.1246, 1.1329, -0.0083}, {-0.0182, -0.1006, 1.1187}};
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j) EXPECT_NEAR(bt2020_to_bt709[i][j], m[i][j], 0.0001);

	EXPECT_FALSE(GetPrimariesMatrix(2, 1, m));
	EXPECT_NEAR(1, m[0][0], 1e-9);
}

/// Colors have to be exact enough to get the same YCbCr again
TEST(lagi_hdr, ycbcr_is_exact) {
	std::mt19937 random(1);
	for (int depth : {10, 12})
	for (bool full_range : {false, true})
	for (auto const& c : coefficients)
	for (int format = 0; format < 3; ++format) {
		const auto range = get_range(depth, full_range);
		const double kg = 1 - c.kr - c.kb;
		const int max = (1 << depth) - 1;

		// Areas of 4x4 pixels with one color
		constexpr int areas = 24;
		std::vector<std::array<int, 3>> colors;
		std::vector<std::array<double, 3>> expected;
		while (colors.size() < areas * areas) {
			std::array<int, 3> color;
			for (auto& value : color) value = random() % (max + 1);
			const double y = (color[0] - range.luma_offset) / range.luma;
			const double u = (color[1] - range.chroma_offset) / range.chroma, v = (color[2] - range.chroma_offset) / range.chroma;
			const double r = y + 2 * (1 - c.kr) * v, b = y + 2 * (1 - c.kb) * u;
			const double g = (y - c.kr * r - c.kb * b) / kg;
			// Others would be clipped
			if (std::min({r, g, b}) < 0 || std::max({r, g, b}) > 1) continue;
			colors.push_back(color);
			expected.push_back({r, g, b});
		}
		const bool half_width = format > 0, half_height = format > 1;
		Frame frame(areas * 4, areas * 4, depth, half_width, half_height, 0, [&](int plane, int x, int y) {
			const int w = plane && half_width ? 2 : 4, h = plane && half_height ? 2 : 4;
			return colors[y / h * areas + x / w][plane];
		});

		std::vector<uint16_t> rgb;
		ToRGB(frame.planes, {9, 16, c.matrix, full_range}, rgb);
		ASSERT_EQ(size_t(areas * 4 * areas * 4 * 3), rgb.size());
		for (int i = 0; i < areas * areas; ++i) {
			// Next to an edge, chroma is a mix
			const auto pixel = &rgb[((i / areas * 4 + 1) * areas * 4 + i % areas * 4 + 1) * 3];
			double p[3];
			for (int j = 0; j < 3; ++j) {
				ASSERT_NEAR(expected[i][j] * 65535, pixel[j], 0.52);
				p[j] = pixel[j] / 65535.;
			}
			const double y = c.kr * p[0] + kg * p[1] + c.kb * p[2];
			ASSERT_EQ(colors[i][0], std::lround(y * range.luma + range.luma_offset));
			ASSERT_EQ(colors[i][1], std::lround((p[2] - y) / 2 / (1 - c.kb) * range.chroma + range.chroma_offset));
			ASSERT_EQ(colors[i][2], std::lround((p[0] - y) / 2 / (1 - c.kr) * range.chroma + range.chroma_offset));
		}
	}
}

TEST(lagi_hdr, rgb_is_exact) {
	for (int depth : {10, 12}) {
		for (bool full_range : {false, true}) {
			const auto range = get_range(depth, full_range);
			const int width = 1 << depth;
			Frame frame(width, 2, depth, false, false, 0, [&](int plane, int x, int y) { return (x + plane * 7 + y) % width; });
			std::vector<uint16_t> rgb;
			ToRGB(frame.planes, {9, 16, 0, full_range}, rgb);
			for (int y = 0; y < 2; ++y) {
				for (int x = 0; x < width; ++x) {
					for (int i = 0; i < 3; ++i) {
						// Planes are G, B and R
						const int plane = (i + 2) % 3;
						const double value = ((x + plane * 7 + y) % width - range.luma_offset) / range.luma;
						ASSERT_NEAR(std::clamp(value, 0., 1.) * 65535, rgb[(y * width + x) * 3 + i], 0.52);
					}
				}
			}
		}
	}
}

/// A linear gradient of chroma has to stay linear for all positions of samples
TEST(lagi_hdr, chroma_location) {
	const int size = 32;
	const auto range = get_range(12, false);
	// Horizontal and vertical position of the first sample, in pixels
	const std::pair<int, std::pair<double, double>> locations[] = {
		{0, {0, 0.5}}, {1, {0, 0.5}}, {2, {0.5, 0.5}}, {3, {0, 0}}, {4, {0.5, 0}}, {5, {0, 1}}, {6, {0.5, 1}}};
	for (auto const& [location, pos] : locations) {
		for (bool half_height : {false, true}) {
			auto chroma = [](double x, double y) { return 2000 + 8 * x - 12 * y; };
			Frame frame(size, size, 12, true, half_height, location, [&](int plane, int x, int y) {
				return plane != 2 ? 2048 : std::lround(chroma(x * 2 + pos.first, half_height ? y * 2 + pos.second : y));
			});
			std::vector<uint16_t> rgb;
			ToRGB(frame.planes, {9, 16, 9}, rgb);
			// There are no more samples at the edges
			for (int y = 2; y < size - 2; ++y) {
				for (int x = 2; x < size - 2; ++x) {
					const double v = (chroma(x, y) - range.chroma_offset) / range.chroma;
					const double r = (2048 - range.luma_offset) / range.luma + 2 * (1 - 0.2627) * v;
					ASSERT_NEAR(r * 65535, rgb[(y * size + x) * 3], 0.6) << location << " " << x << " " << y;
				}
			}
		}
	}
}

TEST(lagi_hdr, odd_size) {
	for (int size : {1, 3, 5}) {
		Frame frame(size, size, 10, true, true, 0, [](int plane, int, int) { return plane ? 512 : 940; });
		std::vector<uint16_t> rgb;
		ToRGB(frame.planes, {9, 16, 9}, rgb);
		EXPECT_EQ(std::vector<uint16_t>(size * size * 3, 65535), rgb);
	}
}

TEST(lagi_hdr, tone_mapping_as_in_libass) {
	const ColorInfo infos[] = {
		{9, 16, 9, false, 0}, {9, 16, 9, false, 203}, {9, 16, 9, false, 400}, {9, 16, 9, false, 1000}, {9, 16, 9, false, 4000},
		{9, 16, 9, false, 10000}, {12, 16, 9, false, 1000}, {1, 16, 1, false, 1000}, {9, 18, 9}, {12, 18, 9}};
	std::mt19937 random(1);
	for (auto const& info : infos) {
		ToneMapper mapper(info);
		ReferenceTrack reference(info);

		std::vector<uint16_t> rgb;
		// All saturated colors and combinations of them with different brightness
		for (int value : {1, 1000, 8000, 16384, 30000, 38000, 40000, 49151, 60000, 65535})
			for (int bits = 1; bits < 8; ++bits)
				for (int i = 0; i < 3; ++i) rgb.push_back(bits >> i & 1 ? value : 0);
		for (int i = 0; i < 65536; i += 7) rgb.insert(rgb.end(), 3, i);
		for (int i = 0; i < 100000; ++i) {
			const int brightness = random() % 65536, spread = random() % 20000 + 1;
			for (int j = 0; j < 3; ++j)
				rgb.push_back(std::clamp<int>(brightness + int(random() % spread) - spread / 2, 0, 65535));
		}
		const size_t pixels = rgb.size() / 3;
		std::vector<uint8_t> result(pixels * 4, 1);
		mapper.Convert(rgb.data(), result.data(), pixels);
		for (size_t i = 0; i < pixels; ++i) {
			const auto expected = reference.Convert(&rgb[i * 3]);
			for (int j = 0; j < 3; ++j)
				ASSERT_NEAR(expected[j], result[i * 4 + 2 - j], 1) << info.transfer << " " << info.peak << ": " << rgb[i * 3] << " " << rgb[i * 3 + 1] << " " << rgb[i * 3 + 2];
			ASSERT_EQ(0, result[i * 4 + 3]);
		}
	}
}

TEST(lagi_hdr, tone_mapping) {
	// 203 cd/m^2 without a brighter peak, or the peak, is white
	for (auto [peak, value] : {std::pair{203., 0.58069}, {1000., 0.75183}, {4000., 0.90257}, {10000., 1.}}) {
		ToneMapper mapper({9, 16, 9, false, peak});
		const auto v = uint16_t(std::lround(value * 65535));
		const uint16_t rgb[] = {v, v, v, 0, 0, 0};
		uint8_t result[8];
		mapper.Convert(rgb, result, 2);
		for (int i = 0; i < 3; ++i) {
			EXPECT_NEAR(255, result[i], 1) << peak;
			EXPECT_EQ(0, result[i + 4]);
		}
	}

	// Gray stays gray, also with the white point of DCI-P3
	for (int primaries : {2, 9, 11, 12}) {
		ToneMapper mapper({primaries, 16, 9});
		for (int i = 0; i < 65536; i += 111) {
			const uint16_t gray[] = {uint16_t(i), uint16_t(i), uint16_t(i)};
			uint8_t result[4];
			mapper.Convert(gray, result, 1);
			ASSERT_EQ(result[0], result[1]) << primaries << " " << i;
			ASSERT_EQ(result[1], result[2]) << primaries << " " << i;
		}
	}
}

namespace {
const int PQ = TRANSFER_PQ, HLG = TRANSFER_HLG, SRGB = TRANSFER_SRGB, LINEAR = TRANSFER_LINEAR;

std::array<double, 3> convert(ColorConverter const& converter, std::array<double, 3> const& color) {
	float rgb[] = {float(color[0]), float(color[1]), float(color[2])};
	converter.Convert(rgb);
	return {rgb[0], rgb[1], rgb[2]};
}

double pq(double luminance) {
	const double x = std::pow(luminance / 10000, 0.1593017578125);
	return std::pow((0.8359375 + 18.8515625 * x) / (1 + 18.6875 * x), 78.84375);
}

void expect_near(std::array<double, 3> const& expected, std::array<double, 3> const& color, double tolerance = 0.00002) {
	for (int i = 0; i < 3; ++i) EXPECT_NEAR(expected[i], color[i], tolerance) << i << ": " << color[0] << " " << color[1] << " " << color[2];
}
}

TEST(lagi_hdr, convert_color) {
	// Exactly the same if nothing has to be converted
	EXPECT_FALSE(ColorConverter());
	EXPECT_FALSE(ColorConverter(9, PQ, 9, PQ));
	for (float value : {0.f, 0.123456f, 0.75f, 1.f}) {
		float rgb[] = {value, value / 2, 0};
		ColorConverter(9, PQ, 9, PQ).Convert(rgb);
		EXPECT_EQ(value, rgb[0]);
		EXPECT_EQ(value / 2, rgb[1]);
	}

	// ITU-R BT.2408: white of SDR has 203 cd/m^2, which are 58 % in PQ and 75 % in HLG
	EXPECT_TRUE(ColorConverter(1, SRGB, 9, PQ));
	expect_near({0.58069, 0.58069, 0.58069}, convert({1, SRGB, 9, PQ}, {1, 1, 1}));
	expect_near({0.75, 0.75, 0.75}, convert({1, SRGB, 9, HLG}, {1, 1, 1}), 0.0005);
	expect_near({pq(100), pq(100), pq(100)}, convert({1, SRGB, 9, PQ, 100}, {1, 1, 1}));
	expect_near({0, 0, 0}, convert({1, SRGB, 9, PQ}, {0, 0, 0}));
	expect_near({pq(203 * 0.5), pq(203 * 0.5), pq(203 * 0.5)}, convert({1, LINEAR, 9, PQ}, {0.5, 0.5, 0.5}));

	// Pure red of BT.709 in BT.2020, see ITU-R BT.2087
	expect_near({pq(203 * 0.6274), pq(203 * 0.0691), pq(203 * 0.0164)}, convert({1, SRGB, 9, PQ}, {1, 0, 0}), 0.0002);
	// Pure colors of BT.2020 are outside of BT.709
	expect_near({1, 0, 0}, convert({9, SRGB, 1, SRGB}, {1, 0, 0}));
	expect_near({1, 0, 0}, convert({12, SRGB, 1, SRGB}, {1, 0, 0}));

	// The brightness of HLG depends on the luminance, which is 0.2627 for pure red
	expect_near({pq(1000 * std::pow(0.2627, 0.2)), 0, 0}, convert({9, HLG, 9, PQ}, {1, 0, 0}), 0.0001);
	expect_near({pq(1000 * std::pow(0.6780, 0.2)), 0, 0}, {convert({9, HLG, 9, PQ}, {0, 1, 0})[1], 0, 0}, 0.0001);
	expect_near({pq(1000), pq(1000), pq(1000)}, convert({9, HLG, 9, PQ}, {1, 1, 1}));
	// HLG can't be brighter
	expect_near({1, 1, 1}, convert({9, PQ, 9, HLG}, {0.9, 0.9, 0.9}));
}

TEST(lagi_hdr, convert_color_back) {
	const std::pair<int, int> spaces[] = {{9, PQ}, {9, HLG}, {12, PQ}, {12, HLG}, {11, PQ}, {9, SRGB}, {9, LINEAR}};
	std::mt19937 random(3);
	for (auto const& a : spaces) {
		for (auto const& b : spaces) {
			const ColorConverter there(a.first, a.second, b.first, b.second), back(b.first, b.second, a.first, a.second);
			for (int i = 0; i < 200; ++i) {
				// Not too bright and not too saturated, so that nothing is clipped. SDR ends at 203 cd/m^2.
				const double max = a.second == PQ ? 0.55 : a.second == HLG ? 0.7 : a.second == LINEAR ? 0.8 : 0.9;
				std::array<double, 3> color;
				const double base = max * (random() % 1000 / 1000. * 0.7 + 0.2);
				for (auto& value : color) value = base * (1 + random() % 100 / 1000.);
				expect_near(color, convert(back, convert(there, color)), 0.0002);
			}
		}
	}
}

namespace {
/// An area of one color, given without premultiplication
struct Area {
	bool is_dialogue;
	int x, y, width, height;
	std::array<double, 3> color;
	double alpha;
};

std::vector<uint8_t> draw(std::vector<Area> const& areas, std::vector<uint16_t> video, int width, int height, ToneMapper const& mapper) {
	std::vector<std::vector<uint16_t>> pixels;
	std::vector<Region> regions;
	for (auto const& area : areas) {
		// With padding
		pixels.emplace_back((area.width + 3) * area.height * 4, 0xABCD);
		for (int y = 0; y < area.height; ++y) {
			for (int x = 0; x < area.width; ++x) {
				auto pixel = &pixels.back()[(y * (area.width + 3) + x) * 4];
				for (int i = 0; i < 3; ++i) pixel[i] = std::lround(area.color[i] * area.alpha * 65535);
				pixel[3] = std::lround(area.alpha * 65535);
			}
		}
	}
	for (size_t i = 0; i < areas.size(); ++i)
		regions.push_back({pixels[i].data(), (areas[i].width + 3) * 8, areas[i].x, areas[i].y, areas[i].width, areas[i].height, areas[i].is_dialogue});

	DialogueLayer layer;
	layer.DrawSigns(regions, video.data(), width, height, mapper);
	const int stride = width * 4 + 12;
	std::vector<uint8_t> result(stride * height, 77);
	for (int y = 0; y < height; ++y) mapper.Convert(&video[y * width * 3], &result[y * stride], width);
	layer.Draw(result.data(), stride);
	for (int y = 0; y < height; ++y)
		for (int x = width * 4; x < stride; ++x) EXPECT_EQ(77, result[y * stride + x]);
	return result;
}

/// Tone mapping of a color from 0 to 1, also with a result from 0 to 1
std::array<double, 3> tone_map(ToneMapper const& mapper, std::array<double, 3> const& color) {
	const uint16_t rgb[] = {uint16_t(std::lround(color[0] * 65535)), uint16_t(std::lround(color[1] * 65535)), uint16_t(std::lround(color[2] * 65535))};
	uint8_t bgr[4];
	mapper.Convert(rgb, bgr, 1);
	return {bgr[2] / 255., bgr[1] / 255., bgr[0] / 255.};
}
}

TEST(lagi_hdr, signs_and_dialogue) {
	const ToneMapper mapper({9, 16, 9, false, 1000});
	const std::array<double, 3> video{0.4, 0.5, 0.3}, sign{0.6, 0.45, 0.2}, dialogue{1, 0.8, 0.1};
	std::vector<uint16_t> frame(8 * 8 * 3);
	for (size_t i = 0; i < frame.size(); ++i) frame[i] = std::lround(video[i % 3] * 65535);

	auto check = [&](std::vector<Area> const& areas, std::array<double, 3> const& expected) {
		const auto result = draw(areas, frame, 8, 8, mapper);
		const auto background = tone_map(mapper, video);
		for (int i = 0; i < 3; ++i) {
			EXPECT_NEAR(expected[i] * 255, result[(3 * 44 + 3 * 4) + 2 - i], 1) << i;
			EXPECT_NEAR(background[i] * 255, result[2 - i], 0.01) << i;
		}
	};
	auto mix = [](std::array<double, 3> const& a, std::array<double, 3> const& b, double alpha) {
		std::array<double, 3> result;
		for (int i = 0; i < 3; ++i) result[i] = a[i] * alpha + b[i] * (1 - alpha);
		return result;
	};
	const auto sdr_video = tone_map(mapper, video), sdr_sign = tone_map(mapper, sign);
	auto s = [&](double alpha) { return Area{false, 2, 2, 4, 4, sign, alpha}; };
	auto d = [&](double alpha) { return Area{true, 2, 2, 4, 4, dialogue, alpha}; };

	check({}, sdr_video);
	// Signs are blended before tone mapping, dialogue after it
	check({s(1)}, sdr_sign);
	check({s(0.5)}, tone_map(mapper, mix(sign, video, 0.5)));
	check({d(1)}, dialogue);
	check({d(0.5)}, mix(dialogue, sdr_video, 0.5));
	// Dialogue above a sign
	check({s(1), d(1)}, dialogue);
	check({s(1), d(0.25)}, mix(dialogue, sdr_sign, 0.25));
	check({s(0.5), d(0.25)}, mix(dialogue, tone_map(mapper, mix(sign, video, 0.5)), 0.25));
	// A sign above dialogue
	check({d(1), s(1)}, sdr_sign);
	check({d(1), s(0.5)}, mix(sdr_sign, dialogue, 0.5));
	// With both being transparent, it's the formula of section 6.3 of the specification
	for (double da : {0.2, 0.7}) {
		for (double sa : {0.3, 0.9}) {
			const auto below = tone_map(mapper, mix(sign, video, sa));
			std::array<double, 3> expected;
			for (int i = 0; i < 3; ++i)
				expected[i] = da * sa * sdr_sign[i] + (1 - sa) * da * dialogue[i] + (1 - da) * below[i];
			check({d(da), s(sa)}, expected);
		}
	}
	// More layers
	check({d(1), s(1), d(1)}, dialogue);
	check({s(1), d(1), s(0.5), d(0.5)}, mix(dialogue, mix(sdr_sign, dialogue, 0.5), 0.5));
}

TEST(lagi_hdr, clipped_regions) {
	const ToneMapper mapper({9, 16, 9});
	const int width = 40, height = 50;
	const std::vector<uint16_t> frame(width * height * 3, 0);
	std::mt19937 random(4);
	for (int i = 0; i < 200; ++i) {
		// Also partly or completely outside of the frame
		std::vector<Area> areas;
		std::vector<int> expected(width * height, 0);
		for (int j = random() % 4 + 1; j > 0; --j) {
			Area area{random() % 2 == 0, int(random() % 60) - 15, int(random() % 70) - 15, int(random() % 50) + 1, int(random() % 60) + 1, {}, 1};
			// Both are the same after tone mapping
			area.color.fill(area.is_dialogue ? 1 : 0.7519);
			areas.push_back(area);
			for (int y = std::max(area.y, 0); y < std::min(area.y + area.height, height); ++y)
				for (int x = std::max(area.x, 0); x < std::min(area.x + area.width, width); ++x) expected[y * width + x] = 255;
		}
		const auto result = draw(areas, frame, width, height, mapper);
		for (int y = 0; y < height; ++y)
			for (int x = 0; x < width; ++x)
				ASSERT_NEAR(expected[y * width + x], result[y * (width * 4 + 12) + x * 4 + 1], 1) << x << " " << y;
	}
}

TEST(lagi_hdr, parallel_for) {
	for (int count : {0, 1, 15, 16, 1000, 2161}) {
		std::vector<std::atomic<int>> calls(count);
		ParallelFor(count, [&](int start, int end) {
			for (int i = start; i < end; ++i) ++calls[i];
		});
		for (auto const& n : calls) ASSERT_EQ(1, n);
	}

	// Nested ParallelFor must not deadlock
	std::atomic<int> nested_total{0};
	ParallelFor(16, [&](int start, int end) {
		for (int i = start; i < end; ++i) {
			ParallelFor(8, [&](int s, int e) {
				nested_total += e - s;
			});
		}
	});
	EXPECT_EQ(128, nested_total);

	// Exceptions from workers must propagate cleanly
	EXPECT_THROW(ParallelFor(64, [](int start, int end) {
		if (start <= 10 && 10 < end)
			throw std::runtime_error("boom");
	}), std::runtime_error);
}

TEST(lagi_hdr, edge_cases) {
	// Empty dimensions must not crash or allocate
	std::vector<uint16_t> out;
	const Planes empty_planes{{nullptr, nullptr, nullptr}, {0, 0, 0}, 0, 0, 10, true, true, 0};
	ToRGB(empty_planes, {9, 16, 9}, out);
	EXPECT_TRUE(out.empty());

	// NaN peak in ToneMapper / GetToneMapper falls back cleanly to default peak
	const double nan = std::numeric_limits<double>::quiet_NaN();
	const auto default_mapper = GetToneMapper({9, 16, 9});
	const auto nan_mapper = GetToneMapper({9, 16, 9, false, nan});
	EXPECT_EQ(default_mapper, nan_mapper);
	const uint16_t white[3] = {65535, 65535, 65535};
	uint8_t bgr[4] = {};
	nan_mapper->Convert(white, bgr, 1);
	EXPECT_EQ(255, bgr[0]);
	EXPECT_EQ(255, bgr[1]);
	EXPECT_EQ(255, bgr[2]);

	// Non-positive or NaN white in ColorConverter falls back to default white
	const ColorConverter bad_white(1, SRGB, 9, PQ, 0);
	const ColorConverter nan_white(1, SRGB, 9, PQ, nan);
	const ColorConverter default_white(1, SRGB, 9, PQ, DEFAULT_REFERENCE_WHITE);
	expect_near(convert(default_white, {1, 1, 1}), convert(bad_white, {1, 1, 1}));
	expect_near(convert(default_white, {1, 1, 1}), convert(nan_white, {1, 1, 1}));

	// Premultiplied sign pixel with rgb > alpha must clamp instead of wrapping uint16_t
	const uint16_t sign_px[4] = {60000, 60000, 60000, 30000};
	std::vector<uint16_t> video = {50000, 50000, 50000};
	DialogueLayer layer;
	layer.DrawSigns({{sign_px, 8, 0, 0, 1, 1, false}}, video.data(), 1, 1, *default_mapper);
	EXPECT_EQ(65535, video[0]);
	EXPECT_EQ(65535, video[1]);
	EXPECT_EQ(65535, video[2]);
}
