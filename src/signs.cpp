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
#include "ass_override.h"
#include "ass_style.h"

#include <libaegisub/ass/style_header.h>
#include <libaegisub/exception.h>
#include <libaegisub/hdr.h>

#include <algorithm>
#include <array>
#include <boost/algorithm/string/predicate.hpp>
#include <cmath>
#include <cstdarg>
#include <memory>
#include <set>
#include <string>

extern "C" {
#include <ass/ass.h>
}

namespace {
using agi::ass::StyleProperty;

/// Everything that decides which colors are drawn. While something is animated,
/// this has the brightest color and everything that is visible at any time.
struct State {
	/// Luminance in cd/m^2, for \1c to \4c
	std::array<double, 4> luminance;
	/// Smallest transparency
	std::array<int, 4> alpha;
	std::array<double, 2> border;
	std::array<double, 2> shadow;
};

struct Style : State {
	std::string name;
	int border_style;
};

class PeakFinder {
	agi::hdr::ColorConverter to_linear;
	/// The first one is only used if the script has no default style
	std::vector<Style> styles;

	std::optional<double> peak;

	const Style *event_style = nullptr;
	/// Can be another one after \r
	const Style *style = nullptr;
	State state;
	bool is_karaoke = false;
	bool is_empty = true;
	/// Same as peak, for shadows of the current line
	std::optional<double> shadow_peak;

	double GetLuminance(agi::Color16 color) const {
		// The brightest component counts, as for tone mapping
		float rgb[] = {color.r / 65535.f, color.g / 65535.f, color.b / 65535.f};
		to_linear.Convert(rgb);
		return *std::max_element(std::begin(rgb), std::end(rgb)) * 10000.;
	}

	void AddStyle(std::vector<AssInfo> const& info, AssStyle const& style) {
		Style result;
		std::array const colors{style.primary, style.secondary, style.outline, style.shadow};
		std::array const properties{StyleProperty::PrimaryColour16, StyleProperty::SecondaryColour16,
			StyleProperty::OutlineColour16, StyleProperty::BackColour16};
		for (size_t i = 0; i < colors.size(); ++i) {
			auto const color16 = agi::Color16::Parse(agi::ass::GetStyleProperty(info, properties[i], style.name));
			result.luminance[i] = GetLuminance(color16.value_or(agi::Color16(colors[i])));
			result.alpha[i] = colors[i].a;
		}
		result.border = {style.outline_w, style.outline_w};
		result.shadow = {style.shadow_w, style.shadow_w};
		result.name = style.name;
		result.border_style = style.borderstyle;
		styles.push_back(std::move(result));
	}

	const Style *FindStyle(std::string_view name) const {
		// The last one wins if there are several
		auto it = std::find_if(styles.rbegin(), styles.rend(),
			[&](Style const& style) { return agi::ass::IsSameStyle(style.name, name); });
		return it == styles.rend() ? nullptr : &*it;
	}

	void Reset(const Style *new_style) {
		style = new_style;
		state = *style;
	}

	void SetTag(AssOverrideTag const& tag, bool is_animated) {
		std::string_view const name = tag.Name;
		// Without a value, a tag resets something to the style. This is never animated.
		auto const param = tag.Params.empty() || tag.Params[0].omitted ? nullptr : &tag.Params[0];
		if (!param) is_animated = false;

		// While it's animated, the old value can be visible as well
		auto set = [&](auto &value, auto new_value, auto const& strongest) {
			value = is_animated ? strongest(value, new_value) : new_value;
		};
		auto max = [](double a, double b) { return std::max(a, b); };
		auto min = [](int a, int b) { return std::min(a, b); };
		auto max_size = [](double a, double b) { return std::max(std::abs(a), std::abs(b)); };

		if (name == "\\t") {
			if (!tag.Params.empty() && !tag.Params.back().omitted) {
				for (auto const& animated : tag.Params.back().Get<AssDialogueBlockOverride *>()->Tags)
					SetTag(animated, true);
			}
		}
		else if (name == "\\r") {
			auto const new_style = param ? FindStyle(param->Get<std::string>()) : nullptr;
			Reset(new_style ? new_style : event_style);
		}
		else if (name == "\\k" || name == "\\K" || name == "\\kf" || name == "\\ko")
			is_karaoke = true;
		else if (name == "\\alpha") {
			for (int i = 0; i < 4; ++i)
				set(state.alpha[i], param ? param->Get<int>() : style->alpha[i], min);
		}
		else if (name == "\\bord" || name == "\\xbord" || name == "\\ybord") {
			for (int i = 0; i < 2; ++i) {
				if (name == "\\bord" || (name == "\\xbord") == (i == 0))
					set(state.border[i], param ? param->Get<double>() : style->border[i], max);
			}
		}
		else if (name == "\\shad" || name == "\\xshad" || name == "\\yshad") {
			for (int i = 0; i < 2; ++i) {
				if (name == "\\shad" || (name == "\\xshad") == (i == 0))
					set(state.shadow[i], param ? param->Get<double>() : style->shadow[i], max_size);
			}
		}
		else if (name == "\\c")
			SetColor(0, param, false, is_animated);
		else if (name.size() >= 3 && name[1] >= '1' && name[1] <= '4') {
			int const channel = name[1] - '1';
			auto const type = name.substr(2);
			if (type == "a")
				set(state.alpha[channel], param ? param->Get<int>() : style->alpha[channel], min);
			else if (type == "c" || type == "hc")
				SetColor(channel, param, type == "hc", is_animated);
		}
	}

	void SetColor(int channel, const AssOverrideParameter *param, bool is_color16, bool is_animated) {
		double luminance;
		if (!param)
			luminance = style->luminance[channel];
		else if (!is_color16)
			luminance = GetLuminance(agi::Color16(param->Get<agi::Color>()));
		else if (auto const color = agi::Color16::Parse(param->Get<std::string>()))
			luminance = GetLuminance(*color);
		else
			return; // Invalid ones are ignored

		state.luminance[channel] = is_animated ? std::max(state.luminance[channel], luminance) : luminance;
	}

	void Draw(int channel, std::optional<double> &result) const {
		if (state.alpha[channel] < 255)
			result = std::max(result.value_or(0), state.luminance[channel]);
	}

	void DrawText() {
		bool const has_border = state.border[0] != 0 || state.border[1] != 0;
		bool const has_shadow = state.shadow[0] != 0 || state.shadow[1] != 0;
		is_empty = false;
		Draw(0, peak);
		if (is_karaoke) Draw(1, peak);
		if (has_border) Draw(2, peak);
		// Invisible text without a border doesn't have a shadow
		if (has_shadow && (has_border || is_karaoke || state.alpha[0] < 255 || style->border_style == 3))
			Draw(3, shadow_peak);
	}

public:
	PeakFinder(std::vector<AssInfo> const& info, EntryList<AssStyle> const& script_styles, int primaries, int transfer)
	: to_linear(primaries, transfer, primaries, agi::hdr::TRANSFER_LINEAR, 10000)
	{
		AddStyle(info, AssStyle());
		for (auto const& style : script_styles) AddStyle(info, style);
	}

	void AddLine(AssDialogue const& line) {
		event_style = FindStyle(line.Style.get());
		if (!event_style) event_style = FindStyle("Default");
		Reset(event_style);
		is_karaoke = false;
		is_empty = true;
		shadow_peak.reset();

		for (auto const& block : line.ParseTags()) {
			switch (block->GetType()) {
				case AssBlockType::OVERRIDE:
					for (auto const& tag : static_cast<AssDialogueBlockOverride const&>(*block).Tags)
						SetTag(tag, false);
					break;
				case AssBlockType::PLAIN:
				case AssBlockType::DRAWING:
					if (!block->GetText().empty()) DrawText();
					break;
				case AssBlockType::COMMENT:
					break;
			}
		}

		// A single box behind everything instead of shadows, as it is at the end of the line
		if (style->border_style == 4) {
			shadow_peak.reset();
			if (!is_empty) Draw(3, shadow_peak);
		}
		if (shadow_peak)
			peak = std::max(peak.value_or(0), *shadow_peak);
	}

	std::optional<double> Get() const { return peak; }
};
}

std::vector<const AssDialogue *> GetSigns(std::vector<AssInfo> const& info, EntryList<AssStyle> const& styles, EntryList<AssDialogue> const& events, bool include_comments) {
	std::string script = "[Script Info]\n";
	for (auto const& line : info) script += line.GetEntryData() + '\n';
	script += "[V4+ Styles]\n";
	for (auto const& line : styles) script += line.GetEntryData() + '\n';
	script += "[Events]\n";
	std::vector<const AssDialogue *> lines;
	for (auto const& line : events) {
		if (line.Comment) {
			if (!include_comments) continue;
			AssDialogue copy(line);
			copy.Comment = false;
			script += copy.GetEntryData() + '\n';
		}
		else
			script += line.GetEntryData() + '\n';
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
		return agi::ass::IsSameStyle(style, "Default") && std::none_of(styles.begin(), styles.end(),
			[&](AssStyle const& other) { return agi::ass::IsSameStyle(other.name, name); });
	};
	auto get_role = [&](std::string_view role, std::set<const AssDialogue *> const& signs) -> std::optional<bool> {
		// Single lines can still have a marker with the other role, but the style is made for this one
		if (!role.empty()) return boost::iequals(role, "Typesetting");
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
		// Comparing without case is slow, and mostly not needed
		if (group.empty() || std::find(groups.begin(), groups.end(), group) != groups.end()) return;
		if (std::none_of(groups.begin(), groups.end(), [&](std::string const& other) { return boost::iequals(other, group); }))
			groups.emplace_back(group);
	};

	for (auto const& line : info) {
		if (line.Key() == agi::ass::GetStyleHeaderKey(StyleProperty::Group))
			add(agi::ass::StyleHeader(StyleProperty::Group, line.Value()).Value());
	}
	for (auto const& line : events) {
		if (!line.Comment)
			add(agi::ass::GetMarker(line.Text.get(), StyleProperty::Group));
	}
	return groups;
}

std::optional<double> GetPeakLuminanceOfSigns(std::vector<AssInfo> const& info, EntryList<AssStyle> const& styles, EntryList<AssDialogue> const& events, int primaries, int transfer) {
	PeakFinder finder(info, styles, primaries, transfer);
	for (auto line : GetSigns(info, styles, events))
		finder.AddLine(*line);
	return finder.Get();
}
