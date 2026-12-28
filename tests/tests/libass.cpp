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

#include <libass_helper.h>
#include <main.h>
#include <util.h>

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

// Aegisub needs the fork from subprojects/libass.wrap

TEST(lagi_libass, library_matches_header) {
	EXPECT_EQ(LIBASS_VERSION, ass_library_version());
}

TEST(lagi_libass, hdr_script) {
	auto library = test_libass::MakeSilentLibrary();
	ASSERT_NE(nullptr, library);
	test_libass::RendererPtr renderer(ass_renderer_init(library.get()));
	ASSERT_NE(nullptr, renderer);
	test_libass::CompositorPtr compositor(ass_compositor_new(renderer.get(), ASS_PIXFMT_RGBA16));
	EXPECT_NE(nullptr, compositor);

	std::string script = "[Script Info]\nColor Primaries: BT.2020\nTransfer Function: PQ\n[V4+ Styles]\n";
	test_libass::TrackPtr track(ass_read_memory(library.get(), script.data(), script.size(), nullptr));
	ASSERT_NE(nullptr, track);
	EXPECT_EQ(ASS_PRIMARIES_BT2020, track->ColorPrimaries);
	EXPECT_EQ(ASS_TRANSFER_PQ, track->TransferFunction);

	// The peak of 1000 cd/m^2 becomes white
	float color[3] = {0.7518f, 0.7518f, 0.7518f};
	ass_track_color_to_sdr(track.get(), color);
	for (float component : color)
		EXPECT_NEAR(1, component, 0.001);
}

// The emoji fonts of macOS and many Linux distributions consist of PNG images.
// Without libpng, FreeType can't load any of these glyphs.
TEST(lagi_libass, png_fonts) {
	// compare/test/color/sbix.ttf of libass
	std::ifstream file(util::test_data_dir() / "fonts" / "sbix.ttf", std::ios::binary);
	std::string font((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	ASSERT_FALSE(font.empty());

	auto library = test_libass::MakeSilentLibrary();
	ASSERT_NE(nullptr, library);
	ass_add_font(library.get(), "sbix.ttf", font.data(), font.size());
	test_libass::RendererPtr renderer(ass_renderer_init(library.get()));
	ASSERT_NE(nullptr, renderer);
	ass_set_frame_size(renderer.get(), 100, 100);
	ass_set_storage_size(renderer.get(), 100, 100);
	ass_set_fonts(renderer.get(), nullptr, nullptr, ASS_FONTPROVIDER_NONE, nullptr, 0);
	test_libass::CompositorPtr compositor(ass_compositor_new(renderer.get(), ASS_PIXFMT_RGBA8));
	ASSERT_NE(nullptr, compositor);

	std::string script = "[Script Info]\nPlayResX: 100\nPlayResY: 100\n[V4+ Styles]\n"
		"Format: Name, Fontname, Fontsize, PrimaryColour, Alignment\n"
		"Style: Default,Test SBIX,80,&H00FFFFFF,7\n[Events]\n"
		"Format: Layer, Start, End, Style, Text\n"
		"Dialogue: 0,0:00:00.00,0:00:01.00,Default,\xF0\x9F\x98\x80\n";
	test_libass::TrackPtr track(ass_read_memory(library.get(), script.data(), script.size(), nullptr));
	ASSERT_NE(nullptr, track);
	ASSERT_EQ(0, ass_track_set_feature(track.get(), ASS_FEATURE_COLOR_GLYPHS, 1));

	int colored = 0;
	test_libass::FramePtr frame(ass_compositor_render(compositor.get(), track.get(), 0, nullptr));
	ASSERT_NE(nullptr, frame);
	for (ASS_Region const *region = frame->regions; region; region = region->next) {
		auto row = static_cast<unsigned char const *>(region->bitmap);
		for (int y = 0; y < region->h; ++y, row += region->stride) {
			for (int x = 0; x < region->w; ++x)
				colored += std::abs(row[4 * x] - row[4 * x + 2]) > 50;
		}
	}
	EXPECT_LT(1000, colored);
}
