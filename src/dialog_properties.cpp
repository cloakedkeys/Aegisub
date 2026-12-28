// Copyright (c) 2005, Rodrigo Braz Monteiro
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
// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.
//
// Aegisub Project http://www.aegisub.org/

#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_info.h"
#include "ass_style.h"
#include "async_video_provider.h"
#include "compat.h"
#include "format.h"
#include "help_button.h"
#include "include/aegisub/context.h"
#include "libresrc/libresrc.h"
#include "project.h"
#include "resolution_resampler.h"
#include "signs.h"
#include "validators.h"
#include "video_controller.h"

#include <libaegisub/ass/color_header.h>

#include <boost/algorithm/string/predicate.hpp>
#include <vector>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/combobox.h>
#include <wx/dialog.h>
#include <wx/gbsizer.h>
#include <wx/msgdlg.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

namespace {
using agi::ass::ColorHeader;

class DialogProperties {
	wxDialog d;
	agi::Context *c; ///< Project this dialog is adjusting the properties of

	/// Pairs of a script property and a text control for that property
	std::vector<std::pair<std::string, wxTextCtrl*>> properties;

	// Things that effect rendering
	wxComboBox *WrapStyle;   ///< Wrapping style for long lines
	wxTextCtrl *ResX;        ///< Script x resolution
	wxTextCtrl *ResY;        ///< Script y resolution
	wxTextCtrl *LayoutResX;  ///< Layout x resolution
	wxTextCtrl *LayoutResY;  ///< Layout y resolution
	wxCheckBox *ScaleBorder; ///< If script resolution != video resolution how should borders be handled
	wxComboBox *YCbCrMatrix;

	// Colors
	wxComboBox *Primaries;
	wxComboBox *Transfer;
	wxComboBox *ColorMatch;      ///< Is the script made for a specific video?
	wxTextCtrl *ReferenceWhite;  ///< Luminance of white in SDR
	wxTextCtrl *PeakLuminance;   ///< Luminance of the brightest sign
	wxButton *PeakFromSigns;

	/// OK button handler
	void OnOK(wxCommandEvent &event);
	/// Set script resolution to video resolution button
	void OnSetFromVideo(wxCommandEvent &event);
	/// Set layout resolution to video resolution button
	void OnSetLayoutResFromVideo(wxCommandEvent &event);
	/// Set YCbCr Matrix to recommended matrix for video button
	void OnSetYCbCrMatrixFromVideo(wxCommandEvent &event);
	/// Set everything that is needed for signs with the colors of the video
	void OnMatchVideo(wxCommandEvent &event);
	/// Set peak luminance to the brightest color of all signs
	void OnSetPeakFromSigns(wxCommandEvent &event);
	/// Enable "From signs" only when the selected transfer function is HDR
	void UpdatePeakFromSignsButton();
	/// Get the current value of a color header in this dialog
	std::string GetColorValue(ColorHeader header) const;
	/// Check the colors, and ask the user if signs would look different
	/// @return Can everything be saved?
	bool CheckColors();
	/// Set a script info field
	/// @param key Name of field
	/// @param value New value
	/// @return Did the value actually need to be changed?
	int SetInfoIfDifferent(std::string_view key, std::string_view value);

	/// Add a property with label and text box for updating the property
	/// @param parent Parent to construct the label and control with
	/// @param sizer Sizer to add the label and control to
	/// @param label Label text to use
	/// @param property Script info property name
	void AddProperty(wxWindow *parent, wxSizer *sizer, wxString const& label, std::string_view property);

public:
	/// Constructor
	/// @param c Project context
	DialogProperties(agi::Context *c);
	void ShowModal() { d.ShowModal(); }
};

DialogProperties::DialogProperties(agi::Context *c)
: d(c->parent, -1, _("Script Properties"))
, c(c)
{
	d.SetIcons(GETICONS(properties_toolbutton));

	// Button sizer
	// Create buttons first. See:
	//  https://github.com/wangqr/Aegisub/issues/6
	//  https://trac.wxwidgets.org/ticket/18472#comment:9
	auto ButtonSizer = d.CreateStdDialogButtonSizer(wxOK | wxCANCEL | wxHELP);
	d.Bind(wxEVT_BUTTON, &DialogProperties::OnOK, this, wxID_OK);
	d.Bind(wxEVT_BUTTON, std::bind(&HelpButton::OpenPage, "Properties"), wxID_HELP);

	// Script details crap
	wxStaticBoxSizer *TopSizer = new wxStaticBoxSizer(wxHORIZONTAL,&d,_("Script"));
	wxWindow *TopSizerBox = TopSizer->GetStaticBox();
	auto TopSizerGrid = new wxFlexGridSizer(0,2,5,5);

	AddProperty(TopSizerBox, TopSizerGrid, _("Title:"), "Title");
	AddProperty(TopSizerBox, TopSizerGrid, _("Original script:"), "Original Script");
	AddProperty(TopSizerBox, TopSizerGrid, _("Translation:"), "Original Translation");
	AddProperty(TopSizerBox, TopSizerGrid, _("Editing:"), "Original Editing");
	AddProperty(TopSizerBox, TopSizerGrid, _("Timing:"), "Original Timing");
	AddProperty(TopSizerBox, TopSizerGrid, _("Synch point:"), "Synch Point");
	AddProperty(TopSizerBox, TopSizerGrid, _("Updated by:"), "Script Updated By");
	AddProperty(TopSizerBox, TopSizerGrid, _("Update details:"), "Update Details");

	TopSizerGrid->AddGrowableCol(1,1);
	TopSizer->Add(TopSizerGrid,1,wxEXPAND,0);

	// Resolution box
	wxStaticBoxSizer *res_box_sizer = new wxStaticBoxSizer(wxVERTICAL, &d, _("Resolution"));
	wxWindow *res_box = res_box_sizer->GetStaticBox();

	ResX = new wxTextCtrl(res_box,-1,"",wxDefaultPosition,wxDefaultSize,0,IntValidator(c->ass->GetScriptInfoAsInt("PlayResX")));
	ResY = new wxTextCtrl(res_box,-1,"",wxDefaultPosition,wxDefaultSize,0,IntValidator(c->ass->GetScriptInfoAsInt("PlayResY")));

	LayoutResX = new wxTextCtrl(res_box,-1,"",wxDefaultPosition,wxDefaultSize,0,IntValidator(c->ass->GetScriptInfoAsInt("LayoutResX")));
	LayoutResY = new wxTextCtrl(res_box,-1,"",wxDefaultPosition,wxDefaultSize,0,IntValidator(c->ass->GetScriptInfoAsInt("LayoutResY")));

	wxButton *FromVideo = new wxButton(res_box,-1,_("From &video"));
	if (!c->project->VideoProvider())
		FromVideo->Enable(false);
	else
		FromVideo->Bind(wxEVT_BUTTON, &DialogProperties::OnSetFromVideo, this);

	auto res_sizer = new wxGridBagSizer(5, 5);
	res_sizer->SetCols(5);
	res_sizer->AddGrowableCol(1, 1);
	res_sizer->AddGrowableCol(3, 1);
	res_sizer->Add(new wxStaticText(res_box, -1, _("Script: ")), wxGBPosition(0, 0), wxGBSpan(1, 1), wxSizerFlags().Center().Left().GetFlags());
	res_sizer->Add(ResX, wxGBPosition(0, 1), wxGBSpan(1, 1), wxRIGHT | wxALIGN_CENTER_VERTICAL | wxEXPAND, 2);
	res_sizer->Add(new wxStaticText(res_box, -1, _(L"\u00D7")), wxGBPosition(0, 2), wxGBSpan(1, 1), wxALIGN_CENTER | wxRIGHT, 2); // U+00D7 multiplication sign
	res_sizer->Add(ResY, wxGBPosition(0, 3), wxGBSpan(1, 1), wxRIGHT | wxALIGN_CENTER_VERTICAL | wxEXPAND, 2);
	res_sizer->Add(FromVideo, wxGBPosition(0, 4), wxGBSpan(1, 1), wxALIGN_CENTER_VERTICAL | wxEXPAND);

	wxButton *LayoutResFromVideo = new wxButton(res_box,-1,_("From video"));
	if (!c->project->VideoProvider())
		LayoutResFromVideo->Enable(false);
	else
		LayoutResFromVideo->Bind(wxEVT_BUTTON, &DialogProperties::OnSetLayoutResFromVideo, this);

	res_sizer->Add(new wxStaticText(res_box, -1, _("Layout: ")), wxGBPosition(1, 0), wxGBSpan(1, 1), wxSizerFlags().Center().Left().GetFlags());
	res_sizer->Add(LayoutResX, wxGBPosition(1, 1), wxGBSpan(1, 1), wxRIGHT | wxALIGN_CENTER_VERTICAL | wxEXPAND, 2);
	res_sizer->Add(new wxStaticText(res_box, -1, _(L"\u00D7")), wxGBPosition(1, 2), wxGBSpan(1, 1), wxALIGN_CENTER | wxRIGHT, 2); // U+00D7 multiplication sign
	res_sizer->Add(LayoutResY, wxGBPosition(1, 3), wxGBSpan(1, 1), wxRIGHT | wxALIGN_CENTER_VERTICAL | wxEXPAND, 2);
	res_sizer->Add(LayoutResFromVideo, wxGBPosition(1, 4), wxGBSpan(1, 1), wxALIGN_CENTER_VERTICAL | wxEXPAND);

	YCbCrMatrix = new wxComboBox(res_box, -1, to_wx(c->ass->GetScriptInfo("YCbCr Matrix")),
		 wxDefaultPosition, wxDefaultSize, to_wx(agi::ycbcr::valid_header_strings), wxCB_READONLY);

	wxButton *YCbCrMatrixFromVideo = new wxButton(res_box,-1,_("From video"));
	if (!c->project->VideoProvider())
		YCbCrMatrixFromVideo->Enable(false);
	else
		YCbCrMatrixFromVideo->Bind(wxEVT_BUTTON, &DialogProperties::OnSetYCbCrMatrixFromVideo, this);

	res_sizer->Add(new wxStaticText(res_box, -1, _("YCbCr Matrix:")), wxGBPosition(2, 0), wxGBSpan(1, 1), wxSizerFlags().Center().GetFlags());
	res_sizer->Add(YCbCrMatrix, wxGBPosition(2, 1), wxGBSpan(1, 3), wxSizerFlags(1).Expand().CenterVertical().Border(wxLEFT).GetFlags());
	res_sizer->Add(YCbCrMatrixFromVideo, wxGBPosition(2, 4), wxGBSpan(1, 1), wxSizerFlags().Expand().CenterVertical().GetFlags());

	res_box_sizer->Add(res_sizer, wxSizerFlags().Expand());

	// Colors
	auto color_box_sizer = new wxStaticBoxSizer(wxVERTICAL, &d, _("Colors"));
	wxWindow *color_box = color_box_sizer->GetStaticBox();

	auto make_combo = [&](ColorHeader header) {
		auto const value = agi::ass::GetColorHeader(c->ass->Info, header);
		wxArrayString choices;
		choices.Add("");
		int selection = value.empty() ? 0 : wxNOT_FOUND;
		for (auto choice : agi::ass::GetColorHeaderValues(header)) {
			if (agi::ass::IsSameColorHeader(header, value, choice)) selection = choices.size();
			choices.Add(to_wx(choice));
		}
		// Keep values of other programs
		if (selection == wxNOT_FOUND) {
			selection = choices.size();
			choices.Add(to_wx(value));
		}
		auto combo = new wxComboBox(color_box, -1, "", wxDefaultPosition, wxDefaultSize, choices, wxCB_READONLY);
		combo->SetSelection(selection);
		return combo;
	};
	auto make_text = [&](ColorHeader header, const char *default_value) {
		auto text = new wxTextCtrl(color_box, -1, to_wx(agi::ass::GetColorHeader(c->ass->Info, header)));
		text->SetHint(default_value);
		return text;
	};
	Primaries = make_combo(ColorHeader::Primaries);
	Transfer = make_combo(ColorHeader::Transfer);
	ColorMatch = make_combo(ColorHeader::Match);
	ReferenceWhite = make_text(ColorHeader::ReferenceWhite, "203");
	PeakLuminance = make_text(ColorHeader::PeakLuminance, "1000");
	Transfer->SetToolTip(_("PQ and HLG are for HDR. The colors of signs are HDR then, but those of dialogue aren't."));
	ColorMatch->SetToolTip(_("Video: signs match the colors of a specific video. Generic: the script is for any video, so players convert the colors."));
	ReferenceWhite->SetToolTip(_(L"Luminance of white in SDR, in cd/m\u00B2. The default is 203."));
	PeakLuminance->SetToolTip(_(L"Luminance of the brightest color used by signs, in cd/m\u00B2. Players only need it to show signs for HDR on SDR video. The default is 1000."));

	auto MatchVideo = new wxButton(color_box, -1, _("&Match video"));
	MatchVideo->SetToolTip(_("Set everything for signs which have exactly the same colors as the video, including the YCbCr Matrix"));
	MatchVideo->Enable(!!c->project->VideoProvider());
	MatchVideo->Bind(wxEVT_BUTTON, &DialogProperties::OnMatchVideo, this);

	PeakFromSigns = new wxButton(color_box, -1, _("From &signs"));
	PeakFromSigns->SetToolTip(_("Set the peak luminance to the brightest color which is visible in any sign"));
	PeakFromSigns->Bind(wxEVT_BUTTON, &DialogProperties::OnSetPeakFromSigns, this);
	Transfer->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent &) { UpdatePeakFromSignsButton(); });
	UpdatePeakFromSignsButton();

	auto color_sizer = new wxFlexGridSizer(5, 5, 5);
	color_sizer->AddGrowableCol(1, 1);
	color_sizer->AddGrowableCol(3, 1);
	auto add_color = [&](wxString const& label, wxWindow *control) {
		color_sizer->Add(new wxStaticText(color_box, -1, label), wxSizerFlags().CenterVertical());
		color_sizer->Add(control, wxSizerFlags().Expand());
	};
	add_color(_("Primaries:"), Primaries);
	add_color(_("Transfer function:"), Transfer);
	color_sizer->Add(MatchVideo, wxSizerFlags().Expand());
	add_color(_("Reference white:"), ReferenceWhite);
	add_color(_("Peak luminance:"), PeakLuminance);
	color_sizer->Add(PeakFromSigns, wxSizerFlags().Expand());
	add_color(_("Color match:"), ColorMatch);
	color_box_sizer->Add(color_sizer, wxSizerFlags().Expand());

	// Options
	wxStaticBoxSizer *optionsSizer = new wxStaticBoxSizer(wxHORIZONTAL,&d,_("Options"));
	wxWindow *optionsBox = optionsSizer->GetStaticBox();
	auto optionsGrid = new wxFlexGridSizer(3,2,5,5);
	wxString wrap_opts[] = {
		_("0: Smart wrapping, top line is wider"),
		_("1: End-of-line word wrapping, only \\N breaks"),
		_("2: No word wrapping, both \\n and \\N break"),
		_("3: Smart wrapping, bottom line is wider")
	};
	WrapStyle = new wxComboBox(optionsBox, -1, "", wxDefaultPosition, wxDefaultSize, 4, wrap_opts, wxCB_READONLY);
	WrapStyle->SetSelection(c->ass->GetScriptInfoAsInt("WrapStyle"));
	optionsGrid->Add(new wxStaticText(optionsBox,-1,_("Wrap Style: ")),0,wxALIGN_CENTER_VERTICAL,0);
	optionsGrid->Add(WrapStyle,1,wxEXPAND,0);

	ScaleBorder = new wxCheckBox(optionsBox,-1,_("Scale Border and Shadow"));
	ScaleBorder->SetToolTip(_("Scale border and shadow together with script/render resolution. If this is unchecked, relative border and shadow size will depend on renderer."));
	ScaleBorder->SetValue(boost::iequals(c->ass->GetScriptInfo("ScaledBorderAndShadow"), "yes"));
	optionsGrid->AddSpacer(0);
	optionsGrid->Add(ScaleBorder,1,wxEXPAND,0);
	optionsGrid->AddGrowableCol(1,1);
	optionsSizer->Add(optionsGrid,1,wxEXPAND,0);

	// MainSizer
	wxSizer *MainSizer = new wxBoxSizer(wxVERTICAL);
	MainSizer->Add(TopSizer,0,wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND,5);
	MainSizer->Add(res_box_sizer,0,wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND,5);
	MainSizer->Add(color_box_sizer,0,wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND,5);
	MainSizer->Add(optionsSizer,0,wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND,5);
	MainSizer->Add(ButtonSizer,0,wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND,5);

	d.SetSizerAndFit(MainSizer);
	d.CenterOnParent();
}

void DialogProperties::AddProperty(wxWindow *parent, wxSizer *sizer, wxString const& label, std::string_view property) {
	wxTextCtrl *ctrl = new wxTextCtrl(parent, -1, to_wx(c->ass->GetScriptInfo(property)));
	sizer->Add(new wxStaticText(parent, -1, label), wxSizerFlags().Center().Left());
	sizer->Add(ctrl, wxSizerFlags(1).Expand());
	properties.emplace_back(property, ctrl);
}

void DialogProperties::OnOK(wxCommandEvent &) {
	if (!CheckColors()) return;

	int count = 0;
	for (auto const& prop : properties)
		count += SetInfoIfDifferent(prop.first, from_wx(prop.second->GetValue()));

	count += SetInfoIfDifferent("PlayResX", from_wx(ResX->GetValue()));
	count += SetInfoIfDifferent("PlayResY", from_wx(ResY->GetValue()));
	count += SetInfoIfDifferent("LayoutResX", from_wx(LayoutResX->GetValue()));
	count += SetInfoIfDifferent("LayoutResY", from_wx(LayoutResY->GetValue()));
	count += SetInfoIfDifferent("WrapStyle", std::to_string(WrapStyle->GetSelection()));
	count += SetInfoIfDifferent("ScaledBorderAndShadow", ScaleBorder->GetValue() ? "yes" : "no");
	count += SetInfoIfDifferent("YCbCr Matrix", from_wx(YCbCrMatrix->GetValue()));

	for (auto header : agi::ass::color_headers) {
		// Don't touch values which only look different, like "pq"
		auto const value = GetColorValue(header);
		if (!agi::ass::IsSameColorHeader(header, agi::ass::GetColorHeader(c->ass->Info, header), value))
			count += agi::ass::SetColorHeader(c->ass->Info, header, value);
	}

	if (count) c->ass->Commit(_("property changes"), AssFile::COMMIT_SCRIPTINFO);

	d.EndModal(!!count);
}

int DialogProperties::SetInfoIfDifferent(std::string_view key, std::string_view value) {
	if (c->ass->GetScriptInfo(key) != value) {
		c->ass->SetScriptInfo(key, value);
		return 1;
	}
	return 0;
}

void DialogProperties::OnSetFromVideo(wxCommandEvent &) {
	auto [width, height] = c->project->VideoProvider()->GetDisplayResolution();
	ResX->SetValue(std::to_wstring(width));
	ResY->SetValue(std::to_wstring(height));
}

void DialogProperties::OnSetLayoutResFromVideo(wxCommandEvent &) {
	auto [width, height] = c->project->VideoProvider()->GetDisplayResolution();
	LayoutResX->SetValue(std::to_wstring(width));
	LayoutResY->SetValue(std::to_wstring(height));
}

void DialogProperties::OnSetYCbCrMatrixFromVideo(wxCommandEvent &) {
	auto const provider = c->project->VideoProvider();
	// The matrix of HDR video never matters for colors in scripts
	if (provider->GetColorInfo().IsSupported())
		YCbCrMatrix->SetValue("None");
	else
		YCbCrMatrix->SetValue(to_wx(agi::ycbcr::Header(provider->GetRealColorSpace()).to_best_practice_string()));
}

void DialogProperties::UpdatePeakFromSignsButton() {
	PeakFromSigns->Enable(agi::ass::IsHDRTransfer(GetColorValue(ColorHeader::Transfer)));
}

std::string DialogProperties::GetColorValue(ColorHeader header) const {
	switch (header) {
		case ColorHeader::Primaries:      return from_wx(Primaries->GetValue());
		case ColorHeader::Transfer:       return from_wx(Transfer->GetValue());
		case ColorHeader::Match:          return from_wx(ColorMatch->GetValue());
		case ColorHeader::ReferenceWhite: return from_wx(ReferenceWhite->GetValue());
		case ColorHeader::PeakLuminance:  return from_wx(PeakLuminance->GetValue());
	}
	return "";
}

bool DialogProperties::CheckColors() {
	for (auto header : {ColorHeader::ReferenceWhite, ColorHeader::PeakLuminance}) {
		std::string const value(agi::ass::TrimHeader(GetColorValue(header)));
		if (value.empty() || agi::ass::IsValidColorHeader(header, value) || value == agi::ass::GetColorHeader(c->ass->Info, header))
			continue;
		auto control = header == ColorHeader::ReferenceWhite ? ReferenceWhite : PeakLuminance;
		wxMessageBox(_("A luminance has to be a number above 0, and at most 10000. If there is none, the default is used."),
			_("Invalid luminance"), wxICON_ERROR | wxOK | wxCENTER, &d);
		control->SetFocus();
		return false;
	}

	using agi::ass::GetTransferCode;
	auto const old_transfer = agi::ass::GetColorHeader(c->ass->Info, ColorHeader::Transfer);
	auto const new_transfer = GetColorValue(ColorHeader::Transfer);
	if (GetTransferCode(old_transfer) == GetTransferCode(new_transfer)
		|| !(agi::ass::IsHDRTransfer(old_transfer) || agi::ass::IsHDRTransfer(new_transfer)))
		return true;
	auto const signs = static_cast<int>(GetSigns(c->ass->Info, c->ass->Styles, c->ass->Events).size());
	if (!signs) return true;

	return wxMessageBox(fmt_plural(signs,
		"This script has one sign. Its color won't be converted to the new transfer function, so it will look different. Change it anyway?",
		"This script has %d signs. Their colors won't be converted to the new transfer function, so they will look different. Change it anyway?",
		signs), _("Transfer function"), wxICON_WARNING | wxYES_NO | wxNO_DEFAULT | wxCENTER, &d) == wxYES;
}

void DialogProperties::OnMatchVideo(wxCommandEvent &evt) {
	auto const provider = c->project->VideoProvider();
	if (provider->IsDolbyVisionOnly()) {
		wxMessageBox(_("This video only contains a picture for Dolby Vision (profile 5). Aegisub can't show its real colors, so signs can't match them."),
			_("Dolby Vision video"), wxICON_WARNING | wxOK | wxCENTER, &d);
		return;
	}

	auto const color_info = provider->GetColorInfo();
	auto const headers = agi::ass::GetHeadersForVideo(color_info);
	if (headers.is_hdr && !color_info.IsSupported()) {
		wxMessageBox(_("This HDR video uses a color matrix which Aegisub can't show accurately, so signs can't match its colors."),
			_("Unsupported HDR video"), wxICON_WARNING | wxOK | wxCENTER, &d);
		return;
	}

	Primaries->SetValue(to_wx(headers.primaries));
	Transfer->SetValue(to_wx(headers.transfer));
	ColorMatch->SetValue("Video");
	UpdatePeakFromSignsButton();
	OnSetYCbCrMatrixFromVideo(evt);
}

void DialogProperties::OnSetPeakFromSigns(wxCommandEvent &) {
	auto const transfer = GetColorValue(ColorHeader::Transfer);
	auto const peak = GetPeakLuminanceOfSigns(c->ass->Info, c->ass->Styles, c->ass->Events,
		agi::ass::GetPrimariesCode(GetColorValue(ColorHeader::Primaries), transfer), agi::ass::GetTransferCode(transfer));
	if (peak)
		PeakLuminance->SetValue(to_wx(agi::ass::FormatPeakLuminance(*peak)));
	else
		wxMessageBox(_("There are no visible signs in this script, so the peak luminance stays the same."),
			_("Peak luminance"), wxICON_INFORMATION | wxOK | wxCENTER, &d);
}
}

void ShowPropertiesDialog(agi::Context *c) {
	DialogProperties(c).ShowModal();
}
