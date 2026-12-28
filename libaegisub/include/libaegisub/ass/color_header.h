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

#include <algorithm>
#include <array>
#include <span>
#include <string>
#include <string_view>

namespace agi::hdr { struct ColorInfo; }

/// Headers of [Script Info] which describe the colors of a script. As in libass,
/// their names have to match exactly, and the last one wins if there are several.
/// Values don't depend on case.
namespace agi::ass {
	enum class ColorHeader {
		Primaries,
		Transfer,
		Match,
		ReferenceWhite,
		PeakLuminance
	};

	inline constexpr std::array color_headers{
		ColorHeader::Primaries,
		ColorHeader::Transfer,
		ColorHeader::Match,
		ColorHeader::ReferenceWhite,
		ColorHeader::PeakLuminance
	};

	/// Key of the header, e.g. "Color Primaries"
	std::string_view GetColorHeaderKey(ColorHeader header);

	/// Get all valid values, or an empty span for headers with a luminance
	std::span<const std::string_view> GetColorHeaderValues(ColorHeader header);

	/// Would libass accept this value? If not, it's the same as if the header was missing.
	bool IsValidColorHeader(ColorHeader header, std::string_view value);

	/// Are both values equivalent (case-insensitive for named headers, or equal valid luminances / identical raw text)?
	bool IsSameColorHeader(ColorHeader header, std::string_view a, std::string_view b);

	/// Is this a transfer function for HDR?
	bool IsHDRTransfer(std::string_view transfer);

	/// Get the numbers of ITU-T H.273 for a script, with the defaults used by players
	int GetPrimariesCode(std::string_view primaries, std::string_view transfer);
	int GetTransferCode(std::string_view transfer);

	/// Get the luminance of white in SDR in cd/m^2 as used by players, from the value of "Reference White"
	double GetReferenceWhite(std::string_view value);

	struct VideoHeaders {
		/// Empty if the video doesn't specify it, or if there is no value for it
		std::string_view primaries;
		std::string_view transfer;
		bool is_hdr;
	};

	/// Get the headers for a script whose colors have to match a video
	VideoHeaders GetHeadersForVideo(hdr::ColorInfo const& color);

	/// Get a value for "Peak Luminance", rounded up
	std::string FormatPeakLuminance(double luminance);

	/// Spaces and tabs around values don't matter. Others aren't ignored by libass.
	std::string_view TrimHeader(std::string_view value);

	// The following functions use a list of headers like AssFile::Info

	/// Get the value which is used, or an empty string if the header is missing
	template<typename List>
	std::string GetColorHeader(List const& info, ColorHeader header) {
		auto const key = GetColorHeaderKey(header);
		std::string value;
		for (auto const& line : info) {
			if (line.Key() == key)
				value = TrimHeader(line.Value());
		}
		return value;
	}

	/// Set the value, or remove the header if it's empty
	/// @return Was anything changed?
	template<typename List>
	bool SetColorHeader(List &info, ColorHeader header, std::string_view value) {
		auto const key = GetColorHeaderKey(header);
		value = TrimHeader(value);

		if (GetColorHeader(info, header) == value) return false;

		if (value.empty()) {
			bool removed = false;
			for (auto it = info.begin(); it != info.end(); ) {
				if (it->Key() == key) {
					it = info.erase(it);
					removed = true;
				}
				else
					++it;
			}
			return removed;
		}

		for (auto it = info.end(); it != info.begin(); ) {
			--it;
			if (it->Key() == key) {
				it->SetValue(value);
				return true;
			}
		}
		info.emplace_back(key, value);
		return true;
	}

	/// Does the script have any of these headers?
	template<typename List>
	bool HasColorHeaders(List const& info) {
		return std::ranges::any_of(color_headers, [&](ColorHeader header) {
			return !GetColorHeader(info, header).empty();
		});
	}
}
