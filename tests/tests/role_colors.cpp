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

#include <libaegisub/ass/role_colors.h>

#include <libaegisub/hdr.h>

#include <main.h>

#include <ass/ass.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <random>

using agi::Color;
using agi::Color16;
using agi::ass::RoleColorConverter;
using agi::hdr::ColorConverter;

namespace {
const int PQ = agi::hdr::TRANSFER_PQ;
const int SRGB = agi::hdr::TRANSFER_SRGB;

const RoleColorConverter converter(9, PQ, 203);
const ColorConverter to_hdr(1, SRGB, 9, PQ), to_sdr(9, PQ, 1, SRGB);

/// Same as {A} for a color in the tests: SDR, and in HDR with both tags
std::string sdr(const char *color) { return Color(color).GetAssOverrideFormatted(); }
std::string hdr8(const char *color) { return agi::hdr::ConvertColor(to_hdr, Color16(Color(color))).ToColor().GetAssOverrideFormatted(); }
std::string hdr16(const char *color) { return agi::hdr::ConvertColor(to_hdr, Color16(Color(color))).GetAssFormatted(); }

const char *const A = "&H102030&";
const char *const B = "&HFFFFFF&";

// No std::regex in these tests: with libc++ and the locale of boost, [0-9] can match two characters

/// Replace A8 and A16 by the colors in HDR, and A by the one in SDR. The same for B.
std::string fill(std::string_view text) {
	std::string result;
	for (size_t i = 0; i < text.size(); ++i) {
		bool const is_value = i > 0 && (text[i - 1] == 'c' || text[i - 1] == '(');
		auto const color = !is_value ? nullptr : text[i] == 'A' ? A : text[i] == 'B' ? B : nullptr;
		if (!color)
			result += text[i];
		else if (text.substr(i + 1).starts_with("16")) {
			result += hdr16(color);
			i += 2;
		}
		else if (text.substr(i + 1).starts_with("8")) {
			result += hdr8(color);
			i += 1;
		}
		else
			result += sdr(color);
	}
	return result;
}

/// Remove all tags like \1c&H112233& and \1hc&H111122223333&
std::string remove_colors(std::string_view text) {
	std::string result;
	for (size_t start = 0; start < text.size(); ) {
		size_t pos = start + 1;
		if (text[start] == '\\') {
			if (pos < text.size() && text[pos] >= '1' && text[pos] <= '4') ++pos;
			if (text.substr(pos).starts_with("h")) ++pos;
			if (text.substr(pos).starts_with("c&H")) {
				size_t const end = text.find_first_not_of("0123456789ABCDEF", pos + 3);
				if (end != text.npos && end > pos + 3 && text[end] == '&') {
					start = end + 1;
					continue;
				}
			}
		}
		result += text[start++];
	}
	return result;
}

struct Case { const char *before, *after; int converted; };

void check(Case const& test, bool is_sign) {
	auto const before = fill(test.before), after = fill(test.after);
	RoleColorConverter::Result result;
	auto const text = converter.ConvertTags(before, is_sign, result);
	EXPECT_EQ(after, text) << before;
	EXPECT_EQ(test.converted, result.converted) << before;
	EXPECT_EQ(0, result.limited) << before;

	RoleColorConverter::Result again;
	EXPECT_EQ(text, converter.ConvertTags(text, is_sign, again)) << before;
	EXPECT_EQ(0, again.converted) << before;
}
}

TEST(lagi_role_colors, helpers) {
	EXPECT_EQ("{\\1c" + sdr(A) + "\\3c" + hdr8(B) + "\\3hc" + hdr16(B) + "}A8 \\1c(" + sdr(A) + ")", fill("{\\1cA\\3cB8\\3hcB16}A8 \\1c(A)"));
	EXPECT_EQ("{\\fs20\\1c&H11\\1c&&}\\1a&H11&", remove_colors("{\\1c&H00FF00&\\fs20\\c&HFFEEDD&\\1c&H11\\1c&&\\4hc&H111122223333&}\\3c&H1&\\1a&H11&"));
}

TEST(lagi_role_colors, to_sign) {
	for (auto const& test : std::vector<Case>{
		{"Text", "Text", 0},
		{"{\\1cA}Text", "{\\1cA8\\1hcA16}Text", 1},
		{"{\\cA}Text", "{\\cA8\\1hcA16}Text", 1},
		{"{\\2cA\\3cB\\4cA}Text", "{\\2cA8\\2hcA16\\3cB8\\3hcB16\\4cA8\\4hcA16}Text", 3},
		{"{ts}{\\pos(1,2)\\1cA\\fs20}Te{\\1cB}xt", "{ts}{\\pos(1,2)\\1cA8\\1hcA16\\fs20}Te{\\1cB8\\1hcB16}xt", 2},
		// Already converted
		{"{\\1cA8\\1hcA16}Text", "{\\1cA8\\1hcA16}Text", 0},
		{"{\\cA8\\1hcA16}Text", "{\\cA8\\1hcA16}Text", 0},
		{"{\\1cA8\\pos(1,2)\\1hcA16}Text", "{\\1cA8\\pos(1,2)\\1hcA16}Text", 0},
		{"{\\1cA8\\clip(1,2,3,4)\\1hcA16}Text", "{\\1cA8\\clip(1,2,3,4)\\1hcA16}Text", 0},
		{"{\\1cA8\\3cB\\1hcA16}Text", "{\\1cA8\\3cB8\\3hcB16\\1hcA16}Text", 1},
		{"{\\1hcA16}Text", "{\\1hcA16}Text", 0},
		// The one with 8 bits is used if it comes later
		{"{\\1hcA16\\1cB}Text", "{\\1hcA16\\1cB8\\1hcB16}Text", 1},
		{"{\\1cA8\\1hcA16\\1cB}Text", "{\\1cA8\\1hcA16\\1cB8\\1hcB16}Text", 1},
		// \r ends a pair
		{"{\\1cA\\r\\1hcB16}Text", "{\\1cA8\\1hcA16\\r\\1hcB16}Text", 1},
		{"{\\1cA\\rOther\\1cB}Text", "{\\1cA8\\1hcA16\\rOther\\1cB8\\1hcB16}Text", 2},
		// So do other blocks and other colors
		{"{\\1cA}{\\1hcB16}Text", "{\\1cA8\\1hcA16}{\\1hcB16}Text", 1},
		{"{\\1cA\\2hcB16}Text", "{\\1cA8\\1hcA16\\2hcB16}Text", 1},
		// Animations
		{"{\\t(\\1cA)}Text", "{\\t(\\1cA8\\1hcA16)}Text", 1},
		{"{\\1cA\\t(0,500,\\1cB\\fs20)}Text", "{\\1cA8\\1hcA16\\t(0,500,\\1cB8\\1hcB16\\fs20)}Text", 2},
		{"{\\t(\\1cA8\\1hcA16)}Text", "{\\t(\\1cA8\\1hcA16)}Text", 0},
		{"{\\1cA\\t(\\1hcB16)}Text", "{\\1cA8\\1hcA16\\t(\\1hcB16)}Text", 1},
		{"{\\t(\\1cA)\\1hcB16}Text", "{\\t(\\1cA8\\1hcA16)\\1hcB16}Text", 1},
		{"{\\1cA\\t(\\1cB)\\1hcB16}Text", "{\\1cA8\\1hcA16\\t(\\1cB8\\1hcB16)\\1hcB16}Text", 2},
		{"{\\1cA8\\t(\\2cB)\\1hcA16}Text", "{\\1cA8\\t(\\2cB8\\2hcB16)\\1hcA16}Text", 1},
		{"{\\1cA\\t(\\r)\\1hcB16}Text", "{\\1cA8\\1hcA16\\t(\\r)\\1hcB16}Text", 1},
		{"{\\t(\\1cA\\clip(1,2,3,4))\\1hcB16}Text", "{\\t(\\1cA8\\1hcA16\\clip(1,2,3,4))\\1hcB16}Text", 1},
		{"{\\1cA\\t(\\1cB\\clip(1,2,3,4))\\1hcB16}Text", "{\\1cA8\\1hcA16\\t(\\1cB8\\1hcB16\\clip(1,2,3,4))\\1hcB16}Text", 2},
		// It ends at the first parenthesis, so the color isn't animated. The last one is
		// ignored, but would make a color with 16 bits invalid.
		{"{\\t(\\clip(1,2,3,4)\\1cA)\\fs20}Text", "{\\t(\\clip(1,2,3,4)\\1cA8\\1hcA16\\fs20}Text", 1},
		{"{\\t(\\clip(1,2,3,4)\\1cA ) )}Text", "{\\t(\\clip(1,2,3,4)\\1cA8\\1hcA16}Text", 1},
		{"{\\t(\\clip(1,2,3,4)\\1cA\\1hcB16)}Text", "{\\t(\\clip(1,2,3,4)\\1cA8\\1hcA16\\1hcB16)}Text", 1},
		{"{\\t(\\clip(1,2,3,4)\\1cA)x\\1c(A)\\1cA(}Text", "{\\t(\\clip(1,2,3,4)\\1cA)x\\1c(A)\\1cA(}Text", 0},
		// Everything else
		{"{\\1c}Text", "{\\1c}Text", 0},
		{"{\\1cA\\1c}Text", "{\\1cA8\\1hcA16\\1c}Text", 1},
		{"{\\1cA\\1hc}Text", "{\\1cA8\\1hcA16\\1hc}Text", 1},
		{"{\\1cA\\1hc\\1hcB16}Text", "{\\1cA8\\1hcA16\\1hc\\1hcB16}Text", 1},
		{"{\\clip(1,2,3,4)\\1a&HFF&\\alpha&H10&}Text", "{\\clip(1,2,3,4)\\1a&HFF&\\alpha&H10&}Text", 0},
		{"\\1cA {1cA} {comment A}", "\\1cA {1cA} {comment A}", 0},
		{"{\\1cA", "{\\1cA", 0},
		{"{\\1cA \\fs20}Text", "{\\1cA8\\1hcA16 \\fs20}Text", 1},
		{"{\\1c102030}{\\1c&H102030}", "{\\1cA8\\1hcA16}{\\1cA8\\1hcA16}", 2},
		{"{\\1c&h102030&}{\\1ch102030}", "{\\1cA8\\1hcA16}{\\1cA8\\1hcA16}", 2},
		{"{\\1c&h102030&\\1hc&h555566667777&}", "{\\1c&h102030&\\1hc&h555566667777&}", 0},
		// Invalid ones are ignored by renderers
		{"{\\1cA\\1hc&H12&}Text", "{\\1cA8\\1hcA16\\1hc&H12&}Text", 1},
		// Parentheses outside \t() must not start an animation scope
		{"{(note)\\1cA}Text", "{(note)\\1cA8\\1hcA16}Text", 1},
		{"{\\1cA8\\fnFont(1\\1hcA16}Text", "{\\1cA8\\fnFont(1\\1hcA16}Text", 0},
		// Templates
		{"{\\1c!color()!\\3c$x\\fs!f(1)!}", "{\\1c!color()!\\3c$x\\fs!f(1)!}", 0},
		{"{\\1c!f(\"\\1hc\")!\\3cA}", "{\\1c!f(\"\\1hc\")!\\3cA8\\3hcA16}", 1},
	})
		check(test, true);
}

TEST(lagi_role_colors, to_dialogue) {
	for (auto const& test : std::vector<Case>{
		{"{\\1cA8\\1hcA16}Text", "{\\1cA}Text", 1},
		{"{\\cA8\\1hcA16}Text", "{\\cA}Text", 1},
		{"{\\1c&h102030&\\1hcB16}Text", "{\\1cB}Text", 1},
		{"{\\1hcA16}Text", "{\\1cA}Text", 1},
		{"{\\3hcA16\\4cB8\\4hcB16}Text", "{\\3cA\\4cB}Text", 2},
		{"{\\1cA8\\fs20\\1hcA16\\b1}Text", "{\\1cA\\fs20\\b1}Text", 1},
		{"{\\1cA}Text", "{\\1cA}Text", 0},
		// Only the last one before the text counts, and the order stays the same
		{"{\\1hcA16\\1cB}Text", "{\\1cA\\1cB}Text", 1},
		{"{\\1cA8\\1hcA16\\1hcB16}Text", "{\\1cA\\1cB}Text", 2},
		{"{\\1cA\\r\\1hcB16}Text", "{\\1cA\\r\\1cB}Text", 1},
		{"{\\1cA}{\\1hcB16}Text", "{\\1cA}{\\1cB}Text", 1},
		// Animations
		{"{\\t(\\1cA8\\1hcA16)}Text", "{\\t(\\1cA)}Text", 1},
		{"{\\1cA\\t(\\1hcB16)}Text", "{\\1cA\\t(\\1cB)}Text", 1},
		{"{\\1cA\\t(\\1cB)\\1hcB16}Text", "{\\1cA\\t(\\1cB)\\1cB}Text", 1},
		{"{\\t(\\1cA8\\1hcA16\\clip(1,2,3,4))\\1hcB16}Text", "{\\t(\\1cA\\clip(1,2,3,4))\\1cB}Text", 2},
		{"{\\t(\\clip(1,2,3,4)\\1cA8\\1hcA16\\fs20)}Text", "{\\t(\\clip(1,2,3,4)\\1cA\\fs20)}Text", 1},
		{"{\\1hc}{\\1cA\\1hc}Text", "{\\1hc}{\\1cA\\1hc}Text", 0},
		{"{\\1hc&H12&}Text", "{\\1hc&H12&}Text", 0},
		{"{\\1hcA16 }Text", "{\\1cA }Text", 1},
	})
		check(test, false);
}

TEST(lagi_role_colors, result) {
	RoleColorConverter::Result result;
	converter.ConvertTags("Text", true, result);
	EXPECT_FALSE(result.has_colors);
	converter.ConvertTags("{\\1c\\3a&HFF&}Text", true, result);
	EXPECT_FALSE(result.has_colors);
	converter.ConvertTags("{\\1c&HFF&\\1hc&HFFFF&}{\\1hc&H00000000FFFF&}", true, result);
	EXPECT_TRUE(result.has_colors);
	EXPECT_EQ(1, result.converted);

	// Brighter than white, and outside of BT.709
	result = {};
	EXPECT_EQ("{\\1c&HFFFFFF&\\2c&H0000E1&\\3c&H000000&}", converter.ConvertTags("{\\1hc&HA000A000A000&\\2hc&H000000008000&\\3hc&H000000000000&}", false, result));
	EXPECT_EQ(3, result.converted);
	EXPECT_EQ(2, result.limited);
}

TEST(lagi_role_colors, style) {
	RoleColorConverter::Result result;
	Color color(16, 32, 48, 77);
	std::optional<Color16> color16;
	converter.ConvertStyleColor(color, color16, false, result);
	EXPECT_EQ(Color(16, 32, 48, 77), color);
	EXPECT_FALSE(color16);
	EXPECT_EQ(0, result.converted);

	for (int i = 0; i < 2; ++i) {
		converter.ConvertStyleColor(color, color16, true, result);
		ASSERT_TRUE(color16);
		EXPECT_EQ(agi::hdr::ConvertColor(to_hdr, Color16(Color(16, 32, 48))), *color16);
		EXPECT_EQ(color16->ToColor(77), color);
		EXPECT_EQ(1, result.converted);
	}
	converter.ConvertStyleColor(color, color16, false, result);
	EXPECT_EQ(Color(16, 32, 48, 77), color);
	EXPECT_FALSE(color16);
	EXPECT_EQ(2, result.converted);
	EXPECT_EQ(0, result.limited);

	color16 = Color16(65535, 65535, 65535);
	converter.ConvertStyleColor(color, color16, false, result);
	EXPECT_EQ(Color(255, 255, 255, 77), color);
	EXPECT_EQ(1, result.limited);
}

// The colors libass really draws have to be the same ones, in the other color space
TEST(lagi_role_colors, same_as_libass) {
	std::unique_ptr<ASS_Library, decltype(&ass_library_done)> library(ass_library_init(), ass_library_done);
	ass_set_message_cb(library.get(), [](int, const char *, va_list, void *) { }, nullptr);
	std::unique_ptr<ASS_Renderer, decltype(&ass_renderer_done)> renderer(ass_renderer_init(library.get()), ass_renderer_done);
	ass_set_fonts(renderer.get(), nullptr, "sans-serif", ASS_FONTPROVIDER_AUTODETECT, nullptr, 1);
	ass_set_frame_size(renderer.get(), 64, 64);
	ass_set_storage_size(renderer.get(), 64, 64);
	std::unique_ptr<ASS_Compositor, decltype(&ass_compositor_free)> compositor(ass_compositor_new(renderer.get(), ASS_PIXFMT_RGBA16), ass_compositor_free);
	std::vector<Color16> colors;
	ass_compositor_set_color_func(compositor.get(), [](float rgb[3], ASS_ColorSource, ASS_RegionRole, void *data) {
		auto get = [&](int i) { return static_cast<uint16_t>(std::lround(rgb[i] * 65535)); };
		static_cast<std::vector<Color16> *>(data)->emplace_back(get(0), get(1), get(2));
	}, &colors);

	struct Style { Color colors[4]; std::optional<Color16> colors16[4]; };
	auto draw = [&](Style const& style, std::string const& text) {
		std::string script = "[Script Info]\nPlayResX: 64\nPlayResY: 64\n", line = "Style: Default,Arial,20";
		const char *const keys[] = {"Primary", "Secondary", "Outline", "Back"};
		for (int i = 0; i < 4; ++i) {
			line += "," + style.colors[i].GetAssStyleFormatted();
			if (style.colors16[i])
				script += std::string("Style ") + keys[i] + "Colour16: " + style.colors16[i]->GetAssFormatted() + "=Default\n";
		}
		script += "[V4+ Styles]\n" + line + ",0,0,0,0,100,100,0,0,1,2,2,7,0,0,0,1\n[Events]\nDialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,," + text + "\n";
		std::unique_ptr<ASS_Track, decltype(&ass_free_track)> track(ass_read_memory(library.get(), script.data(), script.size(), nullptr), ass_free_track);
		colors.clear();
		// Not in the middle of an animation, as this is different in PQ and sRGB
		for (int time : {0, 200, 600, 999}) {
			auto frame = ass_compositor_render(compositor.get(), track.get(), time, nullptr);
			if (frame) ass_frame_unref(frame);
		}
		return colors;
	};
	if (draw({}, "{\\p1}m 0 0 l 10 0 10 10 0 10").empty()) GTEST_SKIP() << "libass found no font, which it even needs for drawings";

	std::mt19937 rng(1);
	auto random = [&](int count) { return static_cast<int>(rng() % count); };
	/// Colors which exist in SDR
	auto random_color = [&] { return Color(random(256), random(256), random(256)); };
	auto random_hdr = [&] { return agi::hdr::ConvertColor(to_hdr, Color16(random_color())); };

	int converted = 0;
	for (int i = 0; i < 4000; ++i) {
		bool const to_sign = i % 2;
		// Colors are written as for the old role
		auto tag = [&](std::string const& channel) {
			auto const color = random_color();
			std::string const space = random(4) ? "" : " ";
			if (to_sign) return "\\" + channel + "c" + color.GetAssOverrideFormatted() + space;
			auto const color16 = random_hdr();
			std::string const pair = "\\" + channel + "hc" + color16.GetAssFormatted();
			// The tag before it doesn't matter
			return (random(3) ? "\\" + channel + "c" + color.GetAssOverrideFormatted() + (random(4) ? "" : "\\fs30") : "") + pair + space;
		};
		auto tags = [&](bool is_animation) {
			std::string result;
			for (int j = random(4); j > 0; --j) {
				switch (random(8)) {
					case 0:  result += random(2) ? "\\r" : "\\bord1"; break;
					case 1:  if (!is_animation) result += "\\3a&H20&"; break;
					case 2:  result += "\\" + std::to_string(random(4) + 1) + (random(2) || to_sign ? "c" : "hc"); break;
					default: result += tag(std::to_string(random(4) + 1));
				}
			}
			return result;
		};
		std::string text = "{\\pos(20,20)\\p1}";
		for (int block = random(3); block >= 0; --block) {
			text += "{" + tags(false);
			if (random(2)) {
				text += random(2) ? "\\t(200,600," : "\\t(200,600,\\clip(0,0,64,64)";
				// Colors with 16 bits would be invalid at the end if the animation already ended before
				text += tags(true) + (to_sign ? ")" : "\\fs20)");
			}
			if (random(3) == 0) text += tags(false);
			text += "}m 0 0 l 10 0 10 10 0 10 ";
		}

		Style style;
		for (int j = 0; j < 4; ++j) {
			style.colors[j] = random_color();
			if (!to_sign) {
				style.colors16[j] = random_hdr();
				style.colors[j] = style.colors16[j]->ToColor();
			}
		}
		auto const before = draw(style, text);
		RoleColorConverter::Result result;
		auto const new_text = converter.ConvertTags(text, to_sign, result);
		for (int j = 0; j < 4; ++j) converter.ConvertStyleColor(style.colors[j], style.colors16[j], to_sign, result);
		auto const after = draw(style, new_text);
		converted += result.converted;

		ASSERT_EQ(0, result.limited);
		ASSERT_EQ(before.size(), after.size()) << text << "\n" << new_text;
		for (size_t j = 0; j < before.size(); ++j) {
			auto const expected = agi::hdr::ConvertColor(to_sign ? to_hdr : to_sdr, before[j]);
			if (to_sign)
				ASSERT_EQ(expected.GetAssFormatted(), after[j].GetAssFormatted()) << text << "\n" << new_text;
			else
				ASSERT_EQ(Color16(expected.ToColor()).GetAssFormatted(), after[j].GetAssFormatted()) << text << "\n" << new_text;
		}
	}
	EXPECT_GT(converted, 20000);
}

// Nothing apart from colors is changed, and the way back leads to the same colors
TEST(lagi_role_colors, there_and_back) {
	std::vector<std::string> const parts{"{", "}", "\\1c&H112233&", "\\c&HFFEEDD&", "\\3c&H00FF00&", "\\4c", "\\r", "\\rSign", "\\t(0,100,", "\\t(", ")", "\\clip(1,2,3,4)",
		"\\1a&H80&", "\\fs20", " ", "Text", "\\N", "!code(1)!", "\\1c$color", "\\k20", "\\1c(&HFF&)", "{\\\\", "&H112233&"};
	std::mt19937 rng(2);
	int exact = 0;
	for (int i = 0; i < 20000; ++i) {
		std::string text;
		for (int j = rng() % 16; j > 0; --j) text += parts[rng() % parts.size()];

		RoleColorConverter::Result there, back;
		auto const sign = converter.ConvertTags(text, true, there);
		auto const dialogue = converter.ConvertTags(sign, false, back);
		// Only parentheses without a meaning can be removed, and spaces next to them
		bool const is_exact = std::count(text.begin(), text.end(), ')') == std::count(sign.begin(), sign.end(), ')');
		exact += is_exact;
		auto simplify = [&](std::string str) {
			if (!is_exact) std::erase_if(str, [](char c) { return c == ')' || c == ' '; });
			return str;
		};
		ASSERT_EQ(simplify(text), simplify(dialogue)) << sign;
		ASSERT_EQ(there.converted, back.converted) << text;
		ASSERT_EQ(0, back.limited) << text;
		ASSERT_EQ(simplify(remove_colors(text)), simplify(remove_colors(sign))) << text;
	}
	EXPECT_GT(exact, 15000);
}
