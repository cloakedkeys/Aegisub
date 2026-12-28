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

#include <libaegisub/ass/color_header.h>

#include <ass_info.h>
#include <libaegisub/hdr.h>

#include <libass_helper.h>
#include <main.h>

#include <limits>
#include <random>

using namespace agi::ass;

namespace {
const auto Primaries = ColorHeader::Primaries;
const auto Transfer = ColorHeader::Transfer;
const auto Match = ColorHeader::Match;
const auto White = ColorHeader::ReferenceWhite;
const auto Peak = ColorHeader::PeakLuminance;

using Lines = std::vector<AssInfo>;

std::string to_string(Lines const& lines) {
	std::string str;
	for (auto const& line : lines) str += line.GetEntryData() + "\n";
	return str;
}

/// What libass makes of the headers
struct LibassHeaders {
	int primaries, transfer, match;
	double white, peak;
	bool operator==(LibassHeaders const&) const = default;
};

LibassHeaders read(Lines const& lines) {
	std::string const script = "[Script Info]\n" + to_string(lines) + "[V4+ Styles]\n";
	auto library = test_libass::MakeSilentLibrary();
	test_libass::TrackPtr track(ass_read_memory(library.get(), const_cast<char *>(script.data()), script.size(), nullptr));
	return {track->ColorPrimaries, track->TransferFunction, track->ColorMatch, track->ReferenceWhite, track->PeakLuminance};
}

std::string headers_for(int primaries, int transfer) {
	agi::hdr::ColorInfo color;
	color.primaries = primaries;
	color.transfer = transfer;
	auto const headers = GetHeadersForVideo(color);
	return std::string(headers.primaries) + "|" + std::string(headers.transfer) + (headers.is_hdr ? "|HDR" : "");
}
}

TEST(lagi_color_header, values_of_libass) {
	auto get = [](ColorHeader header, std::string_view value) {
		auto const result = read({AssInfo(GetColorHeaderKey(header), value)});
		return header == Primaries ? result.primaries : header == Transfer ? result.transfer : result.match;
	};
	for (auto header : {Primaries, Transfer, Match}) {
		int number = 2;
		for (auto value : GetColorHeaderValues(header))
			EXPECT_EQ(number++, get(header, value)) << value;
		EXPECT_EQ(header == Match ? 4 : header == Primaries ? 7 : 8, number);
	}

	for (auto value : {"pq", " PQ\t", "Pq", "P Q", "PQ2", "P", "", " ", "HLG", "\"PQ\""})
		EXPECT_EQ(get(Transfer, value) > 1, IsValidColorHeader(Transfer, value)) << value;
	for (auto value : {"203", "203.5", " 203 ", "+203", "1e3", "1E+3", ".5", "5.", "0", "-0", "-1", "10000", "10000.01", "1e5", "1e-400",
			"nan", "inf", "0x10", "203 nits", "203,5", "", " ", ".", "e", "1 2", "--1"}) {
		bool const is_valid = read({AssInfo("Peak Luminance", value)}).peak > 0;
		EXPECT_EQ(is_valid, IsValidColorHeader(Peak, value)) << value;
		EXPECT_EQ(is_valid, IsValidColorHeader(White, value)) << value;
	}
}

TEST(lagi_color_header, same_value) {
	EXPECT_TRUE(IsSameColorHeader(Transfer, "PQ", " pq"));
	EXPECT_FALSE(IsSameColorHeader(Transfer, "PQ", "HLG"));
	EXPECT_FALSE(IsSameColorHeader(Transfer, "PQ", ""));
	EXPECT_TRUE(IsSameColorHeader(Peak, "1000", "1e3 "));
	EXPECT_FALSE(IsSameColorHeader(Peak, "1000", "1001"));
	EXPECT_FALSE(IsSameColorHeader(Peak, "invalid", "other"));
	EXPECT_TRUE(IsSameColorHeader(Peak, "invalid", "invalid"));
	EXPECT_TRUE(IsSameColorHeader(Peak, "", " "));
}

TEST(lagi_color_header, get_and_set) {
	Lines lines;
	EXPECT_EQ("", GetColorHeader(lines, Transfer));
	EXPECT_FALSE(HasColorHeaders(lines));
	EXPECT_FALSE(SetColorHeader(lines, Transfer, ""));
	EXPECT_TRUE(SetColorHeader(lines, Transfer, " PQ "));
	EXPECT_FALSE(SetColorHeader(lines, Transfer, "PQ"));
	EXPECT_TRUE(HasColorHeaders(lines));
	EXPECT_EQ("Transfer Function: PQ\n", to_string(lines));

	// Other names are something else, and stay
	lines = {{"transfer function", "SDR"}, {"Transfer Function ", "SDR"}, {"Title", "x"}};
	EXPECT_EQ("", GetColorHeader(lines, Transfer));
	EXPECT_TRUE(SetColorHeader(lines, Transfer, "HLG"));
	EXPECT_EQ("transfer function: SDR\nTransfer Function : SDR\nTitle: x\nTransfer Function: HLG\n", to_string(lines));

	// The last one wins, also if it's empty
	lines = {{"Peak Luminance", "1000"}, {"Title", "x"}, {"Peak Luminance", " 500 "}, {"Color Match", "Video"}};
	EXPECT_EQ("500", GetColorHeader(lines, Peak));
	EXPECT_FALSE(SetColorHeader(lines, Peak, "500"));
	EXPECT_TRUE(SetColorHeader(lines, Peak, "400"));
	EXPECT_EQ("Peak Luminance: 1000\nTitle: x\nPeak Luminance: 400\nColor Match: Video\n", to_string(lines));
	EXPECT_TRUE(SetColorHeader(lines, Peak, ""));
	EXPECT_EQ("Title: x\nColor Match: Video\n", to_string(lines));

	lines = {{"Color Match", "Generic"}, {"Color Match", ""}};
	EXPECT_EQ("", GetColorHeader(lines, Match));
	EXPECT_FALSE(HasColorHeaders(lines));
}

// Whatever is in the script, libass has to see what was set
TEST(lagi_color_header, random_as_in_libass) {
	std::mt19937 rng(1);
	auto pick = [&](auto const& list) { return std::string(list[rng() % list.size()]); };
	std::vector<std::string> const keys{"Color Primaries", "Transfer Function", "Color Match", "Reference White", "Peak Luminance",
		"color primaries", "Transfer function", "Color Match ", "Title", "YCbCr Matrix"};
	std::vector<std::string> const values{"BT.2020", "bt.709", "PQ", "hlg", "SDR", "Video", "Generic", "203", "1e3", "-1", "", "x", "PQ "};
	for (int i = 0; i < 2000; ++i) {
		Lines lines;
		for (int j = rng() % 8; j > 0; --j) lines.emplace_back(pick(keys), pick(values));
		auto const header = color_headers[rng() % color_headers.size()];
		std::string const value = pick(values);

		// Without all lines with this header, but with the new value
		Lines expected{lines};
		std::erase_if(expected, [&](AssInfo const& line) { return line.Key() == GetColorHeaderKey(header); });
		expected.emplace_back(GetColorHeaderKey(header), value);

		std::string const old_value = GetColorHeader(lines, header), old_lines = to_string(lines);
		EXPECT_EQ(old_value != TrimHeader(value), SetColorHeader(lines, header, value));
		ASSERT_EQ(read(expected), read(lines)) << old_lines << GetColorHeaderKey(header) << " = " << value;
		if (old_value == TrimHeader(value)) {
			ASSERT_EQ(old_lines, to_string(lines));
		}
	}
}

TEST(lagi_color_header, codes) {
	EXPECT_EQ(9, GetPrimariesCode("bt.2020", "SDR"));
	EXPECT_EQ(1, GetPrimariesCode("BT.709", "PQ"));
	EXPECT_EQ(12, GetPrimariesCode("Display P3", ""));
	EXPECT_EQ(6, GetPrimariesCode("BT.601-525", ""));
	EXPECT_EQ(5, GetPrimariesCode("BT.601-625", ""));
	// Defaults of players
	EXPECT_EQ(9, GetPrimariesCode("", "PQ"));
	EXPECT_EQ(9, GetPrimariesCode("unknown", "HLG"));
	EXPECT_EQ(1, GetPrimariesCode("", ""));
	EXPECT_EQ(1, GetPrimariesCode("", "SDR"));

	EXPECT_EQ(16, GetTransferCode("pq"));
	EXPECT_EQ(18, GetTransferCode("HLG"));
	EXPECT_EQ(8, GetTransferCode("Linear"));
	for (auto value : {"", "SDR", "BT.1886", "sRGB", "unknown"}) {
		EXPECT_EQ(13, GetTransferCode(value)) << value;
		EXPECT_FALSE(IsHDRTransfer(value)) << value;
	}
	EXPECT_TRUE(IsHDRTransfer("PQ"));
	EXPECT_TRUE(IsHDRTransfer("hlg"));
	EXPECT_FALSE(IsHDRTransfer("Linear"));
}

TEST(lagi_color_header, reference_white) {
	EXPECT_EQ(203, GetReferenceWhite(""));
	EXPECT_EQ(100, GetReferenceWhite(" 100 "));
	EXPECT_EQ(203, GetReferenceWhite("invalid"));
	EXPECT_EQ(203, GetReferenceWhite("0"));
	EXPECT_EQ(1, GetReferenceWhite("0.001"));
}

TEST(lagi_color_header, headers_for_video) {
	EXPECT_EQ("BT.2020|PQ|HDR", headers_for(9, 16));
	EXPECT_EQ("BT.2020|HLG|HDR", headers_for(9, 18));
	EXPECT_EQ("Display P3|PQ|HDR", headers_for(12, 16));
	EXPECT_EQ("BT.2020|SDR", headers_for(9, 14));
	EXPECT_EQ("BT.2020|SDR", headers_for(9, 1));
	EXPECT_EQ("BT.709|SDR", headers_for(1, 1));
	EXPECT_EQ("BT.709|SDR", headers_for(1, 13));
	EXPECT_EQ("BT.601-525|SDR", headers_for(6, 6));
	EXPECT_EQ("BT.601-525|SDR", headers_for(7, 7));
	EXPECT_EQ("BT.601-625|SDR", headers_for(5, 5));

	// HDR which isn't specified is most likely BT.2020. Others have to be converted.
	EXPECT_EQ("BT.2020|PQ|HDR", headers_for(2, 16));
	EXPECT_EQ("BT.2020|PQ|HDR", headers_for(11, 16));
	// Nothing is claimed for SDR
	EXPECT_EQ("|", headers_for(2, 2));
	EXPECT_EQ("|SDR", headers_for(4, 4));
	EXPECT_EQ("BT.709|", headers_for(1, 2));
}

TEST(lagi_color_header, format_peak) {
	EXPECT_EQ("1000", FormatPeakLuminance(1000));
	EXPECT_EQ("1000", FormatPeakLuminance(1000.0001));
	EXPECT_EQ("1001", FormatPeakLuminance(1000.1));
	EXPECT_EQ("766", FormatPeakLuminance(765.4));
	EXPECT_EQ("10000", FormatPeakLuminance(10000.001));
	// 0, negative, and NaN would be invalid
	EXPECT_EQ("1", FormatPeakLuminance(0));
	EXPECT_EQ("1", FormatPeakLuminance(0.3));
	EXPECT_EQ("1", FormatPeakLuminance(-5));
	EXPECT_EQ("1", FormatPeakLuminance(std::numeric_limits<double>::quiet_NaN()));
	EXPECT_EQ("10000", FormatPeakLuminance(std::numeric_limits<double>::infinity()));
}
