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

#include "signs.h"

#include "ass_dialogue.h"
#include "ass_info.h"
#include "ass_style.h"

#include <libaegisub/ass/style_header.h>
#include <libaegisub/exception.h>
#include <libaegisub/string.h>

#include <algorithm>
#include <cstdarg>
#include <memory>
#include <set>
#include <string>

extern "C" {
#include <ass/ass.h>
}

namespace {
using agi::ass::StyleProperty;

void append_sanitized_line(std::string &script, std::string_view line) {
	script.reserve(script.size() + line.size() + 1);
	for (char c : line) {
		if (c != '\r' && c != '\n')
			script.push_back(c);
	}
	script.push_back('\n');
}
}

std::vector<const AssDialogue *> GetSigns(std::vector<AssInfo> const& info, EntryList<AssStyle> const& styles, EntryList<AssDialogue> const& events, bool include_comments) {
	std::string script = "[Script Info]\n";
	for (auto const& line : info)
		append_sanitized_line(script, line.GetEntryData());

	script += "[V4+ Styles]\n"
		"Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
		"Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, "
		"Alignment, MarginL, MarginR, MarginV, Encoding\n";
	for (auto const& line : styles)
		append_sanitized_line(script, line.GetEntryData());

	script += "[Events]\n"
		"Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
	std::vector<const AssDialogue *> lines;
	for (auto const& line : events) {
		if (line.Comment && !include_comments) continue;
		std::string data = line.GetEntryData();
		if (line.Comment && data.starts_with("Comment:"))
			data.replace(0, 8, "Dialogue:");
		append_sanitized_line(script, data);
		lines.push_back(&line);
	}

	std::unique_ptr<ASS_Library, decltype(&ass_library_done)> library(ass_library_init(), ass_library_done);
	if (!library) throw agi::InternalError("Failed to initialize libass");
	// The preview already logs everything that is wrong
	ass_set_message_cb(library.get(), [](int, const char *, va_list, void *) { }, nullptr);
	std::unique_ptr<ASS_Track, decltype(&ass_free_track)> track(ass_read_memory(library.get(), script.data(), script.size(), nullptr), ass_free_track);
	if (!track || static_cast<size_t>(track->n_events) != lines.size())
		throw agi::InternalError("libass failed to load the script");

	std::vector<const AssDialogue *> signs;
	for (size_t i = 0; i < lines.size(); ++i) {
		if (ass_track_get_event_role(track.get(), static_cast<int>(i)) == ASS_ROLE_TYPESETTING)
			signs.push_back(lines[i]);
	}
	return signs;
}

StyleRoleChange GetStyleRoleChange(std::vector<AssInfo> const& info, EntryList<AssStyle> const& styles, EntryList<AssDialogue> const& events, std::string_view style, std::string_view new_role) {
	auto new_info = info;
	agi::ass::SetStyleProperty(new_info, StyleProperty::Role, style, new_role);
	auto const old_list = GetSigns(info, styles, events, true), new_list = GetSigns(new_info, styles, events, true);
	std::set<const AssDialogue *> const old_signs(old_list.begin(), old_list.end()), new_signs(new_list.begin(), new_list.end());

	auto uses_style = [&](AssDialogue const& line) {
		std::string const& name = line.Style.get();
		if (agi::ass::IsSameStyle(name, style)) return true;
		// The default style is also used if the one of a line doesn't exist
		return agi::ass::IsSameStyle(style, "Default") && std::ranges::none_of(styles,
			[&](AssStyle const& other) { return agi::ass::IsSameStyle(other.name, name); });
	};
	auto get_role = [&](std::string_view role, std::set<const AssDialogue *> const& signs) -> std::optional<bool> {
		// Single lines can still have a marker with the other role, but the style is made for this one
		if (!role.empty()) return agi::AsciiIEquals(role, "Typesetting");
		std::optional<bool> result;
		for (auto const& line : events) {
			if (line.Comment || !uses_style(line)) continue;
			bool const is_sign = signs.contains(&line);
			if (result && *result != is_sign) return {};
			result = is_sign;
		}
		return result;
	};

	StyleRoleChange result;
	for (auto const& line : events) {
		bool const is_sign = new_signs.contains(&line);
		if (is_sign != old_signs.contains(&line))
			result.lines.emplace(&line, is_sign);
	}
	result.is_sign = get_role(new_role, new_signs);
	if (result.is_sign == get_role(agi::ass::GetStyleProperty(info, StyleProperty::Role, style), old_signs))
		result.is_sign.reset();
	return result;
}

std::vector<std::string> GetGroups(std::vector<AssInfo> const& info, EntryList<AssDialogue> const& events) {
	std::vector<std::string> groups{"Dialogue", "Signs"};
	auto add = [&](std::string_view group) {
		if (group.empty() || std::ranges::find(groups, group) != groups.end()) return;
		if (std::ranges::none_of(groups, [&](std::string const& other) { return agi::AsciiIEquals(other, group); }))
			groups.emplace_back(group);
	};

	auto const key = agi::ass::GetStyleHeaderKey(StyleProperty::Group);
	for (auto const& line : info) {
		if (line.Key() == key)
			add(agi::ass::StyleHeader(StyleProperty::Group, line.Value()).Value());
	}
	for (auto const& line : events) {
		if (!line.Comment)
			add(agi::ass::GetMarker(line.Text.get(), StyleProperty::Group));
	}
	return groups;
}
