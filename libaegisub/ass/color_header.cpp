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

#include "libaegisub/ass/color_header.h"

#include "libaegisub/hdr.h"
#include "libaegisub/util.h"

#include <boost/algorithm/string/predicate.hpp>

#include <algorithm>
#include <cmath>

namespace {
struct Value {
	std::string_view name;
	/// Number used by ITU-T H.273
	int code;
};

constexpr Value primaries_values[] = {
	{"BT.709", 1},
	{"BT.2020", 9},
	{"Display P3", 12},
	{"BT.601-525", 6},
	{"BT.601-625", 5},
};

constexpr Value transfer_values[] = {
	{"SDR", agi::hdr::TRANSFER_SRGB}, // All curves for SDR count as the same
	{"BT.1886", agi::hdr::TRANSFER_SRGB},
	{"sRGB", agi::hdr::TRANSFER_SRGB},
	{"PQ", agi::hdr::TRANSFER_PQ},
	{"HLG", agi::hdr::TRANSFER_HLG},
	{"Linear", agi::hdr::TRANSFER_LINEAR},
};

template<size_t N>
const Value *find(Value const (&values)[N], std::string_view name) {
	auto it = std::find_if(std::begin(values), std::end(values),
		[&](Value const& value) { return boost::iequals(value.name, name); });
	return it == std::end(values) ? nullptr : it;
}

template<size_t N>
std::vector<std::string_view> names(Value const (&values)[N]) {
	std::vector<std::string_view> result;
	for (auto const& value : values) result.push_back(value.name);
	return result;
}

std::optional<double> parse_luminance(std::string_view value) {
	double luminance;
	if (!agi::util::try_parse(value, &luminance) || !(luminance > 0 && luminance <= 10000)) return {};
	return luminance;
}
}

namespace agi::ass {
std::string_view GetColorHeaderKey(ColorHeader header) {
	switch (header) {
		case ColorHeader::Primaries:      return "Color Primaries";
		case ColorHeader::Transfer:       return "Transfer Function";
		case ColorHeader::Match:          return "Color Match";
		case ColorHeader::ReferenceWhite: return "Reference White";
		case ColorHeader::PeakLuminance:  return "Peak Luminance";
	}
	return {};
}

std::vector<std::string_view> GetColorHeaderValues(ColorHeader header) {
	switch (header) {
		case ColorHeader::Primaries: return names(primaries_values);
		case ColorHeader::Transfer:  return names(transfer_values);
		case ColorHeader::Match:     return {"Video", "Generic"};
		default:                     return {};
	}
}

bool IsValidColorHeader(ColorHeader header, std::string_view value) {
	value = TrimHeader(value);
	if (header == ColorHeader::ReferenceWhite || header == ColorHeader::PeakLuminance)
		return parse_luminance(value).has_value();
	auto const values = GetColorHeaderValues(header);
	return std::any_of(values.begin(), values.end(), [&](std::string_view v) { return boost::iequals(v, value); });
}

bool IsSameColorHeader(ColorHeader header, std::string_view a, std::string_view b) {
	a = TrimHeader(a);
	b = TrimHeader(b);
	if (header == ColorHeader::ReferenceWhite || header == ColorHeader::PeakLuminance)
		return a == b || (parse_luminance(a) && parse_luminance(a) == parse_luminance(b));
	return boost::iequals(a, b);
}

bool IsHDRTransfer(std::string_view transfer) {
	int const code = GetTransferCode(transfer);
	return code == hdr::TRANSFER_PQ || code == hdr::TRANSFER_HLG;
}

int GetPrimariesCode(std::string_view primaries, std::string_view transfer) {
	auto value = find(primaries_values, TrimHeader(primaries));
	return value ? value->code : IsHDRTransfer(transfer) ? 9 : 1;
}

int GetTransferCode(std::string_view transfer) {
	auto value = find(transfer_values, TrimHeader(transfer));
	return value ? value->code : hdr::TRANSFER_SRGB;
}

double GetReferenceWhite(std::string_view value) {
	return std::max(parse_luminance(TrimHeader(value)).value_or(203), 1.);
}

VideoHeaders GetHeadersForVideo(hdr::ColorInfo const& color) {
	VideoHeaders headers{};
	// Both have the same primaries
	int const primaries = color.primaries == 7 ? 6 : color.primaries;
	for (auto const& value : primaries_values) {
		if (value.code == primaries) headers.primaries = value.name;
	}

	switch (color.transfer) {
		case hdr::TRANSFER_PQ:     headers.transfer = "PQ"; break;
		case hdr::TRANSFER_HLG:    headers.transfer = "HLG"; break;
		case hdr::TRANSFER_LINEAR: headers.transfer = "Linear"; break;
		case 0: case 2: case 3:    break; // unspecified or reserved
		default:                   headers.transfer = "SDR"; break;
	}

	headers.is_hdr = IsHDRTransfer(headers.transfer);
	// All others fit into BT.2020, so players only have to convert the colors
	if (headers.is_hdr && headers.primaries.empty())
		headers.primaries = "BT.2020";
	return headers;
}

std::string FormatPeakLuminance(double luminance) {
	// Don't round up because of tiny errors
	return std::to_string(static_cast<int>(std::clamp(std::ceil(luminance - 0.01), 1., 10000.)));
}

std::string_view TrimHeader(std::string_view value) {
	auto start = value.find_first_not_of(" \t");
	if (start == value.npos) return {};
	return value.substr(start, value.find_last_not_of(" \t") - start + 1);
}
}
