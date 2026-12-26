// Copyright (c) 2012, Thomas Goyne <plorkyeran@aegisub.org>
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

#include "libaegisub/color.h"

#include "parser.h"

#include "libaegisub/format.h"

#include <charconv>

namespace agi {

Color::Color(unsigned char r, unsigned char g, unsigned char b, unsigned char a)
: r(r), g(g), b(b), a(a)
{ }

Color::Color(std::string_view str) {
	parser::parse(*this, str);
}

std::string Color::GetAssStyleFormatted() const {
	return agi::format("&H%02X%02X%02X%02X", a, b, g, r);
}

std::string Color::GetAssOverrideFormatted() const {
	return agi::format("&H%02X%02X%02X&", b, g, r);
}

std::string Color::GetSsaFormatted() const {
	return std::to_string((a << 24) + (b << 16) + (g << 8) + r);
}

std::string Color::GetHexFormatted(bool rgba) const {
	if (rgba)
		return agi::format("#%02X%02X%02X%02X", r, g, b, a);
	return agi::format("#%02X%02X%02X", r, g, b);
}

std::string Color::GetRgbFormatted() const {
	if (a)
		return agi::format("rgba(%d, %d, %d, %d)", r, g, b, a);
	else
		return agi::format("rgb(%d, %d, %d)", r, g, b);
}

std::optional<Color16> Color16::Parse(std::string_view str) {
	if (str.starts_with("&H") || str.starts_with("&h"))
		str.remove_prefix(2);
	if (str.ends_with('&'))
		str.remove_suffix(1);
	if (str.size() != 12)
		return std::nullopt;

	uint64_t value;
	auto [end, error] = std::from_chars(str.data(), str.data() + str.size(), value, 16);
	if (error != std::errc() || end != str.data() + str.size())
		return std::nullopt;
	return Color16(value & 0xFFFF, (value >> 16) & 0xFFFF, (value >> 32) & 0xFFFF);
}

Color Color16::ToColor(unsigned char alpha) const {
	auto convert = [](uint32_t c) { return static_cast<unsigned char>((c * 255 + 32767) / 65535); };
	return Color(convert(r), convert(g), convert(b), alpha);
}

std::string Color16::GetAssFormatted() const {
	return agi::format("&H%04X%04X%04X&", b, g, r);
}

}
