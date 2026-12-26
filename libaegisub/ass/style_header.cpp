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

#include <boost/algorithm/string/predicate.hpp>

#include <vector>

namespace {
// Only these are ignored around values and names. boost::trim() would remove more.
std::string_view trim(std::string_view str) {
	auto start = str.find_first_not_of(" \t");
	if (start == str.npos) return {};
	return str.substr(start, str.find_last_not_of(" \t") - start + 1);
}

std::string_view normalize_name(std::string_view name) {
	name.remove_prefix(std::min(name.find_first_not_of('*'), name.size()));
	return boost::iequals(name, "Default") ? "Default" : name;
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
	return std::any_of(style_properties.begin(), style_properties.end(),
		[&](StyleProperty property) { return key == GetStyleHeaderKey(property); });
}

bool IsValidStyleProperty(StyleProperty property, std::string_view value) {
	value = trim(value);
	switch (property) {
		case StyleProperty::Role:
			return boost::iequals(value, "Dialogue") || boost::iequals(value, "Typesetting");
		case StyleProperty::Group:
			return !value.empty() && value.find_first_of("=\\}\r\n") == value.npos;
		default:
			return Color16::Parse(value).has_value();
	}
}

size_t GetMarkersLength(std::string_view text) {
	size_t length = 0;
	while (true) {
		auto rest = text.substr(length);
		if (rest.starts_with("{dialogue}"))
			length += 10;
		else if (rest.starts_with("{ts}"))
			length += 4;
		else if (auto end = rest.find('}'); rest.starts_with("{group:") && end != rest.npos
			&& IsValidStyleProperty(StyleProperty::Group, rest.substr(7, end - 7)))
			length += end + 1;
		else
			return length;
	}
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
	auto value = trim(std::string_view(text).substr(0, pos));
	return IsValidStyleProperty(property, value) ? value : std::string_view();
}

bool StyleHeader::HasValue(std::string_view other) const {
	auto value = Value();
	other = trim(other);
	if (value.empty()) return false;
	switch (property) {
		case StyleProperty::Role:  return boost::iequals(value, other);
		case StyleProperty::Group: return value == other;
		default:                   return Color16::Parse(value) == Color16::Parse(other);
	}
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
		auto name = trim(part);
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

	std::string new_list;
	for (auto const& name : names) {
		if (&name != &names.front()) new_list += ',';
		new_list += name;
	}
	if (removed_first)
		new_list.erase(0, std::min(new_list.find_first_not_of(" \t"), new_list.size()));
	text.replace(text.size() - list.size(), list.size(), new_list);
	return true;
}

bool StyleHeader::HasStyles() const {
	return List().find_first_not_of(" \t,") != std::string_view::npos;
}

bool StyleHeader::Contains(std::string_view style) const {
	bool found = false;
	StyleHeader(*this).ChangeNames([&](std::string const& name) {
		found |= IsSameStyle(name, style);
		return true;
	});
	return found;
}

void StyleHeader::Add(std::string_view style) {
	if (HasStyles() && !List().ends_with(',')) text += ',';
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
