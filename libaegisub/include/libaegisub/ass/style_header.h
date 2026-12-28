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

#include <libaegisub/ass/color_header.h>
#include <libaegisub/color.h>

#include <algorithm>
#include <array>
#include <iterator>
#include <string>
#include <string_view>

/// Properties of styles which aren't part of the 23 standard fields. As other
/// programs can't read styles with more fields, they are stored in headers of
/// [Script Info] which can be repeated:
///     Style Role: Typesetting=Sign,Sign Small
namespace agi::ass {
	enum class StyleProperty {
		Role,
		Group,
		PrimaryColour16,
		SecondaryColour16,
		OutlineColour16,
		BackColour16
	};

	inline constexpr std::array style_properties{
		StyleProperty::Role,
		StyleProperty::Group,
		StyleProperty::PrimaryColour16,
		StyleProperty::SecondaryColour16,
		StyleProperty::OutlineColour16,
		StyleProperty::BackColour16
	};

	/// Colors with 16 bits, in the same order as \1c to \4c
	inline constexpr std::array color_properties{
		StyleProperty::PrimaryColour16,
		StyleProperty::SecondaryColour16,
		StyleProperty::OutlineColour16,
		StyleProperty::BackColour16
	};

	/// Key of the header, e.g. "Style Role"
	std::string_view GetStyleHeaderKey(StyleProperty property);

	/// Is this the key of any of these headers?
	bool IsStyleHeaderKey(std::string_view key);

	/// Would libass accept this value? If not, it ignores the header.
	bool IsValidStyleProperty(StyleProperty property, std::string_view value);

	/// Are two valid values equivalent for this style property?
	bool IsSameStyleProperty(StyleProperty property, std::string_view a, std::string_view b);

	/// Length of all markers for role and group at the start of an event, like
	/// "{ts}{group:Songs}". They only work there, so new tags have to come after them.
	/// Expects in-memory event text (with Aegisub {=N} extradata already stripped).
	size_t GetMarkersLength(std::string_view text);

	/// Get the role ("Dialogue" or "Typesetting") or group set by the markers of an
	/// event, or an empty string if there is none
	std::string_view GetMarker(std::string_view text, StyleProperty property);

	/// Set or remove (empty value) the role or group of an event. Everything else
	/// stays the same. Nothing happens if the property isn't Role/Group or the value isn't valid.
	std::string SetMarker(std::string_view text, StyleProperty property, std::string_view value);

	/// Do both names mean the same style? * at the start and the case of "Default" don't matter.
	bool IsSameStyle(std::string_view a, std::string_view b);

	/// Everything after the key of a header: "Typesetting=Sign,Sign Small".
	/// The formatting of everything that isn't changed is kept.
	class StyleHeader {
		StyleProperty property;
		std::string text;

		std::string_view List() const;
		template<typename Func> bool ChangeNames(Func&& func);

	public:
		StyleHeader(StyleProperty property, std::string_view text) : property(property), text(text) { }

		std::string const& Text() const { return text; }

		/// The value, e.g. "Typesetting", or empty if the header is invalid
		std::string_view Value() const;
		bool HasValue(std::string_view value) const;
		bool HasStyles() const;
		bool Contains(std::string_view style) const;

		void Add(std::string_view style);
		/// @return Was the style in the list?
		bool Remove(std::string_view style);
		bool Rename(std::string_view old_name, std::string_view new_name);
	};

	// The following functions use a list of headers like AssFile::Info. Those
	// changing something return whether they did.

	/// Add a line like "Style Role: Typesetting=Sign" to the list. All others are ignored.
	template<typename List>
	bool AddStyleHeader(List &info, std::string_view line) {
		auto pos = line.find(':');
		if (pos == line.npos || !IsStyleHeaderKey(line.substr(0, pos))) return false;
		auto value = line.substr(pos + 1);
		value.remove_prefix(std::min(value.find_first_not_of(" \t"), value.size()));
		info.emplace_back(line.substr(0, pos), value);
		return true;
	}

	/// Get the value for a style, or an empty string if there is none
	template<typename List>
	std::string GetStyleProperty(List const& info, StyleProperty property, std::string_view style) {
		auto const key = GetStyleHeaderKey(property);
		std::string value;
		for (auto const& line : info) {
			if (line.Key() != key) continue;
			StyleHeader header(property, line.Value());
			// The last one wins, but invalid ones are ignored
			if (!header.Value().empty() && header.Contains(style))
				value = header.Value();
		}
		return value;
	}

	/// Set the value for a style, or remove it if the value is empty. Nothing
	/// happens if the value isn't valid.
	template<typename List>
	bool SetStyleProperty(List &info, StyleProperty property, std::string_view style, std::string_view value) {
		value = TrimHeader(value);
		if (!value.empty() && !IsValidStyleProperty(property, value)) return false;

		auto const key = GetStyleHeaderKey(property);
		std::string const old_value = GetStyleProperty(info, property, style);
		if (value.empty() ? old_value.empty() : IsSameStyleProperty(property, old_value, value))
			return false;

		// It could be in more than one header
		for (auto it = info.begin(); it != info.end(); ) {
			if (it->Key() == key) {
				StyleHeader header(property, it->Value());
				if (!header.Value().empty() && header.Remove(style)) {
					if (!header.HasStyles()) {
						it = info.erase(it);
						continue;
					}
					it->SetValue(header.Text());
				}
			}
			++it;
		}
		if (value.empty()) return true;

		auto last = info.end();
		for (auto it = info.begin(); it != info.end(); ++it) {
			if (it->Key() != key) continue;
			last = it;
			StyleHeader header(property, it->Value());
			if (header.HasValue(value)) {
				header.Add(style);
				it->SetValue(header.Text());
				return true;
			}
		}

		StyleHeader header(property, std::string(value) + "=");
		header.Add(style);
		info.emplace(last == info.end() ? last : std::next(last), key, header.Text());
		return true;
	}

	/// Is there any header for a color with 16 bits?
	template<typename List>
	bool HasColor16(List const& info) {
		return std::ranges::any_of(info, [](auto const& line) {
			return std::ranges::any_of(color_properties,
				[&](StyleProperty property) { return line.Key() == GetStyleHeaderKey(property); });
		});
	}

	/// Remove a color with 16 bits if only the one with 8 bits was changed, as
	/// renderers would still use the old one. The transparency isn't part of it.
	/// @param old_info Headers before the change. If the color with 16 bits was another
	///                 one or missing, it was set on purpose and always stays.
	template<typename SourceList, typename List>
	bool RemoveOutdatedColor16(SourceList const& old_info, List &info, StyleProperty property, std::string_view style, Color old_color, Color new_color) {
		if (SameRGB(old_color, new_color)) return false;
		auto const color16 = Color16::Parse(GetStyleProperty(info, property, style));
		if (!color16 || color16 != Color16::Parse(GetStyleProperty(old_info, property, style))) return false;
		// It isn't outdated if it fits, either rounded or without the lower 8 bits
		Color const cut_off(color16->r >> 8, color16->g >> 8, color16->b >> 8);
		if (SameRGB(new_color, color16->ToColor()) || SameRGB(new_color, cut_off)) return false;
		return SetStyleProperty(info, property, style, "");
	}

	/// Remove a style from all headers
	template<typename List>
	bool RemoveStyleProperties(List &info, std::string_view style) {
		bool changed = false;
		for (auto property : style_properties)
			changed |= SetStyleProperty(info, property, style, "");
		return changed;
	}

	/// Give a style the same properties as another one, which can be in another list
	template<typename List, typename SourceList>
	bool CopyStyleProperties(SourceList const& source, std::string_view source_style, List &info, std::string_view style) {
		bool changed = false;
		for (auto property : style_properties)
			changed |= SetStyleProperty(info, property, style, GetStyleProperty(source, property, source_style));
		return changed;
	}

	/// Change the name of a style in all headers
	template<typename List>
	bool RenameStyleProperties(List &info, std::string_view old_name, std::string_view new_name) {
		if (IsSameStyle(old_name, new_name)) return false;

		// These could only be leftovers of a style which doesn't exist anymore
		bool changed = RemoveStyleProperties(info, new_name);
		for (auto& line : info) {
			for (auto property : style_properties) {
				if (line.Key() != GetStyleHeaderKey(property)) continue;
				StyleHeader header(property, line.Value());
				if (!header.Value().empty() && header.Rename(old_name, new_name)) {
					line.SetValue(header.Text());
					changed = true;
				}
			}
		}
		return changed;
	}
}
