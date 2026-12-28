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

#include "include/aegisub/subtitles_provider.h"
#include "options.h"
#include "subtitles_provider_libass.h"
#include "video_frame.h"

#include <libaegisub/background_runner.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>

// Only needed for linking compat.cpp
agi::MRUManager *config::mru = nullptr;

// These tests use the fonts of the system, like the preview

namespace {
struct Runner final : agi::BackgroundRunner {
	struct Sink final : agi::ProgressSink {
		void SetIndeterminate() override { }
		void SetTitle(std::string const&) override { }
		void SetMessage(std::string const&) override { }
		void SetProgress(int64_t, int64_t) override { }
		void Log(std::string const&) override { }
		bool IsCancelled() override { return false; }
	};

	void Run(std::function<void (agi::ProgressSink *)> task) override {
		Sink sink;
		task(&sink);
	}
};

#define EMOJI "\xF0\x9F\x98\x80"

constexpr int width = 200, height = 100;
using Color = std::array<int, 3>;

class SubtitlesProviderTest : public ::testing::Test {
protected:
	/// One for all tests, as switching between scripts and videos has to work as well
	static std::unique_ptr<SubtitlesProvider> provider;
	static Runner runner;

	static void SetUpTestSuite() {
		libass::CacheFonts();
		provider = libass::Create("", &runner);
	}

	static void TearDownTestSuite() { provider.reset(); }

	static bool HasSystemFonts() {
		auto const frame = Draw("", "Text", SDRFrame());
		return !std::ranges::all_of(frame.data, [](int value) { return value == 0x60 || value == 0; });
	}

	static VideoFrame SDRFrame(int primaries = 1) {
		VideoFrame frame{std::vector<unsigned char>(width * height * 4, 0x60), width, height, width * 4, false, {}, {}};
		frame.color.primaries = primaries;
		return frame;
	}

	static std::string Script(std::string const& headers, std::string const& text) {
		return "[Script Info]\nPlayResX: 200\nPlayResY: 100\n" + headers + "\n[V4+ Styles]\n"
			"Format: Name, Fontname, Fontsize, PrimaryColour, Alignment\n"
			"Style: Default,Arial,60,&H00FFFFFF,7\n[Events]\n"
			"Format: Layer, Start, End, Style, Text\n"
			"Dialogue: 0,0:00:00.00,0:00:01.00,Default," + text + "\n";
	}

	static VideoFrame Draw(std::string const& headers, std::string const& text, VideoFrame frame) {
		auto const script = Script(headers, text);
		provider->LoadSubtitles(script.data(), script.size());
		provider->DrawSubtitles(frame, 0);
		return frame;
	}

	/// Get R, G and B
	static Color Pixel(VideoFrame const& frame, int x, int y) {
		auto const pixel = &frame.data[y * frame.pitch + x * 4];
		return {pixel[2], pixel[1], pixel[0]};
	}

	/// Video with the same PQ color everywhere
	static VideoFrame HDRFrame() {
		auto frame = SDRFrame(9);
		frame.color.transfer = 16;
		frame.color.matrix = 9;
		frame.hdr.resize(width * height * 3);
		for (size_t i = 0; i < frame.hdr.size(); i += 3) {
			frame.hdr[i] = 150 * 257;
			frame.hdr[i + 1] = 120 * 257;
			frame.hdr[i + 2] = 100 * 257;
		}
		return frame;
	}

	static int GetMaxDifference(VideoFrame const& a, VideoFrame const& b) {
		int max = 0;
		for (size_t i = 0; i < a.data.size(); ++i)
			max = std::max(max, std::abs(a.data[i] - b.data[i]));
		return max;
	}

	static int CountColored(VideoFrame const& frame) {
		int count = 0;
		for (int y = 0; y < height; ++y) {
			for (int x = 0; x < width; ++x) {
				auto const [min, max] = std::ranges::minmax(Pixel(frame, x, y));
				count += max - min > 50;
			}
		}
		return count;
	}
};

std::unique_ptr<SubtitlesProvider> SubtitlesProviderTest::provider;
Runner SubtitlesProviderTest::runner;

/// Check without the provider whether there is a font with emoji
bool HasEmoji() {
	auto library = test_libass::MakeSilentLibrary();
	test_libass::RendererPtr renderer(ass_renderer_init(library.get()));
	ass_set_frame_size(renderer.get(), width, height);
	ass_set_storage_size(renderer.get(), width, height);
	ass_set_fonts(renderer.get(), nullptr, "Sans", ASS_FONTPROVIDER_AUTODETECT, nullptr, 1);
	test_libass::CompositorPtr compositor(ass_compositor_new(renderer.get(), ASS_PIXFMT_RGBA8));
	std::string script = "[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour\nStyle: Default,Arial,60,&H00FFFFFF\n"
		"[Events]\nFormat: Start, End, Style, Text\nDialogue: 0:00:00.00,0:00:01.00,Default," EMOJI "\n";
	test_libass::TrackPtr track(ass_read_memory(library.get(), script.data(), script.size(), nullptr));
	ass_track_set_feature(track.get(), ASS_FEATURE_COLOR_GLYPHS, 1);
	test_libass::FramePtr frame(ass_compositor_render(compositor.get(), track.get(), 0, nullptr));
	for (auto region = frame ? frame->regions : nullptr; region; region = region->next) {
		for (int y = 0; y < region->h; ++y) {
			auto const row = static_cast<const uint8_t *>(region->bitmap) + ptrdiff_t(y) * region->stride;
			for (int x = 0; x < region->w; ++x) {
				if (std::abs(row[4 * x] - row[4 * x + 2]) > 50)
					return true;
			}
		}
	}
	return false;
}

/// The left half of the frame, as a sign unless there is a marker for dialogue
#define BOX(tags) "{\\p1" tags "}m 0 0 l 100 0 100 100 0 100"

void ExpectNear(Color const& expected, Color const& actual, int tolerance = 1) {
	for (int i = 0; i < 3; ++i)
		EXPECT_NEAR(expected[i], actual[i], tolerance) << "component " << i;
}

Color Round(const float (&rgb)[3]) {
	return {int(std::lround(rgb[0] * 255)), int(std::lround(rgb[1] * 255)), int(std::lround(rgb[2] * 255))};
}
}

TEST_F(SubtitlesProviderTest, unloaded_and_groups) {
	auto fresh = libass::Create("", &runner);
	ASSERT_NE(nullptr, fresh);
	EXPECT_TRUE(fresh->SupportsGroups());

	auto sdr = SDRFrame();
	fresh->DrawSubtitles(sdr, 0);
	EXPECT_EQ((Color{0x60, 0x60, 0x60}), Pixel(sdr, 50, 50));

	auto hdr = HDRFrame();
	fresh->DrawSubtitles(hdr, 0);
	EXPECT_TRUE(hdr.hdr.empty());
}

TEST_F(SubtitlesProviderTest, emoji) {
	if (!HasEmoji())
		GTEST_SKIP() << "There is no font with emoji";

	// All combinations of scripts and videos
	std::string const sign = "{\\pos(0,0)}" EMOJI;
	for (std::string headers : {"", "Color Match: Generic", "Transfer Function: PQ", "Transfer Function: HLG"}) {
		for (auto const& text : {std::string(EMOJI), sign}) {
			for (auto const& video : {SDRFrame(), SDRFrame(2), SDRFrame(9), HDRFrame()})
				EXPECT_LT(500, CountColored(Draw(headers, text, video))) << headers << ' ' << text << ' ' << video.color.primaries;
		}
	}

	// Their colors are always sRGB, and don't depend on what is declared for the script
	auto const plain = Draw("", sign, SDRFrame());
	EXPECT_GE(1, GetMaxDifference(plain, Draw("Color Match: Generic\nColor Primaries: BT.2020", sign, SDRFrame())));
	EXPECT_GE(1, GetMaxDifference(plain, Draw("Transfer Function: PQ", sign, SDRFrame())));
	EXPECT_LT(10, GetMaxDifference(plain, Draw("", sign, SDRFrame(9))));

	// Dialogue is drawn after tone mapping
	EXPECT_GE(1, GetMaxDifference(Draw("", EMOJI, HDRFrame()), Draw("Transfer Function: PQ", EMOJI, HDRFrame())));

	// White has a luminance of 203 cd/m^2 on HDR video by default
	std::string const hdr = "Transfer Function: PQ\nReference White: ";
	EXPECT_EQ(0, GetMaxDifference(Draw("Transfer Function: PQ", sign, HDRFrame()), Draw(hdr + "203", sign, HDRFrame())));
	EXPECT_LT(20, GetMaxDifference(Draw(hdr + "203", sign, HDRFrame()), Draw(hdr + "100", sign, HDRFrame())));
}

TEST_F(SubtitlesProviderTest, symbols_keep_text_color) {
	if (!HasSystemFonts())
		GTEST_SKIP() << "There are no fonts";
	// Not emoji unless followed by U+FE0F
	EXPECT_EQ(0, CountColored(Draw("", "\xE2\x9D\xA4\xE2\x98\x8E", SDRFrame())));
}

TEST_F(SubtitlesProviderTest, sdr) {
	auto frame = Draw("", BOX("\\pos(0,0)\\1c&H1E140A&"), SDRFrame());
	EXPECT_EQ((Color{10, 20, 30}), Pixel(frame, 50, 50));
	EXPECT_EQ((Color{0x60, 0x60, 0x60}), Pixel(frame, 150, 50));
	EXPECT_EQ(0, frame.data[3]);

	// 127 of 255 are opaque
	frame = Draw("", BOX("\\pos(0,0)\\1c&H1E140A&\\1a&H80&"), SDRFrame());
	ExpectNear({(10 * 127 + 0x60 * 128) / 255, (20 * 127 + 0x60 * 128) / 255, (30 * 127 + 0x60 * 128) / 255}, Pixel(frame, 50, 50));

	// Colors are supposed to match SDR video, whatever is declared
	frame = Draw("Color Primaries: Display P3\nTransfer Function: BT.1886", BOX("\\pos(0,0)\\1c&H1E14FF&"), SDRFrame(9));
	EXPECT_EQ((Color{255, 20, 30}), Pixel(frame, 50, 50));
}

TEST_F(SubtitlesProviderTest, generic) {
	auto const frame = Draw("Color Match: Generic\nColor Primaries: Display P3", BOX("\\pos(0,0)\\1c&H3264C8&"), SDRFrame(9));
	float expected[] = {200 / 255.f, 100 / 255.f, 50 / 255.f};
	agi::hdr::ColorConverter(12, agi::hdr::TRANSFER_SRGB, 9, agi::hdr::TRANSFER_SRGB).Convert(expected);
	ExpectNear(Round(expected), Pixel(frame, 50, 50));
	EXPECT_NE((Color{200, 100, 50}), Pixel(frame, 50, 50));
}

TEST_F(SubtitlesProviderTest, hdr_script_on_sdr_video) {
	std::string const headers = "Transfer Function: PQ\nPeak Luminance: 600";
	auto script = Script(headers, "");
	auto library = test_libass::MakeSilentLibrary();
	test_libass::TrackPtr track(ass_read_memory(library.get(), script.data(), script.size(), nullptr));
	ASSERT_TRUE(track);
	float expected[] = {150 / 255.f, 120 / 255.f, 100 / 255.f};
	ass_track_color_to_sdr(track.get(), expected);

	auto frame = Draw(headers, BOX("\\pos(0,0)\\1c&H647896&"), SDRFrame());
	ExpectNear(Round(expected), Pixel(frame, 50, 50));

	// Then to the color space of the video
	agi::hdr::ColorConverter(1, agi::hdr::TRANSFER_SRGB, 9, agi::hdr::TRANSFER_SRGB).Convert(expected);
	frame = Draw(headers, BOX("\\pos(0,0)\\1c&H647896&"), SDRFrame(9));
	ExpectNear(Round(expected), Pixel(frame, 50, 50));

	// Dialogue is always SDR
	frame = Draw(headers, "{dialogue}" BOX("\\pos(0,0)\\1c&H647896&"), SDRFrame());
	EXPECT_EQ((Color{150, 120, 100}), Pixel(frame, 50, 50));

	// The peak is part of the conversion
	frame = Draw(headers, BOX("\\pos(0,0)\\1c&H647896&"), SDRFrame());
	EXPECT_LT(5, GetMaxDifference(frame, Draw("Transfer Function: PQ\nPeak Luminance: 4000", BOX("\\pos(0,0)\\1c&H647896&"), SDRFrame())));
}

TEST_F(SubtitlesProviderTest, hdr_video) {
	std::string const headers = "Transfer Function: PQ\nColor Primaries: BT.2020";

	// The same color as in the video isn't visible
	auto frame = Draw(headers, BOX("\\pos(0,0)\\1c&H647896&"), HDRFrame());
	ExpectNear(Pixel(frame, 150, 50), Pixel(frame, 50, 50));
	EXPECT_LT(20, std::abs(Pixel(frame, 50, 50)[0] - 150));

	// Dialogue and scripts for SDR are drawn after tone mapping
	frame = Draw(headers, "{dialogue}" BOX("\\pos(0,0)\\1c&H647896&"), HDRFrame());
	ExpectNear({150, 120, 100}, Pixel(frame, 50, 50));
	auto const background = Pixel(frame, 150, 50);
	frame = Draw("", BOX("\\pos(0,0)\\1c&H647896&"), HDRFrame());
	EXPECT_EQ((Color{150, 120, 100}), Pixel(frame, 50, 50));
	EXPECT_EQ(background, Pixel(frame, 150, 50));
	EXPECT_TRUE(frame.hdr.empty());

	// It's sRGB then
	frame = Draw("Color Primaries: Display P3", BOX("\\pos(0,0)\\1c&H647896&"), HDRFrame());
	float expected[] = {150 / 255.f, 120 / 255.f, 100 / 255.f};
	agi::hdr::ColorConverter(12, agi::hdr::TRANSFER_SRGB, 1, agi::hdr::TRANSFER_SRGB).Convert(expected);
	ExpectNear(Round(expected), Pixel(frame, 50, 50));
	EXPECT_NE((Color{150, 120, 100}), Pixel(frame, 50, 50));
}

TEST_F(SubtitlesProviderTest, flipped_frame) {
	auto frame = SDRFrame();
	frame.flipped = true;
	frame = Draw("", "{\\pos(0,0)\\p1\\1c&H1E140A&}m 0 0 l 100 0 100 40 0 40", frame);
	EXPECT_EQ((Color{10, 20, 30}), Pixel(frame, 50, 95));
	EXPECT_EQ((Color{0x60, 0x60, 0x60}), Pixel(frame, 50, 5));
}

TEST_F(SubtitlesProviderTest, new_renderer) {
	if (!HasSystemFonts())
		GTEST_SKIP() << "There are no fonts";
	auto const before = Draw("", "Text", SDRFrame());
	provider->Reinitialize();
	EXPECT_EQ(0, GetMaxDifference(before, Draw("", "Text", SDRFrame())));
}
