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

#include "tag_insertion.h"

#include <libaegisub/ass/style_header.h>
#include <libaegisub/of_type_adaptor.h>
#include <libaegisub/string.h>

#include <boost/range/adaptor/reversed.hpp>
#include <boost/range/adaptor/sliced.hpp>

#include <algorithm>

using namespace boost::adaptors;

int normalize_pos(std::string const& text, int pos) {
	int plain_len = 0;
	bool in_block = false;

	for (int i = 0, max = text.size() - 1; i < pos && i <= max; ++i) {
		if (text[i] == '{')
			in_block = true;
		if (!in_block)
			++plain_len;
		if (text[i] == '}' && in_block)
			in_block = false;
	}

	return plain_len;
}

void move_pos_to_line(std::string const& text, int &pos, int &norm_pos) {
	const int size = text.size();
	bool in_block = false;

	for (pos = 0; pos < size && norm_pos > 0; ++pos) {
		if (text[pos] == '{')
			in_block = true;
		if (!in_block)
			--norm_pos;
		if (text[pos] == '}' && in_block)
			in_block = false;
	}

	// Don't split characters of more than one byte
	while (pos > 0 && pos < size && (text[pos] & 0xC0) == 0x80)
		--pos;

	norm_pos = normalize_pos(text, pos);
}

void set_tag_at_start(AssDialogue &line, std::string const& tag, std::string const& value) {
	std::string removeTag;
	if (tag == "\\1c") removeTag = "\\c";
	else if (tag == "\\c") removeTag = "\\1c";
	else if (tag == "\\frz") removeTag = "\\fr";
	else if (tag == "\\pos") removeTag = "\\move";
	else if (tag == "\\move") removeTag = "\\pos";
	else if (tag == "\\clip") removeTag = "\\iclip";
	else if (tag == "\\iclip") removeTag = "\\clip";

	// Get the first block after the markers, each of which is a block as well
	size_t const markers = agi::ass::GetMarkersLength(line.Text.get());
	auto blocks = line.ParseTags();
	auto block = blocks.begin();
	for (size_t length = 0; length < markers && block != blocks.end(); ++block)
		length += (*block)->GetText().size();

	if (block != blocks.end() && (*block)->GetType() == AssBlockType::OVERRIDE) {
		auto ovr = static_cast<AssDialogueBlockOverride*>(block->get());
		// Remove old of same
		std::erase_if(ovr->Tags, [&](AssOverrideTag const& t) { return tag == t.Name || removeTag == t.Name; });
		ovr->AddTag(tag + value);

		line.UpdateText(blocks);
	}
	else {
		std::string_view text = line.Text.get();
		line.Text = agi::Str(text.substr(0, markers), "{", tag, value, "}", text.substr(markers));
	}
}

std::string parsed_line::get_style(int blockn) const {
	for (auto ovr : blocks | sliced(0, blockn + 1) | reversed | agi::of_type<AssDialogueBlockOverride>()) {
		for (auto const& tag : ovr->Tags | reversed) {
			if (tag.Name == "\\r")
				return tag.Params[0].Get<std::string>(line->Style);
		}
	}
	return line->Style;
}

const AssOverrideTag *parsed_line::find_tag(int blockn, std::string const& tag_name, std::string const& alt) const {
	for (auto ovr : blocks | sliced(0, blockn + 1) | reversed | agi::of_type<AssDialogueBlockOverride>()) {
		for (auto const& tag : ovr->Tags | reversed) {
			if (tag.Name == tag_name || tag.Name == alt)
				return &tag;
			if (tag.Name == "\\r")
				return nullptr;
		}
	}
	return nullptr;
}

std::optional<tag_color> parsed_line::get_color(int blockn, int channel) const {
	std::string const tag = "\\" + std::to_string(channel) + "c";
	std::string const tag16 = "\\" + std::to_string(channel) + "hc";

	for (auto ovr : blocks | sliced(0, blockn + 1) | reversed | agi::of_type<AssDialogueBlockOverride>()) {
		for (auto const& t : ovr->Tags | reversed) {
			if (t.Name == "\\r") return std::nullopt;

			bool const is_color16 = t.Name == tag16;
			if (!is_color16 && t.Name != tag && !(channel == 1 && t.Name == "\\c")) continue;

			// Without a value it resets the color to the one of the style
			if (t.Params[0].omitted) return std::nullopt;
			if (!is_color16) {
				auto const color = t.Params[0].Get<agi::Color>();
				return tag_color{color, false, agi::Color16(color)};
			}
			// Invalid ones are ignored
			if (auto color = agi::Color16::Parse(t.Params[0].Get<std::string>()))
				return tag_color{color->ToColor(), true, *color};
		}
	}
	return std::nullopt;
}

int parsed_line::block_at_pos(int pos) const {
	auto const& text = line->Text.get();
	int n = 0;
	int max = text.size() - 1;
	bool in_block = false;

	for (int i = 0; i <= max; ++i) {
		if (text[i] == '{') {
			if (!in_block && i > 0 && pos >= 0)
				++n;
			in_block = true;
		}
		else if (text[i] == '}' && in_block) {
			in_block = false;
			if (pos > 0 && (i + 1 == max || text[i + 1] != '{'))
				n++;
		}
		else if (!in_block) {
			if (--pos == 0)
				return n + (i < max && text[i + 1] == '{');
		}
	}

	return n - in_block;
}

AssDialogueBlockOverride *parsed_line::find_block(std::string const& tags, int norm_pos, int orig_pos, int &shift) {
	int blockn = block_at_pos(norm_pos);

	AssDialogueBlockPlain *plain = nullptr;
	AssDialogueBlockOverride *ovr = nullptr;
	while (blockn >= 0 && !plain && !ovr) {
		AssDialogueBlock *block = blocks[blockn].get();
		switch (block->GetType()) {
		case AssBlockType::PLAIN:
			plain = static_cast<AssDialogueBlockPlain *>(block);
			break;
		case AssBlockType::DRAWING:
			--blockn;
			break;
		case AssBlockType::COMMENT:
			--blockn;
			orig_pos = line->Text.get().rfind('{', orig_pos);
			break;
		case AssBlockType::OVERRIDE:
			ovr = static_cast<AssDialogueBlockOverride*>(block);
			break;
		}
	}
	if (ovr) return ovr;

	// If we didn't hit a suitable block for inserting the override just put
	// it at the beginning of the line, but after the markers
	std::string_view text = line->Text.get();
	size_t const pos = blockn < 0 ? agi::ass::GetMarkersLength(text) : orig_pos;

	line->Text = agi::Str(text.substr(0, pos), "{", tags, "}", text.substr(pos));
	blocks = line->ParseTags();
	shift = tags.size() + 2;
	return nullptr;
}

int parsed_line::set_tag(std::string const& tag, std::string const& value, int norm_pos, int orig_pos) {
	std::string insert(tag + value);
	int shift = 0;
	auto ovr = find_block(insert, norm_pos, orig_pos, shift);
	if (!ovr) return shift;

	int const old_size = static_cast<int>(line->Text.get().size());
	std::string alt;
	if (tag == "\\c") alt = "\\1c";
	else if (tag == "\\1c") alt = "\\c";
	bool const is_channel_alpha = tag == "\\1a" || tag == "\\2a" || tag == "\\3a" || tag == "\\4a";

	// Remove old of same. Those before \r have no effect.
	// For \1a..\4a, tags before \alpha are shadowed by it, so start after the last \alpha as well.
	auto start_it = ovr->AfterReset();
	if (is_channel_alpha) {
		for (auto it = start_it; it != ovr->Tags.end(); ++it) {
			if (it->Name == "\\alpha")
				start_it = it + 1;
		}
	}

	bool found = false;
	for (size_t i = static_cast<size_t>(start_it - ovr->Tags.begin()); i < ovr->Tags.size(); i++) {
		std::string const& name = ovr->Tags[i].Name;
		if (tag == name || alt == name) {
			if (found) {
				ovr->Tags.erase(ovr->Tags.begin() + i);
				i--;
			}
			else {
				ovr->Tags[i].Params[0].Set(value);
				found = true;
			}
		}
	}
	if (!found)
		ovr->AddTag(insert);

	line->UpdateText(blocks);
	return static_cast<int>(line->Text.get().size()) - old_size;
}

int parsed_line::set_color(int channel, agi::Color color, std::optional<agi::Color16> color16, int norm_pos, int orig_pos) {
	std::string const long_name = "\\" + std::to_string(channel) + "c";
	std::string const name16 = "\\" + std::to_string(channel) + "hc";
	std::string const value = color.GetAssOverrideFormatted();

	// The last one wins, so the one with 16 bits has to come second
	std::string const name = channel == 1 && !color16 ? "\\c" : long_name;
	std::string const tag16 = color16 ? name16 + color16->GetAssFormatted() : "";

	int shift = 0;
	auto ovr = find_block(name + value + tag16, norm_pos, orig_pos, shift);
	if (!ovr) return shift;

	int const old_size = static_cast<int>(line->Text.get().size());
	auto is_color = [&](AssOverrideTag const& t) {
		return t.Name == long_name || t.Name == name16 || (channel == 1 && t.Name == "\\c");
	};
	auto& tags = ovr->Tags;
	// Those before \r have no effect
	auto old = std::find_if(ovr->AfterReset(), tags.end(), is_color);
	if (old == tags.end()) {
		ovr->AddTag(name + value);
		if (color16) ovr->AddTag(tag16);
	}
	else {
		*old = AssOverrideTag((old->Name == name16 ? name : old->Name) + value);
		tags.erase(std::remove_if(old + 1, tags.end(), is_color), tags.end());
		if (color16) tags.insert(old + 1, AssOverrideTag(tag16));
	}

	line->UpdateText(blocks);
	return static_cast<int>(line->Text.get().size()) - old_size;
}
