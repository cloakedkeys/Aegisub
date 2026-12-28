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

#include <main.h>

#include <ass_karaoke.h>
#include <tag_insertion.h>

#include <libaegisub/ass/karaoke.h>

namespace {
/// Cursor position of | in the text, which is removed
int find_cursor(std::string &text) {
	int pos = text.find('|');
	text.erase(pos, 1);
	return pos;
}

/// Set a tag at the cursor
std::string set_tag(std::string text, std::string const& tag, std::string const& value) {
	int pos = find_cursor(text);
	AssDialogue line;
	line.Text = text;
	parsed_line parsed(&line);
	int shift = parsed.set_tag(tag, value, normalize_pos(text, pos), pos);
	EXPECT_EQ(line.Text.get().size(), text.size() + shift) << text;
	return line.Text;
}

std::string set_color(std::string text, int channel, std::optional<agi::Color16> color16 = std::nullopt) {
	int pos = find_cursor(text);
	AssDialogue line;
	line.Text = text;
	parsed_line parsed(&line);
	int shift = parsed.set_color(channel, agi::Color(0x33, 0x22, 0x11), color16, normalize_pos(text, pos), pos);
	EXPECT_EQ(line.Text.get().size(), text.size() + shift) << text;

	// Changing it again must not add anything
	std::string result = line.Text;
	parsed.set_color(channel, agi::Color(0x33, 0x22, 0x11), color16, normalize_pos(text, pos), pos);
	EXPECT_EQ(result, line.Text.get());
	return result;
}

std::string at_start(std::string const& text, std::string const& tag, std::string const& value) {
	AssDialogue line;
	line.Text = text;
	set_tag_at_start(line, tag, value);
	return line.Text;
}

const agi::Color16 color16(0x3333, 0x2222, 0x1111);
#define C "&H112233&"
#define C16 "&H111122223333&"
}

TEST(aegisub_tags, set_tag) {
	EXPECT_EQ("{\\b1}Text", set_tag("|Text", "\\b", "1"));
	EXPECT_EQ("Te{\\b1}xt", set_tag("Te|xt", "\\b", "1"));
	EXPECT_EQ("{\\i1\\b1}Text", set_tag("{|\\i1}Text", "\\b", "1"));
	EXPECT_EQ("{\\b1\\i1}Text", set_tag("|{\\b0\\i1\\b0}Text", "\\b", "1"));
	EXPECT_EQ("{\\b1}{comment}Text", set_tag("{comment}|Text", "\\b", "1"));
	EXPECT_EQ("{\\b1}", set_tag("|", "\\b", "1"));
	// \alpha sets all four channels, so a later \1a must be placed after \alpha instead of being shadowed
	EXPECT_EQ("{\\1a&H10&\\alpha&H40&\\1a&H80&}Text", set_tag("|{\\1a&H10&\\alpha&H40&}Text", "\\1a", "&H80&"));
	// \c alias and whitespace inside tag must still report exact shift
	EXPECT_EQ("{\\c&H112233&}Text", set_tag("|{\\c &H0000FF& }Text", "\\1c", "&H112233&"));
}

// \r resets everything before it
TEST(aegisub_tags, set_tag_after_reset) {
	EXPECT_EQ("{\\b0\\r\\b1}Text", set_tag("|{\\b0\\r}Text", "\\b", "1"));
	EXPECT_EQ("{\\b0\\r\\b1}Text", set_tag("|{\\b0\\r\\b0}Text", "\\b", "1"));
	EXPECT_EQ("{\\b1\\rSign\\b1\\i1}Text", set_tag("|{\\b1\\rSign\\b0\\i1\\b0}Text", "\\b", "1"));
	EXPECT_EQ("{\\r\\fs20\\r\\fs30}Text", set_tag("|{\\r\\fs20\\r}Text", "\\fs", "30"));
}

TEST(aegisub_tags, get_value_after_reset) {
	auto get = [](std::string const& text) {
		AssDialogue line;
		line.Text = text;
		parsed_line parsed(&line);
		return parsed.get_value(parsed.blocks.size() - 1, -1, "\\b");
	};
	EXPECT_EQ(-1, get("Text"));
	EXPECT_EQ(1, get("{\\b1}Text"));
	EXPECT_EQ(1, get("{\\b0}Te{\\i1\\b1}xt"));
	EXPECT_EQ(-1, get("{\\b1\\r}Text"));
	EXPECT_EQ(-1, get("{\\b1}Te{\\rSign}xt"));
	EXPECT_EQ(0, get("{\\b1\\r\\b0}Text"));
}

TEST(aegisub_tags, markers_stay_in_front) {
	for (std::string markers : {"{ts}", "{dialogue}", "{group:Songs}", "{ts}{group:My group}", "{group:a,b}{dialogue}{ts}"}) {
		EXPECT_EQ(markers + "{\\b1}Text", set_tag("|" + markers + "Text", "\\b", "1"));
		EXPECT_EQ(markers + "{\\b1}Text", set_tag(markers + "|Text", "\\b", "1"));
		EXPECT_EQ(markers + "{\\b1}Text", set_tag("{|" + markers.substr(1) + "Text", "\\b", "1"));
		EXPECT_EQ(markers + "{\\b1}", set_tag("|" + markers, "\\b", "1"));
		EXPECT_EQ(markers + "{\\b1}{comment}Text", set_tag("|" + markers + "{comment}Text", "\\b", "1"));
		EXPECT_EQ(markers + "{\\i1\\b1}Text", set_tag("|" + markers + "{\\i1}Text", "\\b", "1"));
		EXPECT_EQ(markers + "Te{\\b1}xt", set_tag(markers + "Te|xt", "\\b", "1"));

		EXPECT_EQ(markers + "{\\pos(1,2)}Text", at_start(markers + "Text", "\\pos", "(1,2)"));
		EXPECT_EQ(markers + "{\\pos(1,2)}", at_start(markers, "\\pos", "(1,2)"));
		EXPECT_EQ(markers + "{\\pos(1,2)}Text", at_start(markers + "{\\pos(3,4)}Text", "\\pos", "(1,2)"));
		EXPECT_EQ(markers + "{\\pos(1,2)}{comment}Text", at_start(markers + "{comment}Text", "\\pos", "(1,2)"));
		EXPECT_EQ(markers + "{\\pos(1,2)}Text{ts}", at_start(markers + "Text{ts}", "\\pos", "(1,2)"));
	}
	// Not at the start, so it's only a comment
	EXPECT_EQ("{\\b1}{comment}{ts}Text", set_tag("|{comment}{ts}Text", "\\b", "1"));
	EXPECT_EQ("{\\pos(1,2)}{TS}Text", at_start("{TS}Text", "\\pos", "(1,2)"));
}

TEST(aegisub_tags, at_start) {
	EXPECT_EQ("{\\pos(1,2)}Text", at_start("Text", "\\pos", "(1,2)"));
	EXPECT_EQ("{\\pos(1,2)}", at_start("", "\\pos", "(1,2)"));
	EXPECT_EQ("{\\b1\\pos(1,2)}Text", at_start("{\\move(1,2,3,4)\\b1\\pos(5,6)}Text", "\\pos", "(1,2)"));
	EXPECT_EQ("{\\clip(1,2,3,4)}Text", at_start("{\\iclip(m 0 0 l 1 1)}Text", "\\clip", "(1,2,3,4)"));
}

// A tag after \t() would end the animation
TEST(aegisub_tags, animations_are_kept) {
	EXPECT_EQ("{\\c" C "\\t(0,500,\\1c&HFF&)}Text", set_color("|{\\t(0,500,\\1c&HFF&)}Text", 1));
	EXPECT_EQ("{\\c" C "\\t(0,500,\\1hc" C16 ")}Text", set_color("|{\\t(0,500,\\1hc" C16 ")}Text", 1));
	EXPECT_EQ("{\\1c" C "\\1hc" C16 "\\t(0,500,\\c&HFF&)\\fs20}Text", set_color("|{\\t(0,500,\\c&HFF&)\\fs20}Text", 1, color16));
	EXPECT_EQ("{\\r\\3c" C "\\t(\\3c&HFF&)\\t(\\3c&HFF00&)}Text", set_color("|{\\r\\t(\\3c&HFF&)\\t(\\3c&HFF00&)}Text", 3));
	EXPECT_EQ("{\\t(\\3c&HFF&)\\c" C "}Text", set_color("|{\\t(\\3c&HFF&)}Text", 1));
	EXPECT_EQ("{\\t(\\1c&HFF&)\\r\\c" C "}Text", set_color("|{\\t(\\1c&HFF&)\\r}Text", 1));

	EXPECT_EQ("{\\frz45\\t(0,500,\\frz360)}Text", at_start("{\\fr10\\t(0,500,\\frz360)}Text", "\\frz", "45"));
	const std::vector<std::vector<std::string>> same{{"\\bord", "\\xbord"}, {"\\bord", "\\ybord"}, {"\\shad", "\\xshad"},
		{"\\shad", "\\yshad"}, {"\\alpha", "\\1a"}, {"\\alpha", "\\4a"}, {"\\fs", "\\fs+"}, {"\\fr", "\\frz"}};
	for (auto const& names : same) {
		for (int i = 0; i < 2; ++i)
			EXPECT_EQ("{" + names[i] + "2\\t(" + names[1 - i] + "5)}Text", at_start("{\\t(" + names[1 - i] + "5)}Text", names[i], "2"));
	}
	EXPECT_EQ("{\\t(\\xbord5)\\ybord2}Text", at_start("{\\t(\\xbord5)}Text", "\\ybord", "2"));
}

TEST(aegisub_tags, set_color) {
	EXPECT_EQ("{\\c" C "}Text", set_color("|Text", 1));
	EXPECT_EQ("{\\c" C "}Text", set_color("|{\\c&HFF&}Text", 1));
	EXPECT_EQ("{\\1c" C "}Text", set_color("|{\\1c&HFF&}Text", 1));
	EXPECT_EQ("{\\c" C "\\b1}Text", set_color("|{\\c&HFF&\\1c&HFF&\\b1\\c}Text", 1));

	for (int channel = 1; channel <= 4; ++channel) {
		const std::string tag = "\\" + std::to_string(channel) + "c", tag16 = "\\" + std::to_string(channel) + "hc";
		const std::string other = "\\" + std::to_string(channel % 4 + 1) + "hc" C16;
		const std::string without = (channel == 1 ? "\\c" : tag) + C;
		const std::string pair = tag + C + tag16 + C16;

		// An old color with 16 bits would win, or reset the new one
		EXPECT_EQ("{" + without + "}Text", set_color("|Text", channel));
		EXPECT_EQ("{" + tag + C "}Text", set_color("|{" + tag + "&HFF&" + tag16 + "&HFFFF&}Text", channel));
		EXPECT_EQ("{" + tag + C "}Text", set_color("|{" + tag + "&HFF&" + tag16 + "}Text", channel));
		EXPECT_EQ("{" + tag + C "}Text", set_color("|{" + tag + "}Text", channel));
		EXPECT_EQ("{" + without + other + "}Text", set_color("|{" + tag16 + C16 + other + "}Text", channel));

		EXPECT_EQ("{" + pair + "}Text", set_color("|Text", channel, color16));
		EXPECT_EQ("{ts}{" + pair + "}Text", set_color("|{ts}Text", channel, color16));
		EXPECT_EQ("{\\b1" + pair + "}Text", set_color("|{\\b1}Text", channel, color16));
		EXPECT_EQ("{" + pair + "\\b1}Text", set_color("|{" + tag + "&HFF&\\b1" + tag16 + "}Text", channel, color16));
		EXPECT_EQ("{" + pair + other + "}Text", set_color("|{" + tag16 + "&H0&" + tag + other + "}Text", channel, color16));
		// The one in \t() stays
		EXPECT_EQ("{" + pair + "\\t(" + tag + "&HFF&" + tag16 + C16 ")}Text", set_color("|{" + tag + "\\t(" + tag + "&HFF&" + tag16 + C16 ")}Text", channel, color16));
	}
	EXPECT_EQ("{\\c" C "\\1hc" C16 "}Text", set_color("|{\\c&HFF&}Text", 1, color16));
}

TEST(aegisub_tags, set_color_after_reset) {
	// \r resets everything, so what counts is only after it
	EXPECT_EQ("{\\c&H0000FF&\\r\\1c" C "}Text", set_color("|{\\c&H0000FF&\\r\\1c&H00FF00&}Text", 1));
	EXPECT_EQ("{\\c&H0000FF&\\r\\c" C "}Text", set_color("|{\\c&H0000FF&\\r}Text", 1));
	EXPECT_EQ("{\\c&H0000FF&\\rSign\\b1\\c" C "}Text", set_color("|{\\c&H0000FF&\\rSign\\b1}Text", 1));
	EXPECT_EQ("{\\r\\c&H0000FF&\\r\\1c" C "\\1hc" C16 "}Text", set_color("|{\\r\\c&H0000FF&\\r\\1hc}Text", 1, color16));
	EXPECT_EQ("{\\3hc" C16 "\\r\\3c" C "\\3hc" C16 "}Text", set_color("|{\\3hc" C16 "\\r\\3c&HFF&}Text", 3, color16));
	EXPECT_EQ("{\\c&HFF&\\r\\c" C "\\t(\\1c&HFF00&)}Text", set_color("|{\\c&HFF&\\r\\t(\\1c&HFF00&)}Text", 1));
}

TEST(aegisub_tags, get_color) {
	// Color, whether it has 16 bits, and the style
	auto get = [&](std::string const& text, int channel = 1) {
		AssDialogue line;
		line.Text = text;
		parsed_line parsed(&line);
		int blockn = parsed.blocks.size() - 1;
		auto tag = parsed.get_color(blockn, channel);
		return (tag ? tag->color.GetHexFormatted() + (tag->is_color16 ? " 16" : " 8") : "none") + " " + parsed.get_style(blockn);
	};
	EXPECT_EQ("none Default", get("Text"));
	EXPECT_EQ("#FF0000 8 Default", get("{\\c&H0000FF&}Text"));
	EXPECT_EQ("none Default", get("{\\c&H0000FF&}Text", 2));
	EXPECT_EQ("#332211 16 Default", get("{\\c&H0000FF&\\1hc" C16 "}Text"));
	EXPECT_EQ("#332211 16 Default", get("{\\4hc" C16 "}Te{\\b1}xt", 4));
	// The last one wins
	EXPECT_EQ("#FF0000 8 Default", get("{\\1hc" C16 "\\1c&H0000FF&}Text"));
	EXPECT_EQ("#FF0000 8 Default", get("{\\1hc" C16 "}Te{\\c&H0000FF&}xt"));
	// Color of the style
	EXPECT_EQ("none Default", get("{\\1hc" C16 "\\c}Text"));
	EXPECT_EQ("none Default", get("{\\c&H0000FF&\\1hc}Text"));
	EXPECT_EQ("none Default", get("{\\c&H0000FF&\\r}Text"));
	EXPECT_EQ("none Default", get("{\\rSign\\c&H0000FF&\\r}Text"));
	EXPECT_EQ("none Sign", get("{\\c&H0000FF&\\rSign}Text"));
	EXPECT_EQ("none Sign", get("{\\rSign\\1hc" C16 "\\1c}Te{\\b1}xt"));
	EXPECT_EQ("#FF0000 8 Sign", get("{\\rSign\\c&H0000FF&}Text"));
	// Ignored
	EXPECT_EQ("#FF0000 8 Default", get("{\\c&H0000FF&\\1hc&HFF&}Text"));
}

TEST(aegisub_tags, unknown_text_is_kept) {
	for (auto text : {"{\\1c&H80A0C0&\\1hc&H8012A034C056&}Text", "{\\t(0,500,\\1c&H80A0C0&\\1hc&H8012A034C056&)}", "{\\4hc}", "{\\1hcabc}", "{ts}{\\2hc}{x}"}) {
		AssDialogue line;
		line.Text = std::string(text);
		auto blocks = line.ParseTags();
		line.UpdateText(blocks);
		EXPECT_EQ(text, line.Text.get());
	}
}

// With several selected lines, the position is the one of the active line
TEST(aegisub_tags, other_line) {
	struct {
		std::string active, other, expected;
	} tests[] = {
		{"Hel|lo world", "{\\pos(100,200)}Hello world", "{\\pos(100,200)}Hel{\\b1}lo world"},
		{"{\\pos(100,200)}Hel|lo world", "Hello world", "Hel{\\b1}lo world"},
		{"{\\pos(100,200)}Hel|lo world", "Hi", "Hi{\\b1}"},
		{"Hel|lo", "", "{\\b1}"},
		{"Hello wo|rld", "Hi{\\i1}", "Hi{\\i1\\b1}"},
		{"Hello wo|rld", "Hi{comment}", "Hi{\\b1}{comment}"},
		{"Hello wo|rld", "{\\i1", "{\\b1}{\\i1"},
		{"He|llo", "{ts}Hello", "{ts}He{\\b1}llo"},
		{"|Hello", "{ts}Hello", "{ts}{\\b1}Hello"},
		{"{ts}|Hello", "Hello", "{\\b1}Hello"},
		{"Hell|o", "\u3053\u3093\u306b\u3061", "\u3053{\\b1}\u3093\u306b\u3061"},
	};
	for (auto& test : tests) {
		int pos = find_cursor(test.active);
		int norm_pos = normalize_pos(test.active, pos);
		move_pos_to_line(test.other, pos, norm_pos);
		AssDialogue line;
		line.Text = test.other;
		// Twice, as the color picker does while the mouse is moved
		parsed_line parsed(&line);
		parsed.set_tag("\\b", "0", norm_pos, pos);
		parsed.set_tag("\\b", "1", norm_pos, pos);
		EXPECT_EQ(test.expected, line.Text.get());
	}
}

TEST(aegisub_tags, karaoke) {
	for (std::string text : {
		"{\\k50}Ka{\\k20}ra",
		"{ts}{\\k50}Ka{\\k20}ra",
		"{group:Songs}{dialogue}{\\k50}Ka{\\k20}ra",
		"{group:Songs}{\\k50}{\\pos(1,2)}Ka{\\k20}{ts}ra",
		// This isn't a marker, and must not become one
		"{\\k50}{ts}Ka{\\k20}ra",
	}) {
		AssDialogue line;
		line.Text = text;
		agi::ass::Karaoke karaoke;
		SetKaraokeLine(karaoke, &line, false, false);
		EXPECT_EQ(text, karaoke.GetText());
		karaoke.AddSplit(0, 1);
		EXPECT_EQ(text.find("{\\k"), karaoke.GetText().find("{\\k")) << karaoke.GetText();
	}

	// Without karaoke so far
	AssDialogue line;
	line.Text = "{group:Songs}La la";
	line.Start = 0;
	line.End = 1000;
	agi::ass::Karaoke karaoke;
	SetKaraokeLine(karaoke, &line, true, true);
	EXPECT_EQ("{group:Songs}{\\k60}La {\\k40}la", karaoke.GetText());
}
