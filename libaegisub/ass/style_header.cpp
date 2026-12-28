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

#include "libaegisub/ass/style_header.h"

#include "libaegisub/color.h"
#include "libaegisub/string.h"

#include <vector>

namespace {
std::string_view normalize_name(std::string_view name) {
	name.remove_prefix(std::min(name.find_first_not_of('*'), name.size()));
	return agi::AsciiIEquals(name, "Default") ? "Default" : name;
}

struct Marker {
	/// 0 if there is none
	size_t length = 0;
	agi::ass::StyleProperty property{};
	std::string_view value;
};

/// Get a marker which is exactly at the start of a string
Marker get_marker(std::string_view text) {
	using agi::ass::StyleProperty;
	if (text.starts_with("{dialogue}"))
		return {10, StyleProperty::Role, "Dialogue"};
	if (text.starts_with("{ts}"))
		return {4, StyleProperty::Role, "Typesetting"};
	if (!text.starts_with("{group:")) return {};
	auto const end = text.find('}');
	if (end == text.npos) return {};
	auto const group = text.substr(7, end - 7);
	if (!agi::ass::IsValidStyleProperty(StyleProperty::Group, group)) return {};
	return {end + 1, StyleProperty::Group, agi::ass::TrimHeader(group)};
}
}

namespace agi::ass {
std::string_view GetStyleHeaderKey(StyleProperty property) {
	switch (property) {
		case StyleProperty::Role:              return "Style Role";
		case StyleProperty::Group:             return "Style Group";
		case StyleProperty::PrimaryColour16:   return "Style PrimaryColour16";
		case StyleProperty::SecondaryColour16: return "Style SecondaryColour16";
		case StyleProperty::OutlineColour16:   return "Style OutlineColour16";
		case StyleProperty::BackColour16:      return "Style BackColour16";
	}
	return {};
}

bool IsStyleHeaderKey(std::string_view key) {
	return std::ranges::any_of(style_properties,
		[&](StyleProperty property) { return key == GetStyleHeaderKey(property); });
}

bool IsValidStyleProperty(StyleProperty property, std::string_view value) {
	value = TrimHeader(value);
	switch (property) {
		case StyleProperty::Role:
			return agi::AsciiIEquals(value, "Dialogue") || agi::AsciiIEquals(value, "Typesetting");
		case StyleProperty::Group:
			return !value.empty() && value.find_first_of("=\\}\r\n") == value.npos;
		default:
			return Color16::Parse(value).has_value();
	}
}

bool IsSameStyleProperty(StyleProperty property, std::string_view a, std::string_view b) {
	a = TrimHeader(a);
	b = TrimHeader(b);
	if (!IsValidStyleProperty(property, a)) return false;
	switch (property) {
		case StyleProperty::Role:  return agi::AsciiIEquals(a, b);
		case StyleProperty::Group: return a == b;
		default:                   return Color16::Parse(a) == Color16::Parse(b);
	}
}

size_t GetMarkersLength(std::string_view text) {
	size_t length = 0;
	while (auto const marker = get_marker(text.substr(length)).length)
		length += marker;
	return length;
}

std::string_view GetMarker(std::string_view text, StyleProperty property) {
	if (property != StyleProperty::Role && property != StyleProperty::Group) return {};
	// The first one of each kind counts
	for (auto marker = get_marker(text); marker.length; text.remove_prefix(marker.length), marker = get_marker(text)) {
		if (marker.property == property) return marker.value;
	}
	return {};
}

std::string SetMarker(std::string_view text, StyleProperty property, std::string_view value) {
	if (property != StyleProperty::Role && property != StyleProperty::Group)
		return std::string(text);

	value = TrimHeader(value);
	auto const old_value = GetMarker(text, property);
	// Names of groups are shown to viewers, so another spelling is a change
	bool const is_same = property == StyleProperty::Group ? value == old_value : agi::AsciiIEquals(value, old_value);
	if (is_same || (!value.empty() && !IsValidStyleProperty(property, value)))
		return std::string(text);

	std::string new_marker;
	if (!value.empty())
		new_marker = property == StyleProperty::Group ? "{group:" + std::string(value) + "}" :
			agi::AsciiIEquals(value, "Dialogue") ? "{dialogue}" : "{ts}";

	std::string result;
	for (auto marker = get_marker(text); marker.length; text.remove_prefix(marker.length), marker = get_marker(text)) {
		if (marker.property != property)
			result += text.substr(0, marker.length);
		else {
			// The others would be used if the first one was removed
			result += new_marker;
			new_marker.clear();
		}
	}
	if (property == StyleProperty::Role)
		return new_marker + result + std::string(text);
	return result + new_marker + std::string(text);
}

bool IsSameStyle(std::string_view a, std::string_view b) {
	return normalize_name(a) == normalize_name(b);
}

std::string_view StyleHeader::List() const {
	// Names of styles can contain = as well, but values can't
	auto pos = text.find('=');
	return pos == text.npos ? std::string_view() : std::string_view(text).substr(pos + 1);
}

std::string_view StyleHeader::Value() const {
	auto pos = text.find('=');
	if (pos == text.npos) return {};
	auto value = TrimHeader(std::string_view(text).substr(0, pos));
	return IsValidStyleProperty(property, value) ? value : std::string_view();
}

bool StyleHeader::HasValue(std::string_view other) const {
	auto value = Value();
	return !value.empty() && IsSameStyleProperty(property, value, other);
}

/// Call a function for each name. It can change the name, or return false to remove it.
template<typename Func>
bool StyleHeader::ChangeNames(Func&& func) {
	std::vector<std::string> names;
	bool changed = false, removed_first = false;
	auto list = List();
	for (size_t start = 0; start <= list.size(); ) {
		auto end = std::min(list.find(',', start), list.size());
		auto part = list.substr(start, end - start);
		auto name = TrimHeader(part);
		std::string new_name(name);
		start = end + 1;

		if (!name.empty() && !func(new_name)) {
			changed = true;
			removed_first |= names.empty();
			continue;
		}

		std::string new_part(part);
		if (new_name != name) {
			changed = true;
			new_part.replace(name.data() - part.data(), name.size(), new_name);
		}
		names.push_back(std::move(new_part));
	}
	if (!changed) return false;

	std::string new_list = agi::Join(",", names);
	if (removed_first)
		new_list.erase(0, std::min(new_list.find_first_not_of(" \t"), new_list.size()));
	text.replace(text.size() - list.size(), list.size(), new_list);
	return true;
}

bool StyleHeader::HasStyles() const {
	return List().find_first_not_of(" \t,") != std::string_view::npos;
}

bool StyleHeader::Contains(std::string_view style) const {
	auto const list = List();
	for (size_t start = 0; start <= list.size(); ) {
		auto const end = std::min(list.find(',', start), list.size());
		auto const name = TrimHeader(list.substr(start, end - start));
		if (!name.empty() && IsSameStyle(name, style)) return true;
		start = end + 1;
	}
	return false;
}

void StyleHeader::Add(std::string_view style) {
	if (HasStyles() && !TrimHeader(List()).ends_with(',')) text += ',';
	text += style;
}

bool StyleHeader::Remove(std::string_view style) {
	return ChangeNames([&](std::string const& name) { return !IsSameStyle(name, style); });
}

bool StyleHeader::Rename(std::string_view old_name, std::string_view new_name) {
	return ChangeNames([&](std::string &name) {
		if (IsSameStyle(name, old_name)) name = new_name;
		return true;
	});
}
}
