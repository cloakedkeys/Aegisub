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

#include <libaegisub/ass/color_header.h>
#include <libaegisub/color.h>
#include <libaegisub/hdr.h>

#include <optional>
#include <string>
#include <string_view>

namespace agi::ass {
	/// Converts colors in scripts for HDR so that they match the role of their line.
	/// Signs have the color space of the script, but dialogue is SDR.
	///
	/// Colors of signs always have 16 bits if they were made for HDR, and those of
	/// dialogue never do. So it's always clear what has to be done:
	///     sign with only 8 bits:   SDR to HDR, both kinds of tags are written
	///     sign with 16 bits:       nothing
	///     dialogue with 16 bits:   HDR to SDR, only the tag with 8 bits is left
	///     dialogue with 8 bits:    nothing
	/// Hence, doing it twice is the same as doing it once.
	class RoleColorConverter {
		hdr::ColorConverter to_hdr, to_sdr;

	public:
		/// @param primaries, transfer Color space of the script, as numbers of ITU-T H.273
		/// @param white Luminance of white in SDR
		RoleColorConverter(int primaries, int transfer, double white);

		/// @param info List of headers like AssFile::Info
		template<typename List>
		static RoleColorConverter ForScript(List const& info) {
			auto const transfer = GetColorHeader(info, ColorHeader::Transfer);
			return {GetPrimariesCode(GetColorHeader(info, ColorHeader::Primaries), transfer), GetTransferCode(transfer),
				GetReferenceWhite(GetColorHeader(info, ColorHeader::ReferenceWhite))};
		}

		struct Result {
			/// Number of colors which were converted
			int converted = 0;
			/// Those of them which don't exist in SDR, so they look different now
			int limited = 0;
			/// Are there any colors, also if they didn't have to be converted?
			bool has_colors = false;
		};

		/// Convert the colors in all tags of a line, also within \t(). Nothing else in
		/// the text is changed. Tags without a value and code of templates stay the same.
		/// @param[in,out] result Added to what it already contains
		std::string ConvertTags(std::string_view text, bool is_sign, Result &result) const;

		/// Convert a color of a style. Its transparency stays the same.
		/// @param color16 Same color with 16 bits, if there is one
		void ConvertStyleColor(Color &color, std::optional<Color16> &color16, bool is_sign, Result &result) const;
	};
}
