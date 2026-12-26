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
#include <memory>
#include <random>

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

TEST(lagi_hdr, parallel_for) {
	for (int count : {0, 1, 15, 16, 1000, 2161}) {
		std::vector<std::atomic<int>> calls(count);
		ParallelFor(count, [&](int start, int end) {
			for (int i = start; i < end; ++i) ++calls[i];
		});
		for (auto const& n : calls) ASSERT_EQ(1, n);
	}
}
