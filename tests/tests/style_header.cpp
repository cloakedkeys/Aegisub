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

#include <libaegisub/ass/style_header.h>

#include <libass_helper.h>
#include <main.h>

#include <list>
#include <random>

using namespace agi::ass;

namespace {
// Same interface as AssInfo
class Line {
	std::string key, value;

public:
	Line(std::string_view key, std::string_view value) : key(key), value(value) { }
	std::string_view Key() const { return key; }
	std::string_view Value() const { return value; }
	void SetValue(std::string_view new_value) { value = new_value; }
};

using Lines = std::vector<Line>;

std::string to_string(Lines const& lines) {
	std::string str;
	for (auto const& line : lines)
		str.append(line.Key()).append(": ").append(line.Value()).append("\n");
	return str;
}

const auto Role = StyleProperty::Role;
const auto Group = StyleProperty::Group;
const auto Colour = StyleProperty::PrimaryColour16;

class LibassTrack {
	test_libass::LibraryPtr library = test_libass::MakeSilentLibrary();
	test_libass::TrackPtr track;

public:
	/// Each style has two events, the second one with a position
	void Read(Lines const& lines, std::vector<std::string> const& styles) {
		std::string script = "[Script Info]\n" + to_string(lines) + "[V4+ Styles]\nFormat: Name, Fontname\n";
		for (auto const& style : styles)
			script += "Style: " + style + ",Arial\n";
		script += "[Events]\nFormat: Start, End, Style, Text\n";
		for (auto const& style : styles)
			for (auto text : {"Text", "{\\pos(1,2)}Text"})
				script += "Dialogue: 0:00:00.00,0:00:01.00," + style + "," + text + "\n";
		track.reset(ass_read_memory(library.get(), script.data(), script.size(), nullptr));
	}

	/// Get the role of a style, or an empty string if it has none
	std::string Role(size_t style) {
		if (ass_track_get_event_role(track.get(), style * 2) == ASS_ROLE_TYPESETTING) return "Typesetting";
		return ass_track_get_event_role(track.get(), style * 2 + 1) == ASS_ROLE_DIALOGUE ? "Dialogue" : "";
	}

	bool IsInGroup(size_t style, std::string const& group) {
		ass_track_set_group_hidden(track.get(), group.c_str(), 1);
		bool hidden = ass_track_is_event_hidden(track.get(), style * 2) && ass_track_is_event_hidden(track.get(), style * 2 + 1);
		ass_track_set_group_hidden(track.get(), group.c_str(), 0);
		return hidden;
	}
};

std::string lower(std::string str) {
	for (auto& c : str)
		if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
	return str;
}
}

TEST(lagi_style_header, keys) {
	for (auto property : style_properties)
		EXPECT_TRUE(IsStyleHeaderKey(GetStyleHeaderKey(property)));
	for (auto key : {"Style", "Style ", "Style role", "style Role", "Style Role ", "Role", "Style PrimaryColour", "Style Roles", ""})
		EXPECT_FALSE(IsStyleHeaderKey(key)) << key;
}

TEST(lagi_style_header, valid_values) {
	for (auto value : {"Dialogue", "typesetting", " \tTypesetting "})
		EXPECT_TRUE(IsValidStyleProperty(Role, value)) << value;
	for (auto value : {"", " ", "Default", "Sign", "Dialogue Typesetting", "Typesettin"})
		EXPECT_FALSE(IsValidStyleProperty(Role, value)) << value;
	for (auto value : {"Songs", " My group ", "a,b", "{"})
		EXPECT_TRUE(IsValidStyleProperty(Group, value)) << value;
	for (auto value : {"", " \t", "a=b", "a\\b", "a}", "a\nb"})
		EXPECT_FALSE(IsValidStyleProperty(Group, value)) << value;
	EXPECT_TRUE(IsValidStyleProperty(Colour, " &H8012A034C056& "));
	EXPECT_FALSE(IsValidStyleProperty(Colour, "&H80A0C0&"));
}

TEST(lagi_style_header, same_style) {
	EXPECT_TRUE(IsSameStyle("Sign", "Sign"));
	EXPECT_TRUE(IsSameStyle("Sign", "**Sign"));
	EXPECT_TRUE(IsSameStyle("*default", "DEFAULT"));
	EXPECT_TRUE(IsSameStyle("", "*"));
	EXPECT_FALSE(IsSameStyle("Sign", "sign"));
	EXPECT_FALSE(IsSameStyle("Sign", "* Sign"));
	EXPECT_FALSE(IsSameStyle("Default", "Default2"));
}

TEST(lagi_style_header, add_line) {
	Lines lines;
	EXPECT_TRUE(AddStyleHeader(lines, "Style Role:  Typesetting = Sign "));
	EXPECT_TRUE(AddStyleHeader(lines, "Style Group:"));
	for (auto line : {"Style: Sign,Arial", "Style Other: a=b", "Style Role", "", "Title: Style Role: a"})
		EXPECT_FALSE(AddStyleHeader(lines, line)) << line;
	EXPECT_EQ("Style Role: Typesetting = Sign \nStyle Group: \n", to_string(lines));
}

TEST(lagi_style_header, get) {
	const Lines lines{
		{"Style Role", "Typesetting=Sign,A=B"},
		{"style Role", "Dialogue=Sign"},
		{"Style Role", " typeSETTING \t= *Top , ,default"},
		{"Style Role", "Dialogue=Top"},
		{"Style Role", "Unknown=Top,Sign"},
		{"Style Role", "Top"},
		{"Style Group", "Opening song=Sign"},
	};
	EXPECT_EQ("Typesetting", GetStyleProperty(lines, Role, "Sign"));
	EXPECT_EQ("Typesetting", GetStyleProperty(lines, Role, "A=B"));
	EXPECT_EQ("Dialogue", GetStyleProperty(lines, Role, "Top"));
	EXPECT_EQ("typeSETTING", GetStyleProperty(lines, Role, "Default"));
	EXPECT_EQ("", GetStyleProperty(lines, Role, "sign"));
	EXPECT_EQ("", GetStyleProperty(lines, Role, "B"));
	EXPECT_EQ("Opening song", GetStyleProperty(lines, Group, "Sign"));
	EXPECT_EQ("", GetStyleProperty(lines, Group, "Top"));
	EXPECT_EQ("", GetStyleProperty(lines, Colour, "Sign"));
}

TEST(lagi_style_header, set) {
	Lines lines{{"Title", "Test"}};
	EXPECT_TRUE(SetStyleProperty(lines, Role, "Sign", "Typesetting"));
	EXPECT_TRUE(SetStyleProperty(lines, Role, "Top", "typesetting"));
	EXPECT_TRUE(SetStyleProperty(lines, Group, "Sign", "Songs"));
	EXPECT_TRUE(SetStyleProperty(lines, Role, "A=B", "Dialogue"));
	EXPECT_EQ("Title: Test\nStyle Role: Typesetting=Sign,Top\nStyle Role: Dialogue=A=B\nStyle Group: Songs=Sign\n", to_string(lines));

	// Same value
	EXPECT_FALSE(SetStyleProperty(lines, Role, "Sign", "TYPESETTING"));
	EXPECT_FALSE(SetStyleProperty(lines, Role, "Other", ""));
	// Invalid value
	EXPECT_FALSE(SetStyleProperty(lines, Role, "Sign", "Sign"));
	EXPECT_FALSE(SetStyleProperty(lines, Group, "Sign", "a=b"));

	EXPECT_TRUE(SetStyleProperty(lines, Role, "Sign", "Dialogue"));
	EXPECT_EQ("Title: Test\nStyle Role: Typesetting=Top\nStyle Role: Dialogue=A=B,Sign\nStyle Group: Songs=Sign\n", to_string(lines));
	EXPECT_TRUE(SetStyleProperty(lines, Role, "Top", ""));
	EXPECT_TRUE(SetStyleProperty(lines, Group, "Sign", ""));
	EXPECT_EQ("Title: Test\nStyle Role: Dialogue=A=B,Sign\n", to_string(lines));
}

TEST(lagi_style_header, set_colour) {
	Lines lines{{"Style PrimaryColour16", "8012a034c056=Top"}};
	EXPECT_TRUE(SetStyleProperty(lines, Colour, "Sign", "&H8012A034C056&"));
	EXPECT_TRUE(SetStyleProperty(lines, StyleProperty::BackColour16, "Sign", "&H8012A034C056&"));
	EXPECT_FALSE(SetStyleProperty(lines, Colour, "Top", "&H8012A034C056"));
	EXPECT_EQ("Style PrimaryColour16: 8012a034c056=Top,Sign\nStyle BackColour16: &H8012A034C056&=Sign\n", to_string(lines));
}

TEST(lagi_style_header, remove_outdated_color16) {
	agi::Color const old_color(0x10, 0x20, 0x30), new_color(0x40, 0x50, 0x60);
	auto test_changed = [](const char *old_header, const char *header, agi::Color old_color, agi::Color new_color) {
		Lines const old_lines{{"Style PrimaryColour16", old_header}, {"Style OutlineColour16", "&H30FF20FF10FF&=Sign"}};
		Lines lines{{"Style PrimaryColour16", header}, {"Style Role", "Typesetting=Sign"}, {"Style OutlineColour16", "&H30FF20FF10FF&=Sign"}};
		bool const removed = RemoveOutdatedColor16(old_lines, lines, Colour, "Sign", old_color, new_color);
		bool const has_color = !GetStyleProperty(lines, Colour, "Sign").empty();
		EXPECT_NE("", GetStyleProperty(lines, StyleProperty::OutlineColour16, "Sign"));
		EXPECT_EQ("Typesetting", GetStyleProperty(lines, Role, "Sign"));
		return std::string(removed ? "removed" : "same") + (has_color ? ", has a color" : "");
	};
	auto test = [&](const char *header, agi::Color old_color, agi::Color new_color) {
		return test_changed(header, header, old_color, new_color);
	};

	EXPECT_EQ("removed", test("&H30FF20FF10FF&=Sign", old_color, new_color));
	EXPECT_EQ("same, has a color", test("&H30FF20FF10FF&=Sign", old_color, old_color));
	// Only the transparency
	EXPECT_EQ("same, has a color", test("&H30FF20FF10FF&=Sign", old_color, agi::Color(0x10, 0x20, 0x30, 0x80)));
	// The one with 8 bits can be another color on purpose, for players which only know this one
	EXPECT_EQ("same, has a color", test("&HA000A000A000&=Sign", old_color, old_color));
	EXPECT_EQ("same, has a color", test("&HA000A000A000&=Sign", old_color, agi::Color(0x10, 0x20, 0x30, 0x80)));
	EXPECT_EQ("removed", test("&HA000A000A000&=Sign", old_color, new_color));
	// It already fits the closest color with 8 bits, or the one without the lower ones
	EXPECT_EQ("same, has a color", test("&H60505040403F&=Sign", old_color, new_color));
	EXPECT_EQ("same, has a color", test("&H60505040403F&=Sign", old_color, agi::Color(0x40, 0x50, 0x60, 0x80)));
	EXPECT_EQ("same, has a color", test("&H60FF50FF40FF&=Sign", old_color, agi::Color(0x40, 0x50, 0x60, 0xFF)));
	EXPECT_EQ("removed", test("&H60505040407F&=Sign", old_color, agi::Color(0x41, 0x50, 0x60, 0x80)));
	EXPECT_EQ("same, has a color", test("&H60FF50FF40FF&=Sign", old_color, new_color));
	EXPECT_EQ("same, has a color", test("&H60FF50FF40FF&=Sign", old_color, agi::Color(0x41, 0x51, 0x61)));
	EXPECT_EQ("removed", test("&H60505040407F&=Sign", old_color, agi::Color(0x41, 0x50, 0x60)));
	EXPECT_EQ("same", test("&H30FF20FF10FF&=Other", old_color, new_color));

	// Added or changed as well, so the one with 8 bits can be anything, e.g. a color for SDR
	const char *const other = "&HA000A000A000&=Sign";
	EXPECT_EQ("same, has a color", test_changed("&H30FF20FF10FF&=Sign", other, old_color, new_color));
	EXPECT_EQ("same, has a color", test_changed("&H30FF20FF10FF&=Other", other, old_color, new_color));
	EXPECT_EQ("same, has a color", test_changed("&HA000A000A001&=Sign", other, old_color, new_color));
	EXPECT_EQ("same, has a color", test_changed("&H30FF20FF10FF&=Sign", other, old_color, agi::Color(0x40, 0x50, 0x60, 0x80)));
	// Not if it's written in another way, or if the script removed it
	EXPECT_EQ("removed", test_changed("&Ha000a000a000=Other, Sign", other, old_color, new_color));
	EXPECT_EQ("same", test_changed("&H30FF20FF10FF&=Sign", "&H30FF20FF10FF&=Other", old_color, new_color));

	Lines lines{{"Style PrimaryColour16", "&H30FF20FF10FF&=Other,Sign"}};
	EXPECT_TRUE(RemoveOutdatedColor16(Lines(lines), lines, Colour, "Sign", old_color, new_color));
	EXPECT_EQ("Style PrimaryColour16: &H30FF20FF10FF&=Other\n", to_string(lines));
}

TEST(lagi_style_header, has_color16) {
	EXPECT_FALSE(HasColor16(Lines{}));
	EXPECT_FALSE(HasColor16(Lines{{"Title", "Style PrimaryColour16"}, {"Style Role", "Typesetting=Sign"}, {"Style Group", "Songs=Sign"}}));
	for (auto key : {"Style PrimaryColour16", "Style SecondaryColour16", "Style OutlineColour16", "Style BackColour16"})
		EXPECT_TRUE(HasColor16(Lines{{"Title", ""}, {key, "&H30FF20FF10FF&=Sign"}})) << key;
}

TEST(lagi_style_header, formatting_is_kept) {
	const std::string untouched =
		"Style Role:  Dialogue  =  Other , ,*Default \n"
		"Style Role: Typo=Sign\n"
		"Style Role: Sign\n"
		"Style Other: Typesetting=Sign\n"
		"Style Group: Empty=\n";
	Lines lines{
		{"Style Role", " Dialogue  =  Other , ,*Default "},
		{"Style Role", "Typo=Sign"},
		{"Style Role", "Sign"},
		{"Style Other", "Typesetting=Sign"},
		{"Style Group", "Empty="},
		{"Style Role", " typesetting = *Sign , Top ,, Sign Small,Sign"},
	};
	EXPECT_TRUE(SetStyleProperty(lines, Role, "Top", ""));
	EXPECT_EQ(untouched + "Style Role:  typesetting = *Sign ,, Sign Small,Sign\n", to_string(lines));
	EXPECT_TRUE(RenameStyleProperties(lines, "Sign Small", "Small"));
	EXPECT_EQ(untouched + "Style Role:  typesetting = *Sign ,, Small,Sign\n", to_string(lines));
	EXPECT_TRUE(RemoveStyleProperties(lines, "Sign"));
	EXPECT_EQ(untouched + "Style Role:  typesetting =, Small\n", to_string(lines));
	EXPECT_TRUE(RemoveStyleProperties(lines, "Small"));
	EXPECT_EQ(untouched, to_string(lines));
	EXPECT_FALSE(RemoveStyleProperties(lines, "Sign"));
	EXPECT_EQ(untouched, to_string(lines));
}

TEST(lagi_style_header, remove_first) {
	Lines lines{{"Style Role", "Typesetting=Sign, Top,\tOther"}};
	EXPECT_TRUE(RemoveStyleProperties(lines, "Sign"));
	EXPECT_EQ("Style Role: Typesetting=Top,\tOther\n", to_string(lines));
	EXPECT_TRUE(RemoveStyleProperties(lines, "Top"));
	EXPECT_EQ("Style Role: Typesetting=Other\n", to_string(lines));
}

TEST(lagi_style_header, duplicates) {
	const Lines lines{
		{"Style Role", "Typesetting=Sign,Top"},
		{"Style Role", "Dialogue=Top,Sign"},
		{"Style Role", "Typesetting=Sign,Sign"},
	};
	// Only those of the changed style are removed
	Lines changed = lines;
	EXPECT_TRUE(SetStyleProperty(changed, Role, "Sign", "Dialogue"));
	EXPECT_EQ("Style Role: Typesetting=Top\nStyle Role: Dialogue=Top,Sign\n", to_string(changed));
	changed = lines;
	EXPECT_TRUE(RemoveStyleProperties(changed, "Sign"));
	EXPECT_EQ("Style Role: Typesetting=Top\nStyle Role: Dialogue=Top\n", to_string(changed));
	changed = lines;
	EXPECT_FALSE(SetStyleProperty(changed, Role, "Sign", "Typesetting"));
	EXPECT_EQ(to_string(lines), to_string(changed));
}

TEST(lagi_style_header, rename) {
	Lines lines{
		{"Style Role", "Typesetting=Sign,New"},
		{"Style Group", "Logos=New"},
		{"Style PrimaryColour16", "&H8012A034C056&=Sign"},
	};
	EXPECT_FALSE(RenameStyleProperties(lines, "Sign", "*Sign"));
	EXPECT_FALSE(RenameStyleProperties(lines, "Missing", "Missing2"));
	// Leftovers with the new name aren't used for the renamed style
	EXPECT_TRUE(RenameStyleProperties(lines, "Sign", "New"));
	EXPECT_EQ("Style Role: Typesetting=New\nStyle PrimaryColour16: &H8012A034C056&=New\n", to_string(lines));
}

TEST(lagi_style_header, copy) {
	const Lines source{
		{"Style Role", "Typesetting=Sign"},
		{"Style OutlineColour16", "&H8012A034C056&=Sign"},
	};
	Lines target{
		{"Style Role", "Dialogue=Copy,Other"},
		{"Style Group", "Songs=Copy"},
	};
	EXPECT_TRUE(CopyStyleProperties(source, "Sign", target, "Copy"));
	EXPECT_EQ("Style Role: Dialogue=Other\nStyle Role: Typesetting=Copy\nStyle OutlineColour16: &H8012A034C056&=Copy\n", to_string(target));
	EXPECT_FALSE(CopyStyleProperties(source, "Sign", target, "Copy"));

	// Within the same list
	EXPECT_TRUE(CopyStyleProperties(target, "Copy", target, "Copy 2"));
	EXPECT_EQ("Style Role: Dialogue=Other\nStyle Role: Typesetting=Copy,Copy 2\nStyle OutlineColour16: &H8012A034C056&=Copy,Copy 2\n", to_string(target));
}

TEST(lagi_style_header, markers) {
	const std::vector<std::pair<std::string, size_t>> tests{
		{"", 0}, {"Text", 0}, {"{ts}", 4}, {"{ts}Text", 4}, {"{dialogue}Text", 10}, {"{group:Songs}Text", 13},
		{"{ts}{group:Logos}{\\pos(1,2)}", 17}, {"{group: My group }{dialogue}{ts}{ts}", 36}, {"{group:a,b}", 11},
		// Anything else ends them
		{"{\\b1}{ts}", 0}, {" {ts}", 0}, {"{TS}", 0}, {"{ts }", 0}, {"{ts\\b1}", 0}, {"{ts", 0}, {"{group:Songs", 0},
		{"{group:}{ts}", 0}, {"{group: }{ts}", 0}, {"{group:a=b}{ts}", 0}, {"{group:a\\b}", 0}, {"{ts}{comment}{dialogue}", 4},
		{"{ts}Text{dialogue}", 4}, {"{ts}{}{dialogue}", 4},
	};
	for (auto const& [text, length] : tests)
		EXPECT_EQ(length, GetMarkersLength(text)) << text;
}

/// A tag after the markers must not change role and group, and there must be no
/// markers after them
TEST(lagi_style_header, markers_same_as_libass) {
	const std::vector<std::string> parts{"{ts}", "{ts}", "{dialogue}", "{dialogue}", "{group:Songs}", "{group: logos }", "{group:Other}",
		"{group:}", "{group:a=b}", "{TS}", "{ts }", "{}", "{comment}", "{\\b1}", "Text", " ", "{"};
	const std::vector<std::string> groups{"Songs", "Logos", "Other", "Signs", "Dialogue"};
	ASS_Library *library = ass_library_init();
	ass_set_message_cb(library, [](int, const char *, va_list, void *) { }, nullptr);

	auto read = [&](std::string const& text) {
		std::string script = "[Script Info]\n[V4+ Styles]\nFormat: Name\nStyle: Default\n[Events]\nFormat: Start, End, Style, Text\n"
			"Dialogue: 0:00:00.00,0:00:01.00,Default," + text + "\n";
		ASS_Track *track = ass_read_memory(library, script.data(), script.size(), nullptr);
		std::string result = ass_track_get_event_role(track, 0) == ASS_ROLE_TYPESETTING ? "T" : "D";
		for (auto const& group : groups) {
			ass_track_set_group_hidden(track, group.c_str(), 1);
			if (ass_track_is_event_hidden(track, 0)) result += "/" + group;
			ass_track_set_group_hidden(track, group.c_str(), 0);
		}
		ass_free_track(track);
		return result;
	};

	std::mt19937 random(2);
	for (int i = 0; i < 3000; ++i) {
		std::string text;
		for (int j = random() % 5; j >= 0; --j)
			text += parts[random() % parts.size()];
		const size_t length = GetMarkersLength(text);
		ASSERT_EQ(read(text + "x"), read(text.substr(0, length) + "{\\b1}" + text.substr(length) + "x")) << text;
		ASSERT_EQ("D/Dialogue", read(text.substr(length) + "x")) << text;
	}
	ass_library_done(library);
}

TEST(lagi_style_header, spaces_around_values) {
	Lines lines;
	EXPECT_TRUE(SetStyleProperty(lines, Colour, "Sign", " \t&H90008000A000& "));
	EXPECT_EQ("Style PrimaryColour16: &H90008000A000&=Sign\n", to_string(lines));
	EXPECT_FALSE(SetStyleProperty(lines, Colour, "Sign", "&H90008000A000& "));
	EXPECT_TRUE(SetStyleProperty(lines, Role, "Sign", " Typesetting"));
	EXPECT_TRUE(SetStyleProperty(lines, Group, "Sign", "My group "));
	EXPECT_EQ("Style PrimaryColour16: &H90008000A000&=Sign\nStyle Role: Typesetting=Sign\nStyle Group: My group=Sign\n", to_string(lines));

	// Only spaces are the same as nothing
	for (auto property : {Colour, Role, Group}) {
		EXPECT_TRUE(SetStyleProperty(lines, property, "Sign", " \t "));
		EXPECT_FALSE(SetStyleProperty(lines, property, "Sign", " "));
	}
	EXPECT_EQ("", to_string(lines));
}

TEST(lagi_style_header, get_and_set_marker) {
	struct Test { std::string text; StyleProperty property; std::string value, result; };
	for (auto const& [text, property, value, result] : std::vector<Test>{
		{"Text", Role, "Typesetting", "{ts}Text"},
		{"Text", Role, "dialogue", "{dialogue}Text"},
		{"Text", Group, " Songs ", "{group:Songs}Text"},
		{"", Role, "Typesetting", "{ts}"},
		{"{\\pos(1,2)}Text", Role, "Dialogue", "{dialogue}{\\pos(1,2)}Text"},
		{"{ts}Text", Role, "Dialogue", "{dialogue}Text"},
		{"{ts}Text", Role, "", "Text"},
		// The role comes first, but nothing is moved
		{"{group:A}Text", Role, "Typesetting", "{ts}{group:A}Text"},
		{"{group:A}{ts}Text", Role, "Dialogue", "{group:A}{dialogue}Text"},
		{"{group:A}{ts}Text", Group, "B", "{group:B}{ts}Text"},
		{"{ts}Text", Group, "B", "{ts}{group:B}Text"},
		// Others would be used if only the first one was removed
		{"{ts}{dialogue}{group:A}{ts}Text", Role, "", "{group:A}Text"},
		{"{ts}{dialogue}{group:A}{ts}Text", Role, "Dialogue", "{dialogue}{group:A}Text"},
		{"{group:A}{ts}{group:B}Text", Group, "", "{ts}Text"},
		// The same value or an invalid one doesn't change anything
		{"{ts}{dialogue}Text", Role, "typesetting", "{ts}{dialogue}Text"},
		{"{group: songs }Text", Group, "songs", "{group: songs }Text"},
		{"{group: songs }Text", Group, "Songs", "{group:Songs}Text"},
		{"Text", Role, "Sign", "Text"},
		{"Text", Group, "a}", "Text"},
		{"Text", Group, "a=b", "Text"},
		// Only markers at the start count
		{"{\\b1}{ts}Text", Role, "", "{\\b1}{ts}Text"},
		{"{TS}Text", Role, "Typesetting", "{ts}{TS}Text"},
	}) {
		auto const changed = SetMarker(text, property, value);
		EXPECT_EQ(result, changed) << text;
		EXPECT_EQ(changed, SetMarker(changed, property, value)) << text;
	}

	EXPECT_EQ("Typesetting", GetMarker("{group: A b }{ts}{dialogue}", Role));
	EXPECT_EQ("Dialogue", GetMarker("{dialogue}", Role));
	EXPECT_EQ("A b", GetMarker("{group: A b }{group:B}", Group));
	EXPECT_EQ("", GetMarker("{group:A}", Role));
	EXPECT_EQ("", GetMarker("{b}{group:A}", Group));
	EXPECT_EQ("", GetMarker("", Group));
}

TEST(lagi_style_header, set_marker_same_as_libass) {
	const std::vector<std::string> parts{"{ts}", "{dialogue}", "{group:Songs}", "{group: logos }", "{group:}", "{ts }", "{}", "{\\b1}", "Text", " "};
	const std::vector<std::string> values{"Dialogue", "Typesetting", "", "Songs", "Logos", "Other"};
	ASS_Library *library = ass_library_init();
	ass_set_message_cb(library, [](int, const char *, va_list, void *) { }, nullptr);

	/// Role and group, or empty strings if the automatic ones are used
	auto read = [&](std::string const& text) {
		std::pair<std::string, std::string> result;
		for (auto role : {"Dialogue", "Typesetting"}) {
			std::string script = "[Script Info]\nStyle Group: None=Default\nStyle Role: " + std::string(role) +
				"=Default\n[V4+ Styles]\nFormat: Name\nStyle: Default\n[Events]\nFormat: Start, End, Style, Text\n"
				"Dialogue: 0:00:00.00,0:00:01.00,Default," + text + "\n";
			ASS_Track *track = ass_read_memory(library, script.data(), script.size(), nullptr);
			std::string const found = ass_track_get_event_role(track, 0) == ASS_ROLE_TYPESETTING ? "Typesetting" : "Dialogue";
			if (found != role) result.first = found;
			for (auto group : {"Songs", "Logos", "Other", "Dialogue"}) {
				ass_track_set_group_hidden(track, group, 1);
				if (ass_track_is_event_hidden(track, 0)) result.second = group;
				ass_track_set_group_hidden(track, group, 0);
			}
			ass_free_track(track);
		}
		return result;
	};

	std::mt19937 random(3);
	for (int i = 0; i < 3000; ++i) {
		std::string text;
		for (int j = random() % 5; j > 0; --j)
			text += parts[random() % parts.size()];
		text += "x";
		bool const is_role = random() % 2;
		std::string const value = values[is_role ? random() % 3 : 2 + random() % 4];

		auto const old = read(text);
		ASSERT_EQ(lower(old.first), lower(std::string(GetMarker(text, Role)))) << text;
		ASSERT_EQ(lower(old.second), lower(std::string(GetMarker(text, Group)))) << text;

		auto const changed = SetMarker(text, is_role ? Role : Group, value);
		auto const now = read(changed);
		ASSERT_EQ(is_role ? value : old.first, now.first) << text << " -> " << changed;
		ASSERT_EQ(is_role ? old.second : value, now.second) << text << " -> " << changed;
		ASSERT_EQ(text.substr(GetMarkersLength(text)), changed.substr(GetMarkersLength(changed))) << text;
	}
	ass_library_done(library);
}

/// Random headers have to mean the same for libass, also after changing them
TEST(lagi_style_header, same_as_libass) {
	const std::vector<std::string> styles{"Default", "Sign", "A=B", "sign", "Sign Small", "=", "Ünï"};
	const std::vector<std::string> names{"Default", "*default", "DEFAULT", "Sign", "**Sign", "* Sign", "A=B", "sign", "Sign Small",
		"=", "Ünï", "Missing", "", " "};
	const std::vector<std::string> roles{"Dialogue", "Typesetting", "typesetting", "DIALOGUE", "Sign", ""};
	const std::vector<std::string> groups{"Songs", "songs", "Logos", "My group", "a\\b", "a}", ""};
	const std::vector<std::string> spaces{"", "", "", " ", "\t", " \t "};

	std::mt19937 random(1);
	auto pick = [&](std::vector<std::string> const& list) { return list[random() % list.size()]; };
	LibassTrack libass;

	for (int i = 0; i < 3000; ++i) {
		Lines lines;
		for (int j = random() % 6; j >= 0; --j) {
			bool is_role = random() % 2;
			std::string value = pick(spaces) + pick(is_role ? roles : groups) + pick(spaces) + (random() % 12 ? "=" : "");
			for (int k = random() % 4; k >= 0; --k)
				value += pick(spaces) + pick(names) + pick(spaces) + (k ? "," : "");
			// Aegisub also removes spaces at the start when reading a file
			value.erase(0, value.find_first_not_of(" \t"));
			lines.emplace_back(is_role ? "Style Role" : "Style Group", value);
		}

		auto check = [&] {
			libass.Read(lines, styles);
			for (size_t style = 0; style < styles.size(); ++style) {
				ASSERT_EQ(lower(libass.Role(style)), lower(GetStyleProperty(lines, Role, styles[style])))
					<< styles[style] << "\n" << to_string(lines);
				auto group = GetStyleProperty(lines, Group, styles[style]);
				for (auto name : {"Songs", "Logos", "My group"})
					ASSERT_EQ(lower(name) == lower(group), libass.IsInGroup(style, name)) << styles[style] << "\n" << to_string(lines);
			}
		};
		ASSERT_NO_FATAL_FAILURE(check());

		for (int j = 0; j < 4; ++j) {
			std::map<std::string, std::string> expected;
			for (auto const& style : styles)
				for (auto property : {Role, Group})
					expected[style + (property == Role ? "/r" : "/g")] = GetStyleProperty(lines, property, style);

			auto const& style = styles[random() % styles.size()];
			switch (random() % 3) {
				case 0: {
					auto role = roles[random() % 4];
					SetStyleProperty(lines, Role, style, role);
					if (lower(expected[style + "/r"]) != lower(role)) expected[style + "/r"] = role;
					break;
				}
				case 1:
					RemoveStyleProperties(lines, style);
					expected[style + "/r"] = expected[style + "/g"] = "";
					break;
				default: {
					auto const& to = styles[random() % styles.size()];
					CopyStyleProperties(lines, style, lines, to);
					if (lower(expected[to + "/r"]) != lower(expected[style + "/r"])) expected[to + "/r"] = expected[style + "/r"];
					expected[to + "/g"] = expected[style + "/g"];
				}
			}
			for (auto const& style : styles)
				for (auto property : {Role, Group})
					ASSERT_EQ(lower(expected[style + (property == Role ? "/r" : "/g")]), lower(GetStyleProperty(lines, property, style)))
						<< style << "\n" << to_string(lines);
			ASSERT_NO_FATAL_FAILURE(check());
		}
	}
}

TEST(lagi_style_header, edge_cases) {
	// Non-marker properties (e.g. PrimaryColour16) must be ignored by GetMarker/SetMarker
	EXPECT_EQ("", GetMarker("{ts}Text", Colour));
	EXPECT_EQ("{ts}Text", SetMarker("{ts}Text", Colour, "&H8012A034C056&"));

	// Trailing comma + space in an existing Style header must not produce a double comma
	Lines lines{{"Style Role", "Typesetting=Sign, "}};
	EXPECT_TRUE(SetStyleProperty(lines, Role, "Top", "Typesetting"));
	EXPECT_EQ("Style Role: Typesetting=Sign, Top\n", to_string(lines));

	// std::list compatibility (non-random-access iterator)
	std::list<Line> list_lines{{"Style Role", "Typesetting=Sign"}, {"Title", "Test"}};
	EXPECT_TRUE(SetStyleProperty(list_lines, Role, "Top", "Dialogue"));
	EXPECT_EQ("Dialogue", GetStyleProperty(list_lines, Role, "Top"));
	EXPECT_EQ("Typesetting", GetStyleProperty(list_lines, Role, "Sign"));
}
