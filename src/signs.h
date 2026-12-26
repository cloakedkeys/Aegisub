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

#include "ass_file.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// Signs are all lines libass doesn't treat as dialogue. In scripts for HDR, only
/// their colors are HDR. These functions use the parts of an AssFile.

/// Get all signs
/// @param include_comments Also get comments which would be signs otherwise
std::vector<const AssDialogue *> GetSigns(std::vector<AssInfo> const& info, EntryList<AssStyle> const& styles, EntryList<AssDialogue> const& events, bool include_comments = false);

struct StyleRoleChange {
	/// All lines which have another role afterwards, also comments, and whether they are signs then
	std::map<const AssDialogue *, bool> lines;
	/// Is the style itself for signs (true) or dialogue (false) afterwards? Empty if this
	/// doesn't change, or if the role is automatic and both kinds of lines use the style.
	std::optional<bool> is_sign;
};

/// Find out what happens if the role of a style is changed
/// @param new_role "Dialogue", "Typesetting", or empty for the automatic one
StyleRoleChange GetStyleRoleChange(std::vector<AssInfo> const& info, EntryList<AssStyle> const& styles, EntryList<AssDialogue> const& events, std::string_view style, std::string_view new_role);

/// Get the names of all groups in a script which can be hidden. The first ones are
/// always "Dialogue" and "Signs", for everything without another group. This is
/// fast enough for each time a menu is opened, as it doesn't need libass.
std::vector<std::string> GetGroups(std::vector<AssInfo> const& info, EntryList<AssDialogue> const& events);

/// Get the luminance of the brightest color in signs in cd/m^2, as needed for
/// "Peak Luminance". Colors which aren't drawn don't count, like the one of
/// borders without a width.
/// @param primaries Numbers of ITU-T H.273, see agi::ass::GetPrimariesCode()
/// @return Nothing if no sign draws anything
std::optional<double> GetPeakLuminanceOfSigns(std::vector<AssInfo> const& info, EntryList<AssStyle> const& styles, EntryList<AssDialogue> const& events, int primaries, int transfer);
