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

#include "ass_dialogue.h"
#include "ass_override.h"

#include <libaegisub/color.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

/// Convert a position in the text of a line to one which doesn't count tags
int normalize_pos(std::string const& text, int pos);

/// Change a position in the active line to the same position in another one,
/// which can have different tags or be shorter
void move_pos_to_line(std::string const& text, int &pos, int &norm_pos);

/// Set a tag for the whole line
void set_tag_at_start(AssDialogue &line, std::string const& tag, std::string const& value);

/// A color without its transparency, which has separate tags
struct tag_color {
	agi::Color color;
	/// Is it rounded from a color with 16 bits?
	bool is_color16;
	/// The exact color, also if the tag only has 8 bits
	agi::Color16 color16;
};

/// A line whose tags are read and changed at a position. Functions changing
/// something return how much longer the line is now.
struct parsed_line {
	AssDialogue *line;
	std::vector<std::unique_ptr<AssDialogueBlock>> blocks;

	parsed_line(AssDialogue *line) : line(line), blocks(line->ParseTags()) { }
	parsed_line(parsed_line&& r) = default;

	/// Get the name of the style used at a block, which \r can change
	std::string get_style(int blockn) const;

	/// Find the last tag which still has an effect at a block, i.e. after any \r
	const AssOverrideTag *find_tag(int blockn, std::string const& tag_name, std::string const& alt) const;

	template<typename T>
	T get_value(int blockn, T initial, std::string const& tag_name, std::string const& alt = "") const {
		auto tag = find_tag(blockn, tag_name, alt);
		if (tag)
			return tag->Params[0].template Get<T>(initial);
		return initial;
	}

	/// Get the color set by a tag at a block, or nothing if it's the one of the style
	/// @param channel 1 to 4, as in \1c to \4c
	std::optional<tag_color> get_color(int blockn, int channel) const;

	int block_at_pos(int pos) const;

	int set_tag(std::string const& tag, std::string const& value, int norm_pos, int orig_pos);

	/// Set a color, without its transparency
	/// @param color16 Same color with 16 bits. If there is none, tags like \1hc are removed.
	int set_color(int channel, agi::Color color, std::optional<agi::Color16> color16, int norm_pos, int orig_pos);

private:
	/// Find the block to change, or insert a new one with the given tags
	/// @param[out] shift How much longer the line is now
	/// @return The block, or nullptr if a new one was inserted
	AssDialogueBlockOverride *find_block(std::string const& tags, int norm_pos, int orig_pos, int &shift);
};
