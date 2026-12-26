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

#include <main.h>
#include <util.h>

#include <ass/ass.h>

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

// Aegisub needs the fork from subprojects/libass.wrap

TEST(lagi_libass, library_matches_header) {
	EXPECT_EQ(LIBASS_VERSION, ass_library_version());
}

TEST(lagi_libass, hdr_script) {
	ASS_Library *library = ass_library_init();
	ASSERT_NE(nullptr, library);
	ass_set_message_cb(library, [](int, const char *, va_list, void *) { }, nullptr);
	ASS_Renderer *renderer = ass_renderer_init(library);
	ASSERT_NE(nullptr, renderer);
	ASS_Compositor *compositor = ass_compositor_new(renderer, ASS_PIXFMT_RGBA16);
	EXPECT_NE(nullptr, compositor);

	std::string script = "[Script Info]\nColor Primaries: BT.2020\nTransfer Function: PQ\n[V4+ Styles]\n";
	ASS_Track *track = ass_read_memory(library, script.data(), script.size(), nullptr);
	ASSERT_NE(nullptr, track);
	EXPECT_EQ(ASS_PRIMARIES_BT2020, track->ColorPrimaries);
	EXPECT_EQ(ASS_TRANSFER_PQ, track->TransferFunction);

	// The peak of 1000 cd/m^2 becomes white
	float color[3] = {0.7518f, 0.7518f, 0.7518f};
	ass_track_color_to_sdr(track, color);
	for (float component : color)
		EXPECT_NEAR(1, component, 0.001);

	ass_free_track(track);
	ass_compositor_free(compositor);
	ass_renderer_done(renderer);
	ass_library_done(library);
}

// The emoji fonts of macOS and many Linux distributions consist of PNG images.
// Without libpng, FreeType can't load any of these glyphs.
TEST(lagi_libass, png_fonts) {
	// compare/test/color/sbix.ttf of libass
	std::ifstream file(util::test_data_dir() / "fonts" / "sbix.ttf", std::ios::binary);
	std::string font((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	ASSERT_FALSE(font.empty());

	ASS_Library *library = ass_library_init();
	ASSERT_NE(nullptr, library);
	ass_set_message_cb(library, [](int, const char *, va_list, void *) { }, nullptr);
	ass_add_font(library, "sbix.ttf", font.data(), font.size());
	ASS_Renderer *renderer = ass_renderer_init(library);
	ASSERT_NE(nullptr, renderer);
	ass_set_frame_size(renderer, 100, 100);
	ass_set_storage_size(renderer, 100, 100);
	ass_set_fonts(renderer, nullptr, nullptr, ASS_FONTPROVIDER_NONE, nullptr, 0);
	ASS_Compositor *compositor = ass_compositor_new(renderer, ASS_PIXFMT_RGBA8);
	ASSERT_NE(nullptr, compositor);

	std::string script = "[Script Info]\nPlayResX: 100\nPlayResY: 100\n[V4+ Styles]\n"
		"Format: Name, Fontname, Fontsize, PrimaryColour, Alignment\n"
		"Style: Default,Test SBIX,80,&H00FFFFFF,7\n[Events]\n"
		"Format: Layer, Start, End, Style, Text\n"
		"Dialogue: 0,0:00:00.00,0:00:01.00,Default,\xF0\x9F\x98\x80\n";
	ASS_Track *track = ass_read_memory(library, script.data(), script.size(), nullptr);
	ASSERT_NE(nullptr, track);
	ASSERT_EQ(0, ass_track_set_feature(track, ASS_FEATURE_COLOR_GLYPHS, 1));

	int colored = 0;
	ASS_Frame const *frame = ass_compositor_render(compositor, track, 0, nullptr);
	ASSERT_NE(nullptr, frame);
	for (ASS_Region const *region = frame->regions; region; region = region->next) {
		auto row = static_cast<unsigned char const *>(region->bitmap);
		for (int y = 0; y < region->h; ++y, row += region->stride) {
			for (int x = 0; x < region->w; ++x)
				colored += std::abs(row[4 * x] - row[4 * x + 2]) > 50;
		}
	}
	EXPECT_LT(1000, colored);

	ass_frame_unref(frame);
	ass_free_track(track);
	ass_compositor_free(compositor);
	ass_renderer_done(renderer);
	ass_library_done(library);
}
