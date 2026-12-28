// Copyright(c) 2005, Rodrigo Braz Monteiro
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
//   * Redistributions of source code must retain the above copyright notice,
//     this list of conditions and the following disclaimer.
//   * Redistributions in binary form must reproduce the above copyright notice,
//     this list of conditions and the following disclaimer in the documentation
//     and/or other materials provided with the distribution.
//   * Neither the name of the Aegisub Group nor the names of its contributors
//     may be used to endorse or promote products derived from this software
//     without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
// CONSEQUENTIAL DAMAGES(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT(INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.
//
// Aegisub Project http://www.aegisub.org/

#pragma once

#include "ass_info.h"

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <wx/dialog.h>

class AssDialogue;
class AssStyle;
class AssStyleStorage;
class ColourButton;
class PersistLocation;
class SubtitlesPreview;
class wxArrayString;
class wxButton;
class wxCheckBox;
class wxChildFocusEvent;
class wxComboBox;
class wxCommandEvent;
class wxRadioBox;
class wxSpinCtrl;
class wxTextCtrl;
class wxThreadEvent;
class wxWindow;
namespace agi { struct Context; struct Color; }
template<typename T> class ValueEvent;

class DialogStyleEditor final : public wxDialog {
	agi::Context *c;
	std::unique_ptr<PersistLocation> persist;

	/// If true, the style was just created and so the user should not be
	/// asked if they want to change any existing lines should they rename
	/// the style
	bool is_new = false;

	bool updating = false;

	/// The style currently being edited
	AssStyle *style;

	/// Copy of style passed to the subtitles preview to avoid making changes
	/// before Apply is clicked
	std::unique_ptr<AssStyle> work;

	/// Role, group and colors with 16 bits of the style, as headers for a style named
	/// "Default". The headers with the colors of the script are only for the preview.
	std::vector<AssInfo> work_info;

	/// Role when the colors of the style were last known to match it
	std::string applied_role;

	/// The style storage style is in, if applicable
	AssStyleStorage *store;

	wxTextCtrl *StyleName;
	wxComboBox *Role;
	wxComboBox *Group;
	std::array<ColourButton *, 4> Colors;
	/// Colors with 16 bits, only for HDR. Otherwise these don't exist.
	std::array<wxTextCtrl *, 4> Colors16{};
	std::array<wxButton *, 4> HDRButtons{};
	wxComboBox *FontName;
	wxCheckBox *BoxBold;
	wxCheckBox *BoxItalic;
	wxCheckBox *BoxUnderline;
	wxCheckBox *BoxStrikeout;
	wxSpinCtrl *margin[3];
	wxRadioBox *Alignment;
	wxComboBox *OutlineType;
	wxComboBox *Encoding;
	wxTextCtrl *PreviewText;
	SubtitlesPreview *SubsPreview;

	void SetBitmapColor(int n,wxColour color);
	int AlignToControl(int n);
	int ControlToAlign(int n);
	int BorderStyleToControl(int n);
	int ControlToBorderStyle(int n);
	void UpdateWorkStyle();
	/// Same as TransferDataFromWindow(), but a new color replaces the one with 16 bits
	void TransferColors();
	std::array<agi::Color *, 4> GetWorkColors();

	void OnColor16Change(size_t i);
	/// Choose a color for signs in scripts for HDR
	void ShowHDRPicker(size_t i);
	void UpdateHDRButtons();

	bool is_hdr_script = false;

	/// What has to be converted, as the role was changed in a script for HDR
	struct RoleConversion {
		/// Role of the style if its colors should be converted
		std::optional<bool> style_is_sign;
		/// Lines whose tags should be converted, mapped to their converted text
		std::map<const AssDialogue *, std::string> converted_lines;
	};
	/// Ask what should be converted, if there is anything
	/// @param include_lines Whether existing lines using this style will still use it after applying
	/// @return Nothing if the user cancelled
	std::optional<RoleConversion> AskToConvertColors(bool include_lines);
	void ConvertStyleColors(bool is_sign);
	void OnChildFocus(wxChildFocusEvent &event);
	void OnCommandPreviewUpdate(wxCommandEvent &event);

	void OnPreviewTextChange(wxCommandEvent &event);
	void OnPreviewColourChange(ValueEvent<agi::Color> &event);

	/// @brief Maybe apply changes and maybe close the dialog
	/// @param apply Should changes be applied?
	/// @param close Should the dialog be closed?
	void Apply(bool apply,bool close);
	/// @brief Sets color for one of the four color buttons
	void OnSetColor(ValueEvent<agi::Color>& evt);

public:
	DialogStyleEditor(wxWindow *parent, AssStyle *style, agi::Context *c, AssStyleStorage *store, std::string const& new_name, wxArrayString const& font_list);
	~DialogStyleEditor();

	std::string GetStyleName() const;
};
