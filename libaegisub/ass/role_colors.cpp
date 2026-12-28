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

#include "libaegisub/ass/role_colors.h"

#include "libaegisub/ass/color_header.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <vector>

namespace {
using agi::Color;
using agi::Color16;

constexpr int NONE = -1;

/// A tag with a valid color
struct ColorTag {
	/// The whole tag in the text, including the backslash
	size_t start, end;
	/// 0 to 3 for \1c to \4c
	int channel;
	/// Only for tags with 16 bits
	std::optional<Color16> color16;
	Color color;
	/// Index of the tag with 8 bits which this one replaces, or the other way around
	int pair = NONE;
};

/// A block without everything in parentheses, or everything in the current ones
struct Level {
	/// Last tag with 8 bits for each channel which can still get a pair
	std::array<int, 4> pending{NONE, NONE, NONE, NONE};
	/// Which channels were changed by anything on this level?
	std::array<bool, 4> is_changed{};
};

/// Colors like &H112233&. Anything else could be code of a template, or is ignored by renderers.
std::optional<Color> parse_color(std::string_view value) {
	auto digits = agi::ass::TrimHeader(value);
	if (digits.starts_with('&')) digits.remove_prefix(1);
	// Like everywhere in Aegisub, h is fine as well. libass draws these as black.
	if (digits.starts_with('H') || digits.starts_with('h')) digits.remove_prefix(1);
	if (digits.ends_with('&')) digits.remove_suffix(1);
	if (digits.empty() || digits.size() > 8) return {};
	uint32_t bgr = 0;
	auto const [ptr, err] = std::from_chars(digits.data(), digits.data() + digits.size(), bgr, 16);
	if (err != std::errc() || ptr != digits.data() + digits.size()) return {};
	return Color(bgr & 0xFF, bgr >> 8 & 0xFF, bgr >> 16 & 0xFF);
}

/// Find all colors in a block like {\1c&H112233&\t(\1c&H445566&)}
void find_colors(std::string_view text, size_t pos, size_t end, std::vector<ColorTag> &tags) {
	Level block;
	// Renderers end \t() at the first ), also if it belongs to a tag like \clip() in it.
	// So there can only be one, and everything after it isn't animated anymore.
	std::optional<Level> animation;

	while (pos < end) {
		if (text[pos] == ')') {
			if (animation) {
				// What is animated isn't the color from before it anymore
				for (size_t i = 0; i < block.pending.size(); ++i) {
					if (animation->is_changed[i]) block.pending[i] = NONE;
				}
				animation.reset();
			}
			++pos;
			continue;
		}
		if (text[pos] != '\\') {
			++pos;
			continue;
		}

		size_t const start = pos;
		size_t const next = std::min(text.find_first_of("\\()", start + 1), end);
		auto const tag = text.substr(start + 1, next - start - 1);
		pos = next;

		if (next < end && text[next] == '(' && agi::ass::TrimHeader(tag) == "t") {
			if (!animation) animation.emplace();
			++pos;
			continue;
		}

		auto& level = animation ? *animation : block;
		if (tag.starts_with('r')) {
			level.pending.fill(NONE);
			level.is_changed.fill(true);
			continue;
		}

		int channel = 0;
		auto name = tag;
		if (!name.empty() && name[0] >= '1' && name[0] <= '4') {
			channel = name[0] - '1';
			name.remove_prefix(1);
		}
		bool const has_channel = name.size() < tag.size();
		bool const is_color16 = has_channel && name.starts_with("hc");
		if (!is_color16 && (!name.starts_with('c') || (!has_channel && name.starts_with("clip")))) continue;

		auto const value = name.substr(is_color16 ? 2 : 1);
		bool is_valid = next == end || text[next] != '(';
		// Left over from an animation which already ended before it. Renderers ignore it
		// after colors with 8 bits, but those with 16 bits are invalid then.
		size_t stray_end = next;
		if (!animation && is_valid) {
			while (stray_end < end && (text[stray_end] == ')' || text[stray_end] == ' ' || text[stray_end] == '\t')) ++stray_end;
			if (stray_end < end && text[stray_end] != '\\') is_valid = false;
			while (stray_end > next && (text[stray_end - 1] == ' ' || text[stray_end - 1] == '\t')) --stray_end;
		}
		ColorTag result{start, next, channel, {}, {}};
		if (is_color16) {
			if (is_valid && stray_end == next)
				result.color16 = Color16::Parse(agi::ass::TrimHeader(value));
			// Invalid ones are ignored by renderers, but empty ones reset the color
			if (!result.color16) {
				if (agi::ass::TrimHeader(value).empty()) {
					level.pending[channel] = NONE;
					level.is_changed[channel] = true;
				}
				continue;
			}
		}
		else if (auto const color = is_valid ? parse_color(value) : std::nullopt)
			result.color = *color;
		else {
			level.pending[channel] = NONE;
			level.is_changed[channel] = true;
			continue;
		}

		// Spaces after the value aren't part of it
		while (text[result.end - 1] == ' ' || text[result.end - 1] == '\t') --result.end;
		// Another tag which needs to be valid could be added at the end
		if (stray_end > next) result.end = stray_end;
		int const index = static_cast<int>(tags.size());
		if (is_color16 && level.pending[channel] != NONE) {
			result.pair = level.pending[channel];
			tags[result.pair].pair = index;
		}
		level.pending[channel] = is_color16 ? NONE : index;
		level.is_changed[channel] = true;
		tags.push_back(result);
	}
}
}

namespace agi::ass {
RoleColorConverter::RoleColorConverter(int primaries, int transfer, double white)
: to_hdr(hdr::PRIMARIES_BT709, hdr::TRANSFER_SRGB, primaries, transfer, white)
, to_sdr(primaries, transfer, hdr::PRIMARIES_BT709, hdr::TRANSFER_SRGB, white)
{
}

std::string RoleColorConverter::ConvertTags(std::string_view text, bool is_sign, Result &result) const {
	std::vector<ColorTag> tags;
	for (size_t start = text.find('{'); start != text.npos; ) {
		size_t const end = text.find('}', start);
		if (end == text.npos) break;
		find_colors(text, start + 1, end, tags);
		start = text.find('{', end);
	}
	result.has_colors |= !tags.empty();

	auto get_sdr = [&](Color16 color) {
		bool fits;
		auto const sdr = hdr::ConvertColor(to_sdr, color, &fits).ToColor();
		++result.converted;
		result.limited += !fits;
		return sdr.GetAssOverrideFormatted();
	};

	std::string new_text;
	size_t copied = 0;
	for (auto const& tag : tags) {
		bool const is_color16 = tag.color16.has_value();
		std::string new_tag;
		// The name can be \c or \1c
		auto get_name = [&] { return text.substr(tag.start, text[tag.start + 1] == 'c' ? 2 : 3); };
		if (is_sign) {
			if (is_color16 || tag.pair != NONE) continue;
			auto const color16 = hdr::ConvertColor(to_hdr, Color16(tag.color));
			new_tag = std::string(get_name()) + color16.ToColor().GetAssOverrideFormatted()
				+ "\\" + std::to_string(tag.channel + 1) + "hc" + color16.GetAssFormatted();
			++result.converted;
		}
		else if (is_color16) {
			if (tag.pair == NONE)
				new_tag = "\\" + std::to_string(tag.channel + 1) + "c" + get_sdr(*tag.color16);
			// Otherwise this one is removed, and the other one gets the color
		}
		else {
			if (tag.pair == NONE) continue;
			new_tag = std::string(get_name()) + get_sdr(*tags[tag.pair].color16);
		}

		new_text += text.substr(copied, tag.start - copied);
		new_text += new_tag;
		copied = tag.end;
	}
	new_text += text.substr(copied);
	return new_text;
}

void RoleColorConverter::ConvertStyleColor(Color &color, std::optional<Color16> &color16, bool is_sign, Result &result) const {
	result.has_colors = true;
	if (is_sign == color16.has_value()) return;

	++result.converted;
	if (is_sign) {
		color16 = hdr::ConvertColor(to_hdr, Color16(color));
		color = color16->ToColor(color.a);
		return;
	}
	bool fits;
	color = hdr::ConvertColor(to_sdr, *color16, &fits).ToColor(color.a);
	color16.reset();
	result.limited += !fits;
}
}
