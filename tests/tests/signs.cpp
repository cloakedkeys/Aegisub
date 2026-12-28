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

#include <signs.h>

#include <ass_dialogue.h>
#include <ass_info.h>
#include <ass_style.h>
#include <libaegisub/hdr.h>

#include <main.h>

#include <ass/ass.h>

#include <cmath>
#include <random>

namespace {
const int PQ = agi::hdr::TRANSFER_PQ;
const int HLG = agi::hdr::TRANSFER_HLG;

struct Script {
	std::vector<AssInfo> info;
	EntryList<AssStyle> styles;
	EntryList<AssDialogue> events;

	~Script() {
		styles.clear_and_dispose([](AssStyle *e) { delete e; });
		events.clear_and_dispose([](AssDialogue *e) { delete e; });
	}

	/// @param colors Primary, secondary, outline and back color
	void AddStyle(std::string const& name, std::string const& colors = "&H00000000,&H00FFFFFF,&H00000000,&H00000000", std::string const& borders = "1,2,2") {
		styles.push_back(*new AssStyle("Style: " + name + ",Arial,20," + colors + ",0,0,0,0,100,100,0,0," + borders + ",7,0,0,0,1"));
	}

	void AddLine(std::string const& text, std::string const& style = "Default", bool comment = false) {
		events.push_back(*new AssDialogue((comment ? "Comment: 0,0:00:00.00,0:00:01.00," : "Dialogue: 0,0:00:00.00,0:00:01.00,") + style + ",,0,0,0,," + text));
	}

	std::string Signs(bool include_comments = false) const {
		std::string result;
		for (auto line : GetSigns(info, styles, events, include_comments)) result += line->Text.get() + "|";
		return result;
	}

	double Peak(int transfer = PQ, int primaries = 9) const {
		return GetPeakLuminanceOfSigns(info, styles, events, primaries, transfer).value_or(-1);
	}
};

/// Peak for a single line with a black style
double peak_of(std::string const& text, int transfer = PQ, int primaries = 9) {
	Script script;
	script.AddStyle("Default");
	script.AddStyle("White", "&H00FFFFFF,&H00000000,&H00000000,&H00000000");
	script.AddLine(text);
	return script.Peak(transfer, primaries);
}

double pq(double value) {
	double const x = std::pow(value, 32 / 2523.);
	return 10000 * std::pow(std::max(x - 3424 / 4096., 0.) / (2413 / 128. - 2392 / 128. * x), 16384 / 2610.);
}
}

TEST(lagi_signs, role) {
	Script script;
	script.AddStyle("Default");
	script.AddStyle("Sign");
	script.AddStyle("Song");
	script.info.emplace_back("Style Role", "Typesetting=Sign");
	script.info.emplace_back("Style Role", "Dialogue=Song");
	script.AddLine("1");
	script.AddLine("{\\pos(1,2)}2");
	script.AddLine("{ts}3");
	script.AddLine("{ts}4", "Default", true);
	script.AddLine("{dialogue}{\\pos(1,2)}5");
	script.AddLine("6", "Sign");
	script.AddLine("{dialogue}7", "Sign");
	script.AddLine("{\\pos(1,2)}8", "Song");
	script.AddLine("{ts}9", "Song");
	script.AddLine("{\\pos(1,2)}10", "Sign", true);
	EXPECT_EQ("{\\pos(1,2)}2|{ts}3|6|{ts}9|", script.Signs());

	// Data of automation scripts is saved in front of the marker
	for (auto& line : script.events) line.ExtradataIds = std::vector<uint32_t>{1, 23};
	EXPECT_EQ("Dialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,,{=1=23}1", script.events.front().GetEntryData());
	EXPECT_EQ("{\\pos(1,2)}2|{ts}3|6|{ts}9|", script.Signs());
}

TEST(lagi_signs, groups) {
	auto get = [](Script const& script) {
		std::string result;
		for (auto const& group : GetGroups(script.info, script.events)) result += group + "|";
		return result;
	};
	Script script;
	EXPECT_EQ("Dialogue|Signs|", get(script));
	script.AddStyle("Default");
	script.AddStyle("Song");
	script.info.emplace_back("Style Group", "Songs=Song");
	script.AddLine("{group:Logos}Text");
	script.AddLine("{ts}{group: My group }Text");
	script.AddLine("{group:songs}Text");
	script.AddLine("{group:signs}Text");
	script.AddLine("{group:Comment}Text", "Default", true);
	EXPECT_EQ("Dialogue|Signs|Songs|Logos|My group|", get(script));
}

TEST(lagi_signs, groups_same_as_libass) {
	std::unique_ptr<ASS_Library, decltype(&ass_library_done)> library(ass_library_init(), ass_library_done);
	ass_set_message_cb(library.get(), [](int, const char *, va_list, void *) { }, nullptr);

	std::vector<std::string> const names{"Songs", "songs", "Logos", " My group ", "signs", "DIALOGUE", "", " ", "a=b", "a\\b", "\u00DC", "\u00FC"};
	std::vector<std::string> const styles{"Default", "Sign", "Missing", "", "Sign,Default", "*sign"};
	std::vector<std::string> const starts{"", "{ts}", "{dialogue}", "{b}", "{group:Other}", "{group:", " "};
	std::mt19937 rng(1);
	auto pick = [&](std::vector<std::string> const& list) { return list[rng() % list.size()]; };
	for (int i = 0; i < 3000; ++i) {
		Script script;
		script.AddStyle("Default");
		script.AddStyle("Sign");
		for (int j = rng() % 4; j > 0; --j) {
			auto value = pick(names);
			value += rng() % 8 ? "=" : "";
			value += pick(styles);
			script.info.emplace_back(rng() % 6 ? "Style Group" : "style group", value);
		}
		for (int j = rng() % 5; j > 0; --j) {
			auto text = pick(starts);
			if (rng() % 3) text += "{group:" + pick(names) + "}";
			script.AddLine(text + "Text", "Default", rng() % 5 == 0);
		}

		std::string file = "[Script Info]\n";
		for (auto const& line : script.info) file += line.GetEntryData() + "\n";
		file += "[V4+ Styles]\n";
		for (auto const& line : script.styles) file += line.GetEntryData() + "\n";
		file += "[Events]\n";
		for (auto const& line : script.events) file += line.GetEntryData() + "\n";
		std::unique_ptr<ASS_Track, decltype(&ass_free_track)> track(ass_read_memory(library.get(), file.data(), file.size(), nullptr), ass_free_track);
		std::vector<std::string> expected;
		while (auto group = ass_track_get_group(track.get(), static_cast<int>(expected.size()))) expected.emplace_back(group);
		ASSERT_EQ(expected, GetGroups(script.info, script.events)) << file;
	}
}

TEST(lagi_signs, no_signs) {
	Script script;
	EXPECT_EQ("", script.Signs());
	EXPECT_EQ(-1, script.Peak());

	script.AddStyle("Default", "&H00FFFFFF,&H00FFFFFF,&H00FFFFFF,&H00FFFFFF");
	script.AddLine("White dialogue");
	script.AddLine("{ts}White comment", "Default", true);
	script.AddLine("{ts}");
	script.AddLine("{ts\\1c&HFFFFFF&}");
	script.AddLine("{ts}{\\alpha&HFF&}Invisible");
	EXPECT_EQ(-1, script.Peak());

	// Black isn't the same as nothing
	script.AddLine("{ts}{\\1c&H0&\\3c&H0&\\4c&H0&}Black");
	EXPECT_EQ(0, script.Peak());
}

TEST(lagi_signs, luminance) {
	EXPECT_NEAR(10000, peak_of("{ts}{\\1c&HFFFFFF&}Sign"), 0.1);
	EXPECT_NEAR(1000, peak_of("{ts}{\\1c&HFFFFFF&}Sign", HLG), 0.1);

	// HLG depends on the luminance of all components
	EXPECT_NEAR(1000 * std::pow(0.2627, 0.2), peak_of("{ts}{\\1c&H0000FF&}Sign", HLG), 0.1);
	EXPECT_NEAR(1000 * std::pow(0.678, 0.2), peak_of("{ts}{\\1c&H00FF00&}Sign", HLG), 0.1);
	EXPECT_NEAR(1000 * std::pow(0.0593, 0.2), peak_of("{ts}{\\1c&HFF0000&}Sign", HLG), 0.1);
	EXPECT_NEAR(1000 * std::pow(0.2290, 0.2), peak_of("{ts}{\\1c&H0000FF&}Sign", HLG, 12), 0.1);
	EXPECT_NEAR(203, peak_of("{ts}{\\1hc&HBFFFBFFFBFFF&}Sign", HLG), 0.5);

	// For PQ, only the brightest component counts
	EXPECT_NEAR(pq(0x9000 / 65535.), peak_of("{ts}{\\1hc&H100090002000&}Sign"), 0.01);
	EXPECT_NEAR(pq(0x9000 / 65535.), peak_of("{ts}{\\1hc&H900010002000&}Sign"), 0.01);
}

TEST(lagi_signs, only_drawn_colors) {
	double const gray = pq(0x80 / 255.);
	for (auto [text, peak] : std::vector<std::pair<const char *, double>>{
		// The secondary color is white, but only used for karaoke
		{"{ts}Black", 0},
		{"{ts}{\\k10}Karaoke", 10000},
		{"{ts}{\\kf10}{\\2c&H808080&}Karaoke", gray},
		{"{ts}{\\2c&HFFFFFF&}{\\ko10\\2a&HFF&}Karaoke", 0},
		{"{ts}{\\3c&H808080&}Border", gray},
		{"{ts}{\\3c&H808080&\\bord0}No border", 0},
		{"{ts}{\\3c&H808080&\\bord0\\ybord1}Border", gray},
		{"{ts}{\\3c&H808080&\\bord0\\ybord1\\bord}Border", gray},
		{"{ts}{\\4c&H808080&}Shadow", gray},
		{"{ts}{\\4c&H808080&\\shad0}No shadow", 0},
		{"{ts}{\\4c&H808080&\\shad0\\xshad-1}Shadow", gray},
		{"{ts}{\\1c&H808080&\\1a&HFF&}Only a border", 0},
		{"{ts}{\\4c&H808080&\\1a&HFF&}Border with a shadow", gray},
		{"{ts}{\\4c&H808080&\\1a&HFF&\\bord0}Nothing with a shadow", -1},
		{"{ts}{\\1c&H808080&\\1a&HFE&}Nearly invisible", gray},
		{"{ts}{\\1c&H808080&\\alpha&HFF&\\1a}Visible", gray},
		// Only the last one before the text counts
		{"{ts}{\\1c&HFFFFFF&\\1c&H808080&}Gray", gray},
		{"{ts}{\\1c&HFFFFFF&}{\\c&H808080&}Gray", gray},
		{"{ts}{\\1c&HFFFFFF&}{\\1c}Black", 0},
		{"{ts}Black{\\1c&HFFFFFF&}", 0},
		{"{ts}{\\1c&H808080&}Gray{\\1c&H0&}Black", gray},
		{"{ts}{\\1c&H808080&\\r}Black", 0},
		{"{ts}{\\rWhite}White", 10000},
		{"{ts}{\\rWhite\\1c&H0&\\1c}White", 10000},
		{"{ts}{\\rWhite\\r}Black", 0},
		{"{ts}{\\rUnknown}Black", 0},
		// 16 bits
		{"{ts}{\\1c&HFFFFFF&\\1hc&H808080808080&}Gray", gray},
		{"{ts}{\\1hc&HFFFFFFFFFFFF&\\1c&H808080&}Gray", gray},
		{"{ts}{\\1c&H808080&\\1hc&HFFFF&}Invalid", gray},
		{"{ts}{\\1c&HFFFFFF&\\1hc}Black", 0},
		{"{ts}{\\3hc&H808080808080&}Border", gray},
		// Animations
		{"{ts}{\\t(\\1c&H808080&)}Black to gray", gray},
		{"{ts}{\\1c&H808080&\\t(0,100,\\1c&H0&)}Gray to black", gray},
		{"{ts}{\\1c&H808080&\\t(\\1c)}Black", 0},
		{"{ts}{\\1c&H808080&\\t(\\r)}Black", 0},
		{"{ts}{\\t(0,100,2,\\1hc&H808080808080&)}Black to gray", gray},
		{"{ts}{\\t(\\1c&HFFFFFF&)\\1c&H808080&}Gray", gray},
		{"{ts}{\\1c&H808080&\\1a&HFF&\\t(\\1a&H0&)}Appears", gray},
		{"{ts}{\\3c&H808080&\\bord0\\t(\\bord2)}Border appears", gray},
		{"{ts}{\\4c&H808080&\\shad0\\t(\\shad2)\\t(\\shad0)}Shadow for some time", gray},
		{"{ts}{\\p1\\1c&H808080&}m 0 0 l 1 0 1 1", gray},
		{"{\\pos(1,2)\\1c&H808080&}Sign without a marker", gray},
		// Negative border clamps to 0; \r keeps karaoke state (matching libass)
		{"{ts}{\\3c&H808080&\\bord-5}Negative border", 0},
		{"{ts}{\\k10\\r}Reset keeps karaoke", 10000},
	})
		EXPECT_NEAR(peak, peak_of(text), 0.01) << text;
}

TEST(lagi_signs, info_sanitization_and_format) {
	Script script;
	script.info.emplace_back("ScriptType", "v4.00");
	script.info.emplace_back("Title", "Line 1\n[Events]\nDialogue: 0,0:00:00.00,0:00:01.00,Default,{ts}Injected");
	script.AddStyle("Default");
	script.AddStyle("Sign");
	script.info.emplace_back("Style Role", "Typesetting=Sign");
	script.AddLine("Dialogue line", "Default");
	script.AddLine("Sign line", "Sign");
	EXPECT_EQ("Sign line|", script.Signs());
}

TEST(lagi_signs, comments) {
	Script script;
	script.AddStyle("Default");
	script.AddStyle("Sign");
	script.info.emplace_back("Style Role", "Typesetting=Sign");
	script.AddLine("{ts}1");
	script.AddLine("{ts}2", "Default", true);
	script.AddLine("3", "Sign", true);
	script.AddLine("{dialogue}4", "Sign", true);
	script.AddLine("5", "Default", true);
	script.AddLine("6");
	EXPECT_EQ("{ts}1|", script.Signs());
	EXPECT_EQ("{ts}1|{ts}2|3|", script.Signs(true));
	EXPECT_TRUE(script.events.back().Comment == false && std::next(script.events.begin())->Comment);
}

TEST(lagi_signs, style_role_change) {
	Script script;
	script.AddStyle("Default");
	script.AddStyle("Sign");
	script.AddLine("1", "Sign");
	script.AddLine("{\\pos(1,2)}2", "Sign");
	script.AddLine("{ts}3", "*Sign");
	script.AddLine("{dialogue}4", "Sign");
	script.AddLine("5", "Sign", true);
	script.AddLine("6");
	script.AddLine("7", "Missing");

	auto get = [&](std::string_view style, std::string_view role) {
		auto const change = GetStyleRoleChange(script.info, script.styles, script.events, style, role);
		std::string result = !change.is_sign ? "?" : *change.is_sign ? "sign" : "dialogue";
		for (auto const& line : script.events) {
			if (auto it = change.lines.find(&line); it != change.lines.end())
				result += " " + line.Text.get() + (it->second ? "=sign" : "=dialogue");
		}
		return result;
	};
	EXPECT_EQ("sign 1=sign 5=sign", get("Sign", "Typesetting"));
	EXPECT_EQ("dialogue {\\pos(1,2)}2=dialogue", get("Sign", "Dialogue"));
	EXPECT_EQ("?", get("Sign", ""));
	EXPECT_EQ("?", get("Default", ""));
	// Also used by lines whose style doesn't exist
	EXPECT_EQ("sign 6=sign 7=sign", get("Default", "typesetting"));
	EXPECT_EQ("?", get("Unused", ""));

	script.info.emplace_back("Style Role", "Typesetting=Sign");
	EXPECT_EQ("? 1=dialogue 5=dialogue", get("Sign", ""));
	EXPECT_EQ("dialogue 1=dialogue {\\pos(1,2)}2=dialogue 5=dialogue", get("Sign", "Dialogue"));
	EXPECT_EQ("?", get("Sign", "Typesetting"));

	// All lines are signs already, so the colors of the style are HDR already
	script.AddStyle("Positioned");
	script.AddLine("{\\pos(1,2)}8", "Positioned");
	EXPECT_EQ("?", get("Positioned", "Typesetting"));
	EXPECT_EQ("dialogue {\\pos(1,2)}8=dialogue", get("Positioned", "Dialogue"));
	EXPECT_EQ("sign", get("Unused", "Typesetting"));

	// All lines with the default style are signs, but another one uses it as well
	Script missing;
	missing.AddStyle("Default");
	missing.info.emplace_back("Style Role", "Typesetting=Default");
	missing.AddLine("{\\pos(1,2)}1");
	EXPECT_FALSE(GetStyleRoleChange(missing.info, missing.styles, missing.events, "Default", "").is_sign);
	missing.info.back().SetValue("Dialogue=Default");
	EXPECT_EQ(true, GetStyleRoleChange(missing.info, missing.styles, missing.events, "Default", "").is_sign);
	missing.AddLine("2", "Missing");
	EXPECT_FALSE(GetStyleRoleChange(missing.info, missing.styles, missing.events, "Default", "").is_sign);

	// Comments aren't shown, so they don't count for the style
	Script signs;
	signs.AddStyle("Sign");
	signs.info.emplace_back("Style Role", "Dialogue=Sign");
	signs.AddLine("{\\pos(1,2)}1", "Sign");
	signs.AddLine("2", "Sign", true);
	auto const change = GetStyleRoleChange(signs.info, signs.styles, signs.events, "Sign", "");
	EXPECT_EQ(true, change.is_sign);
	EXPECT_EQ(1u, change.lines.size());
}

TEST(lagi_signs, styles) {
	double const gray = pq(0x80 / 255.);
	Script script;
	script.AddLine("{ts}White, as there is no style");
	EXPECT_NEAR(10000, script.Peak(), 0.1);

	script.AddStyle("Default");
	EXPECT_EQ(0, script.Peak());
	script.AddLine("{ts}", "Gray");
	script.AddStyle("Gray", "&H00808080,&H00FFFFFF,&H00000000,&H00000000");
	EXPECT_EQ(0, script.Peak());
	script.AddLine("{ts}Gray", "*Gray");
	EXPECT_NEAR(gray, script.Peak(), 0.01);

	// The last header wins
	script.info.emplace_back("Style PrimaryColour16", "&HFFFFFFFFFFFF&=Gray");
	EXPECT_NEAR(10000, script.Peak(), 0.1);
	script.info.emplace_back("Style PrimaryColour16", "&H900090009000&=Default,Gray");
	EXPECT_NEAR(pq(0x9000 / 65535.), script.Peak(), 0.01);

	// Karaoke and shadows of one line don't matter for the next one
	Script lines;
	lines.AddStyle("Default", "&H00000000,&H00FFFFFF,&H00000000,&H00FFFFFF", "1,0,0");
	lines.AddLine("{ts}{\\k10\\2a&HFF&}Karaoke with an invisible color");
	lines.AddLine("{ts}{\\shad1\\4c&H808080&}Shadow");
	lines.AddLine("{ts}Black");
	EXPECT_NEAR(gray, lines.Peak(), 0.01);

	Script boxes;
	boxes.AddStyle("Default", "&H00000000,&H00000000,&H00808080,&H00FFFFFF", "3,1,0");
	boxes.AddLine("{ts}Box with the color of the border");
	EXPECT_NEAR(gray, boxes.Peak(), 0.01);
	boxes.AddStyle("Other", "&H00000000,&H00000000,&H00000000,&H00FFFFFF", "4,0,0");
	boxes.AddLine("{ts}Box with the color of the shadow", "Other");
	EXPECT_NEAR(10000, boxes.Peak(), 0.1);
}

// The brightest color which libass really asks for while drawing
TEST(lagi_signs, same_as_libass) {
	std::unique_ptr<ASS_Library, decltype(&ass_library_done)> library(ass_library_init(), ass_library_done);
	ass_set_message_cb(library.get(), [](int, const char *, va_list, void *) { }, nullptr);
	std::unique_ptr<ASS_Renderer, decltype(&ass_renderer_done)> renderer(ass_renderer_init(library.get()), ass_renderer_done);
	ass_set_fonts(renderer.get(), nullptr, "sans-serif", ASS_FONTPROVIDER_AUTODETECT, nullptr, 1);
	ass_set_frame_size(renderer.get(), 64, 64);
	ass_set_storage_size(renderer.get(), 64, 64);
	std::unique_ptr<ASS_Compositor, decltype(&ass_compositor_free)> compositor(ass_compositor_new(renderer.get(), ASS_PIXFMT_RGBA16), ass_compositor_free);
	double peak = -1;
	ass_compositor_set_color_func(compositor.get(), [](float rgb[3], ASS_ColorSource source, ASS_RegionRole role, void *data) {
		if (source == ASS_COLOR_SCRIPT && role == ASS_ROLE_TYPESETTING) {
			auto& peak = *static_cast<double *>(data);
			peak = std::max(peak, pq(std::max({rgb[0], rgb[1], rgb[2]})));
		}
	}, &peak);

	auto draw = [&](Script const& script) {
		std::string file = "[Script Info]\n";
		for (auto const& line : script.info) file += line.GetEntryData() + "\n";
		file += "[V4+ Styles]\n";
		for (auto const& line : script.styles) file += line.GetEntryData() + "\n";
		file += "[Events]\n" + script.events.front().GetEntryData() + "\n";
		std::unique_ptr<ASS_Track, decltype(&ass_free_track)> track(ass_read_memory(library.get(), file.data(), file.size(), nullptr), ass_free_track);

		peak = -1;
		for (int time : {0, 100, 200, 400, 600, 800, 999}) {
			auto frame = ass_compositor_render(compositor.get(), track.get(), time, nullptr);
			if (frame) ass_frame_unref(frame);
		}
		return file;
	};

	Script white;
	white.AddLine("{\\pos(20,20)\\p1}m 0 0 l 10 0 10 10 0 10");
	draw(white);
	if (peak < 0) GTEST_SKIP() << "libass found no font, which it even needs for drawings";
	ASSERT_NEAR(10000, peak, 0.1);

	std::mt19937 rng(1);
	auto random = [&](int count) { return static_cast<int>(rng() % count); };
	auto hex = [&](int digits) {
		std::string result = "&H";
		for (int i = 0; i < digits; ++i) result += "0123456789ABCDEF"[random(16)];
		return result + "&";
	};
	auto number = [&] { return std::to_string(random(3)); };
	auto alpha = [&] { return random(3) ? "&H" + std::to_string(random(100)) + "&" : std::string("&HFF&"); };

	int drawn = 0, exact = 0;
	for (int i = 0; i < 5000; ++i) {
		Script script;
		script.info.emplace_back("PlayResX", "64");
		script.info.emplace_back("PlayResY", "64");
		for (auto name : {"Default", "Sign", "Other"}) {
			std::string colors;
			for (int j = 0; j < 4; ++j) {
				auto color = hex(8);
				if (random(3) == 0) color.replace(2, 2, "FF");
				if (!colors.empty()) colors += ",";
				colors += color.substr(0, color.size() - 1);
			}
			// Separate statements, so that all compilers use the same random numbers
			auto borders = std::to_string(std::array{1, 3, 4}[random(3)]);
			borders += "," + number();
			borders += "," + number();
			script.AddStyle(name, colors, borders);
			if (random(3) == 0) {
				auto const key = std::array{"Style PrimaryColour16", "Style SecondaryColour16", "Style OutlineColour16", "Style BackColour16"}[random(4)];
				script.info.emplace_back(key, hex(12) + "=" + name);
			}
		}

		// If the same thing was animated twice, the end of the first one might never be visible
		std::array<bool, 4> is_animated{};
		bool has_karaoke = false, has_other_animation = false;
		auto tag = [&](bool animation) -> std::string {
			int const type = random(12);
			if (animation && std::exchange(is_animated[type % 4], true)) return "";
			std::string const channel = std::to_string(type % 4 + 1);
			if (type < 4) return "\\" + channel + "c" + (random(6) ? hex(6) : "");
			if (type < 8) return "\\" + channel + "hc" + (random(6) ? hex(random(8) ? 12 : 8) : "");
			if (animation) {
				if (random(4) == 0) return "\\r";
				has_other_animation = true;
			}
			switch (random(6)) {
				case 0:  return "\\alpha" + (random(4) ? alpha() : "");
				case 1:  return "\\" + channel + "a" + (random(4) ? alpha() : "");
				case 2:
				case 3: {
					std::string const name = std::array{"\\bord", "\\xbord", "\\ybord", "\\shad", "\\xshad", "\\yshad"}[random(6)];
					return name + (random(4) ? number() : "");
				}
				case 4:  return std::string("\\r") + std::array{"", "Sign", "Other", "Unknown"}[random(4)];
				default: return animation || std::exchange(has_karaoke, true) ? "" : "\\kf100";
			}
		};
		std::string text = "{\\pos(20,20)\\p1}";
		for (int block = random(3); block >= 0; --block) {
			text += "{";
			for (int j = random(5); j >= 0; --j) text += tag(false);
			if (random(2) == 0) {
				text += "\\t(200,600," + tag(true);
				text += tag(true) + ")";
			}
			text += "}m 0 0 l 10 0 10 10 0 10 ";
		}
		script.AddLine(text, std::array{"Default", "Sign", "Other"}[random(3)]);
		std::string const file = draw(script);
		drawn += peak >= 0;
		exact += !has_karaoke && !has_other_animation;
		double const tolerance = 0.01 + peak * 1e-4;
		// The brightest color could be hidden while it's reached. This isn't checked, so the
		// result can be too high then, but never too low.
		if (has_karaoke || has_other_animation)
			ASSERT_GE(script.Peak(), peak - tolerance) << file;
		else
			ASSERT_NEAR(peak, script.Peak(), tolerance) << file;
	}
	EXPECT_GT(drawn, 4500);
	EXPECT_GT(exact, 2000);
}
