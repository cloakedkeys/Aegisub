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

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

/// Exact conversion of HDR video to RGB, and tone mapping for a preview in SDR.
///
/// Values for primaries, transfer functions and matrices are those of ITU-T
/// H.273, which are also used by FFmpeg.
namespace agi::hdr {
	enum {
		PRIMARIES_BT709 = 1,
		PRIMARIES_UNSPECIFIED = 2,
		PRIMARIES_BT470M = 4,
		PRIMARIES_BT601_625 = 5,
		PRIMARIES_BT601_525 = 6,
		PRIMARIES_SMPTE240M = 7,
		PRIMARIES_FILM = 8,
		PRIMARIES_BT2020 = 9,
		PRIMARIES_XYZ = 10,
		PRIMARIES_DCI_P3 = 11,
		PRIMARIES_DISPLAY_P3 = 12,
		PRIMARIES_EBU3213 = 22
	};

	enum {
		TRANSFER_LINEAR = 8,
		TRANSFER_SRGB = 13,
		TRANSFER_PQ = 16,
		TRANSFER_HLG = 18
	};

	inline constexpr double PQ_PEAK = 10000;
	inline constexpr double HLG_PEAK = 1000;
	inline constexpr double DEFAULT_REFERENCE_WHITE = 203;

	struct ColorInfo {
		int primaries = PRIMARIES_UNSPECIFIED;
		int transfer = 2;
		int matrix = 2;
		bool full_range = false;
		/// Brightest color of the mastering display in cd/m^2, or 0 if unknown
		double peak = 0;

		bool operator==(ColorInfo const&) const = default;

		/// Is it HDR, with a matrix which can be converted?
		bool IsSupported() const;
	};

	using Matrix = std::array<std::array<double, 3>, 3>;

	/// Get the matrix to convert linear RGB between primaries. White stays white,
	/// so colors are adapted (Bradford) if the white points are different.
	/// @return False if the primaries aren't known. BT.709 is used instead then.
	bool GetPrimariesMatrix(int from, int to, Matrix &result);

	bool IsKnownPrimaries(int primaries);

	/// Resolve unspecified/unknown primaries to BT.2020 (HDR) or BT.709 (SDR)
	int ResolvePrimaries(int primaries, bool is_hdr);

	/// SMPTE ST 2084 (PQ) transfer functions between signal [0, 1] and luminance [0, 10000] cd/m^2
	double PQToLinear(double value);
	double LinearToPQ(double luminance);

	/// A frame with 9 to 16 bits per component in planes of 16-bit integers
	struct Planes {
		/// Y, Cb, Cr or G, B, R (matrix 0)
		std::array<const uint8_t *, 3> data;
		/// Distance between lines in bytes
		std::array<ptrdiff_t, 3> stride;
		int width;
		int height;
		int depth;
		/// Is there only one chroma sample for two pixels?
		bool half_width;
		bool half_height;
		/// AVChromaLocation of FFmpeg, 0 if unknown
		int chroma_location;
	};

	/// Convert a frame to RGB with 16 bits per component. Transfer function and
	/// primaries stay the same.
	/// @param[out] rgb R, G and B for each pixel, without padding
	void ToRGB(Planes const& planes, ColorInfo const& color, std::vector<uint16_t> &rgb);

	/// Converts HDR to sRGB as described in ITU-R BT.2390, matching
	/// ass_track_color_to_sdr(), fast enough for video. 203 cd/m^2 become white.
	class ToneMapper {
		ColorInfo color;
		/// Light of each component. For PQ in cd/m^2, for HLG relative to the scene.
		std::vector<float> linear;
		/// For HLG: factor for the luminance, by square root
		std::vector<float> ootf;
		/// Factor for the brightest component, by its value (PQ) or by square root (HLG)
		std::vector<float> scale;
		/// sRGB with 8 bits, by square root
		std::vector<uint8_t> encode;
		std::array<float, 3> luma{};
		std::array<std::array<float, 3>, 3> matrix{};

	public:
		explicit ToneMapper(ColorInfo const& color);
		ColorInfo const& GetColorInfo() const { return color; }

		/// Convert pixels from R, G, B with 16 bits to B, G, R, 0 with 8 bits
		void Convert(const uint16_t *rgb, uint8_t *bgr0, size_t pixels) const;
	};

	/// Get a tone mapper. The last one is kept, as creating the tables takes a while.
	std::shared_ptr<const ToneMapper> GetToneMapper(ColorInfo const& color);

	/// Converts colors between color spaces, given by primaries and one of the
	/// transfer functions above
	class ColorConverter {
		int from = TRANSFER_SRGB;
		int to = TRANSFER_SRGB;
		bool is_needed = false;
		bool same_primaries = true;
		double white = DEFAULT_REFERENCE_WHITE;
		Matrix matrix{};
		std::array<double, 3> luma_from{}, luma_to{};

	public:
		/// Doesn't change anything
		ColorConverter() = default;
		/// @param white Luminance of white in SDR in cd/m^2, for converting to HDR
		ColorConverter(int from_primaries, int from_transfer, int to_primaries, int to_transfer, double white = DEFAULT_REFERENCE_WHITE);

		explicit operator bool() const { return is_needed; }
		/// Convert R, G and B from 0 to 1. Colors which don't exist in the target are clipped.
		/// @return False if this was the case
		bool Convert(float (&rgb)[3]) const;
	};

	/// Convert a 16-bit color. It stays exact if no conversion is needed.
	/// @param[out] fits False if the color doesn't exist in the target, so that the result is another one
	Color16 ConvertColor(ColorConverter const& converter, Color16 color, bool *fits = nullptr);

	/// Part of subtitles: premultiplied R, G, B and A with 16 bits
	struct Region {
		const void *pixels;
		/// Distance between lines in bytes
		ptrdiff_t stride;
		int x, y, width, height;
		/// Drawn after tone mapping, as it isn't part of the picture
		bool is_dialogue;
	};

	/// Everything that is drawn after tone mapping
	class DialogueLayer {
		std::vector<uint16_t> pixels;
		int x = 0, y = 0, width = 0, height = 0;

	public:
		/// Draw signs onto HDR video, and keep the dialogue for later. If signs are
		/// above dialogue, the result is the same as if everything was drawn in order.
		/// @param regions From back to front, signs in the color space of the video, dialogue in sRGB
		/// @param rgb Video as from ToRGB()
		void DrawSigns(std::vector<Region> const& regions, uint16_t *rgb, int frame_width, int frame_height, ToneMapper const& mapper);

		/// Draw the dialogue after tone mapping
		void Draw(uint8_t *bgr0, ptrdiff_t stride) const;
	};

	/// Call a function for parts of the range from 0 to count on several threads
	void ParallelFor(int count, std::function<void (int start, int end)> const& func);
}
