	// Copyright (c) 2012, Thomas Goyne <plorkyeran@aegisub.org>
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
// $Id$

#include <libaegisub/color.h>

#include <main.h>
#include <util.h>

class lagi_color : public libagi {
};

namespace agi {
	::std::ostream& operator<<(::std::ostream& os, Color const& c) {
		return os << "agi::Color(" << (int)c.r << "," << (int)c.g << "," << (int)c.b << "," << (int)c.a << ")";
	}
}


TEST(lagi_color, hex) {
	EXPECT_EQ(agi::Color(0, 0, 0), agi::Color("#000"));
	EXPECT_EQ(agi::Color(0, 0, 0), agi::Color("#000000"));
	EXPECT_EQ(agi::Color(255, 255, 255), agi::Color("#FFFFFF"));
	EXPECT_EQ(agi::Color(255, 255, 255), agi::Color("#FFF"));
	EXPECT_EQ(agi::Color(255, 0, 127), agi::Color("#FF007F"));
	EXPECT_EQ(agi::Color(16, 32, 48), agi::Color("#102030"));

	EXPECT_EQ("#000000", agi::Color(0, 0, 0).GetHexFormatted());
	EXPECT_EQ("#FFFFFF", agi::Color(255, 255, 255).GetHexFormatted());
	EXPECT_EQ("#FF007F", agi::Color(255, 0, 127).GetHexFormatted());
	EXPECT_EQ("#102030", agi::Color(16, 32, 48).GetHexFormatted());
}

TEST(lagi_color, hex_rgba) {
	EXPECT_EQ("#00000000", agi::Color(0, 0, 0, 0).GetHexFormatted(true));
	EXPECT_EQ("#FFFFFFFF", agi::Color(255, 255, 255, 255).GetHexFormatted(true));
	EXPECT_EQ("#FF007F20", agi::Color(255, 0, 127, 32).GetHexFormatted(true));
	EXPECT_EQ("#10203040", agi::Color(16, 32, 48, 64).GetHexFormatted(true));
}

TEST(lagi_color, rgb) {
	EXPECT_EQ(agi::Color(0, 0, 0), agi::Color("rgb(0, 0, 0)"));
	EXPECT_EQ(agi::Color(255, 255, 255), agi::Color("rgb(255, 255, 255)"));
	EXPECT_EQ(agi::Color(255, 255, 255), agi::Color("rgb(255,255,255)"));
	EXPECT_EQ(agi::Color(255, 0, 127), agi::Color("rgb(255, 0, 127)"));
	EXPECT_EQ(agi::Color(16, 32, 48), agi::Color("rgb(  16  , 32  , 48  )"));
	EXPECT_EQ(agi::Color(16, 32, 48, 64), agi::Color("rgba(  16  , 32  , 48  , 64  )"));

	EXPECT_EQ("rgb(0, 0, 0)", agi::Color(0, 0, 0).GetRgbFormatted());
	EXPECT_EQ("rgb(255, 255, 255)", agi::Color(255, 255, 255).GetRgbFormatted());
	EXPECT_EQ("rgb(255, 0, 127)", agi::Color(255, 0, 127).GetRgbFormatted());
	EXPECT_EQ("rgb(16, 32, 48)", agi::Color(16, 32, 48).GetRgbFormatted());
	EXPECT_EQ("rgba(16, 32, 48, 64)", agi::Color(16, 32, 48, 64).GetRgbFormatted());
}

TEST(lagi_color, ass_ovr) {
	EXPECT_EQ(agi::Color(255, 255, 255), agi::Color("&HFFFFFF"));
	EXPECT_EQ(agi::Color(255, 255, 255), agi::Color("&HFFFFFF&"));
	EXPECT_EQ(agi::Color(255, 255, 255), agi::Color("&hFFFFFF&"));
	EXPECT_EQ(agi::Color(255, 255, 255), agi::Color("HFFFFFF"));
	EXPECT_EQ(agi::Color(255, 255, 255), agi::Color("hFFFFFF"));
	EXPECT_EQ(agi::Color(255, 255, 255), agi::Color("FFFFFF"));
	EXPECT_EQ(agi::Color(48, 32, 16), agi::Color("&H102030&"));

	EXPECT_EQ("&H000000&", agi::Color().GetAssOverrideFormatted());
	EXPECT_EQ("&HFFFFFF&", agi::Color(255, 255, 255).GetAssOverrideFormatted());
	EXPECT_EQ("&H030201&", agi::Color(1, 2, 3).GetAssOverrideFormatted());
	EXPECT_EQ("&H030201&", agi::Color(1, 2, 3, 4).GetAssOverrideFormatted());
}

TEST(lagi_color, ass_style) {
	EXPECT_EQ(agi::Color(255, 255, 255, 255), agi::Color("&HFFFFFFFF"));
	EXPECT_EQ(agi::Color(255, 255, 255, 255), agi::Color("&HFFFFFFFF&"));
	EXPECT_EQ(agi::Color(255, 255, 255, 255), agi::Color("&hFFFFFFFF&"));
	EXPECT_EQ(agi::Color(255, 255, 255, 255), agi::Color("HFFFFFFFF"));
	EXPECT_EQ(agi::Color(255, 255, 255, 255), agi::Color("hFFFFFFFF"));
	EXPECT_EQ(agi::Color(255, 255, 255, 255), agi::Color("FFFFFFFF"));
	EXPECT_EQ(agi::Color(4, 3, 2, 1), agi::Color("&H01020304&"));

	EXPECT_EQ("&H00000000", agi::Color().GetAssStyleFormatted());
	EXPECT_EQ("&H00FFFFFF", agi::Color(255, 255, 255).GetAssStyleFormatted());
	EXPECT_EQ("&H00030201", agi::Color(1, 2, 3).GetAssStyleFormatted());
	EXPECT_EQ("&H04030201", agi::Color(1, 2, 3, 4).GetAssStyleFormatted());
}

TEST(lagi_color, ssa) {
	EXPECT_EQ(agi::Color(255, 255, 255), agi::Color("16777215"));
	EXPECT_EQ(agi::Color(255, 255, 255, 255), agi::Color("-1"));
	EXPECT_EQ(agi::Color(127, 0, 255), agi::Color("16711807"));
	EXPECT_EQ(agi::Color(48, 32, 16), agi::Color("1056816"));

	EXPECT_EQ("0", agi::Color(0, 0, 0).GetSsaFormatted());
	EXPECT_EQ("16777215", agi::Color(255, 255, 255).GetSsaFormatted());
	EXPECT_EQ("16711807", agi::Color(127, 0, 255).GetSsaFormatted());
	EXPECT_EQ("1056816", agi::Color(48, 32, 16).GetSsaFormatted());
}

TEST(lagi_color, color16_parse) {
	using agi::Color16;
	const Color16 color(0xC056, 0xA034, 0x8012);
	for (auto str : {"&H8012A034C056&", "&h8012a034c056&", "&H8012A034C056", "8012A034C056&", "8012A034C056"})
		EXPECT_EQ(color, Color16::Parse(str)) << str;
	for (auto str : {"", "&H&", "&H80A0C0&", "&H8012A034C05&", "&H8012A034C0567&", "&H8012A034C05G&", "&H8012A034C056&&",
			" &H8012A034C056&", "&H8012A034C056& ", "&H 012A034C056&", "&H-012A034C056&", "&H+012A034C056&", "&H0x12A034C056&",
			"&&H8012A034C056&", "H8012A034C056&"})
		EXPECT_EQ(std::nullopt, Color16::Parse(str)) << str;
}

TEST(lagi_color, color16_convert) {
	using agi::Color16;
	EXPECT_EQ("&H8012A034C056&", Color16(0xC056, 0xA034, 0x8012).GetAssFormatted());
	EXPECT_EQ("&H00000001FFFF&", Color16(0xFFFF, 1, 0).GetAssFormatted());
	EXPECT_EQ(agi::Color(0xC0, 0xA0, 0x80, 0x12), Color16(0xC056, 0xA034, 0x8012).ToColor(0x12));

	for (int i = 0; i < 256; ++i) {
		const unsigned char c = i;
		EXPECT_EQ(Color16(i * 257, 0, 0xFFFF), Color16(agi::Color(c, 0, 255, 7)));
		EXPECT_EQ(agi::Color(c, 0, 255), Color16(agi::Color(c, 0, 255, 7)).ToColor());
	}

	// Always the closest one
	for (int i = 0; i < 65536; ++i) {
		const int c = Color16(i, 0, 0).ToColor().r;
		ASSERT_LE(std::abs(i - c * 257), 128) << i;
		ASSERT_EQ(Color16(i, i, i), Color16::Parse(Color16(i, i, i).GetAssFormatted()));
	}
}
