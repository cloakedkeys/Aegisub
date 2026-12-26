// Copyright (c) 2006-2007, Rodrigo Braz Monteiro, Evgeniy Stepanov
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

/// @file subtitles_provider_libass.cpp
/// @brief libass-based subtitle renderer
/// @ingroup subtitle_rendering
///

#include "subtitles_provider_libass.h"

#include "compat.h"
#include "include/aegisub/subtitles_provider.h"
#include "video_frame.h"

#include <libaegisub/background_runner.h>
#include <libaegisub/dispatch.h>
#include <libaegisub/exception.h>
#include <libaegisub/hdr.h>
#include <libaegisub/log.h>
#include <libaegisub/util.h>

#include <algorithm>
#include <atomic>
#include <boost/gil.hpp>
#include <cmath>
#include <memory>
#include <mutex>

#include <wx/intl.h>
#include <wx/thread.h>

extern "C" {
#include <ass/ass.h>
}

namespace {
std::unique_ptr<agi::dispatch::Queue> cache_queue;
ASS_Library *library;

void msg_callback(int level, const char *fmt, va_list args, void *) {
	if (level >= 7) return;
	char buf[1024];
#ifdef _WIN32
	vsprintf_s(buf, sizeof(buf), fmt, args);
#else
	vsnprintf(buf, sizeof(buf), fmt, args);
#endif

	if (level < 2) // warning/error
		LOG_I("subtitle/provider/libass") << buf;
	else // verbose
		LOG_D("subtitle/provider/libass") << buf;
}

// Stuff used on the cache thread, owned by a shared_ptr in case the provider
// gets deleted before the cache finishing updating
struct cache_thread_shared {
	ASS_Renderer *renderer = nullptr;
	std::atomic<bool> ready{false};
	~cache_thread_shared() { if (renderer) ass_renderer_done(renderer); }
};

class LibassSubtitlesProvider final : public SubtitlesProvider {
	agi::BackgroundRunner *br;
	std::shared_ptr<cache_thread_shared> shared;
	ASS_Track* ass_track = nullptr;
	std::vector<std::string> hidden_groups;
	/// Only created if it's needed, and only valid for the current renderer
	std::unique_ptr<ASS_Compositor, decltype(&ass_compositor_free)> compositor{nullptr, ass_compositor_free};
	agi::hdr::DialogueLayer dialogue_layer;

	/// Everything the conversion of signs depends on
	struct ColorSpaces {
		int script_primaries, script_transfer, video_primaries, video_transfer;
		double white;
		bool operator==(ColorSpaces const&) const = default;
	} sign_spaces{};
	agi::hdr::ColorConverter script_converter, font_converter;

	/// Draw signs of a script for HDR before tone mapping, and dialogue after it
	void DrawOnHDR(VideoFrame &frame, long long time);

	ASS_Renderer *renderer() {
		if (shared->ready)
			return shared->renderer;

		auto block = [&] {
			if (shared->ready)
				return;
			agi::util::sleep_for(250);
			if (shared->ready)
				return;
			br->Run([this](agi::ProgressSink *ps) {
				ps->SetTitle(from_wx(_("Updating font index")));
				ps->SetMessage(from_wx(_("This may take several minutes")));
				ps->SetIndeterminate();
				while (!shared->ready && !ps->IsCancelled())
					agi::util::sleep_for(250);
			});
		};

		if (wxThread::IsMain())
			block();
		else
			agi::dispatch::Main().Sync(block);
		return shared->renderer;
	}

public:
	LibassSubtitlesProvider(agi::BackgroundRunner *br);
	~LibassSubtitlesProvider();

	void LoadSubtitles(const char *data, size_t len) override {
		if (ass_track) ass_free_track(ass_track);
		ass_track = ass_read_memory(library, const_cast<char *>(data), len, nullptr);
		if (!ass_track) throw agi::InternalError("libass failed to load subtitles.");
		for (auto const& group : hidden_groups)
			ass_track_set_group_hidden(ass_track, group.c_str(), 1);
	}

	void SetHiddenGroups(std::vector<std::string> const& groups) override {
		if (ass_track) {
			for (auto const& group : hidden_groups)
				ass_track_set_group_hidden(ass_track, group.c_str(), 0);
			for (auto const& group : groups)
				ass_track_set_group_hidden(ass_track, group.c_str(), 1);
		}
		hidden_groups = groups;
	}

	void DrawSubtitles(VideoFrame &dst, double time) override;
	bool SupportsHDR() const override { return true; }

	void Reinitialize() override {
		// No need to reinit if we're not even done with the initial init
		if (!shared->ready)
			return;

		compositor.reset();
		ass_renderer_done(shared->renderer);
		shared->renderer = ass_renderer_init(library);
		ass_set_font_scale(shared->renderer, 1.);
		ass_set_fonts(shared->renderer, nullptr, "Sans", 1, nullptr, true);
	}
};

LibassSubtitlesProvider::LibassSubtitlesProvider(agi::BackgroundRunner *br)
: br(br)
, shared(std::make_shared<cache_thread_shared>())
{
	auto state = shared;
	cache_queue->Async([state] {
		auto ass_renderer = ass_renderer_init(library);
		if (ass_renderer) {
			ass_set_font_scale(ass_renderer, 1.);
			ass_set_fonts(ass_renderer, nullptr, "Sans", 1, nullptr, true);
		}
		state->renderer = ass_renderer;
		state->ready = true;
	});
}

LibassSubtitlesProvider::~LibassSubtitlesProvider() {
	if (ass_track) ass_free_track(ass_track);
}

#define _r(c) ((c)>>24)
#define _g(c) (((c)>>16)&0xFF)
#define _b(c) (((c)>>8)&0xFF)
#define _a(c) ((c)&0xFF)

bool IsHDRScript(const ASS_Track *track) {
	return track->TransferFunction == ASS_TRANSFER_PQ || track->TransferFunction == ASS_TRANSFER_HLG;
}

int GetScriptPrimaries(const ASS_Track *track) {
	switch (track->ColorPrimaries) {
		case ASS_PRIMARIES_BT709:      return 1;
		case ASS_PRIMARIES_BT2020:     return 9;
		case ASS_PRIMARIES_DISPLAY_P3: return 12;
		case ASS_PRIMARIES_BT601_525:  return 6;
		case ASS_PRIMARIES_BT601_625:  return 5;
		default:                       return IsHDRScript(track) ? 9 : 1;
	}
}

/// All curves for SDR count as the same, like in players
int GetScriptTransfer(const ASS_Track *track) {
	switch (track->TransferFunction) {
		case ASS_TRANSFER_PQ:     return agi::hdr::TRANSFER_PQ;
		case ASS_TRANSFER_HLG:    return agi::hdr::TRANSFER_HLG;
		case ASS_TRANSFER_LINEAR: return agi::hdr::TRANSFER_LINEAR;
		default:                  return agi::hdr::TRANSFER_SRGB;
	}
}

/// Get the conversion for drawing on 8-bit frames
agi::hdr::ColorConverter GetConverterForSDR(const ASS_Track *track, VideoFrame const& frame, bool is_hdr_video) {
	int const srgb = agi::hdr::TRANSFER_SRGB;
	int const video_primaries = agi::hdr::IsKnownPrimaries(frame.color.primaries) ? frame.color.primaries : 1;

	// HDR video already is sRGB after tone mapping
	if (is_hdr_video)
		return {GetScriptPrimaries(track), GetScriptTransfer(track), 1, srgb};
	// libass already converts signs to sRGB
	if (IsHDRScript(track))
		return {1, srgb, video_primaries, srgb};
	if (track->ColorMatch == ASS_COLOR_MATCH_GENERIC)
		return {GetScriptPrimaries(track), GetScriptTransfer(track), video_primaries, srgb};
	// Colors for SDR are supposed to match SDR video, whatever the script declares
	return {};
}

void LibassSubtitlesProvider::DrawOnHDR(VideoFrame &frame, long long time) {
	ColorSpaces const spaces{
		GetScriptPrimaries(ass_track),
		GetScriptTransfer(ass_track),
		agi::hdr::IsKnownPrimaries(frame.color.primaries) ? frame.color.primaries : 9,
		frame.color.transfer,
		ass_track->ReferenceWhite > 0 ? std::max(ass_track->ReferenceWhite, 1.) : 203
	};
	if (!compositor || spaces != sign_spaces) {
		if (!compositor)
			compositor.reset(ass_compositor_new(renderer(), ASS_PIXFMT_RGBA16));
		if (!compositor) throw agi::InternalError("Failed to create a compositor");

		sign_spaces = spaces;
		script_converter = {spaces.script_primaries, spaces.script_transfer, spaces.video_primaries, spaces.video_transfer, spaces.white};
		font_converter = {1, agi::hdr::TRANSFER_SRGB, spaces.video_primaries, spaces.video_transfer, spaces.white};
		ass_compositor_set_color_func(compositor.get(), [](float rgb[3], ASS_ColorSource source, ASS_RegionRole role, void *data) {
			// Dialogue is sRGB, also in scripts for HDR
			if (role != ASS_ROLE_TYPESETTING) return;
			auto const provider = static_cast<const LibassSubtitlesProvider *>(data);
			float color[] = {rgb[0], rgb[1], rgb[2]};
			(source == ASS_COLOR_SCRIPT ? provider->script_converter : provider->font_converter).Convert(color);
			std::copy(std::begin(color), std::end(color), rgb);
		}, this);
	}

	std::unique_ptr<const ASS_Frame, decltype(&ass_frame_unref)> result(ass_compositor_render(compositor.get(), ass_track, time, nullptr), ass_frame_unref);
	std::vector<agi::hdr::Region> regions;
	if (result) {
		for (auto region = result->regions; region; region = region->next)
			regions.push_back({region->bitmap, region->stride, region->dst_x, region->dst_y, region->w, region->h, region->role == ASS_ROLE_DIALOGUE});
	}

	dialogue_layer.DrawSigns(regions, frame.hdr.data(), frame.width, frame.height, *agi::hdr::GetToneMapper(frame.color));
	ToneMap(frame);
	dialogue_layer.Draw(frame.data.data(), frame.pitch);
}

void LibassSubtitlesProvider::DrawSubtitles(VideoFrame &frame,double time) {
	ass_set_frame_size(renderer(), frame.width, frame.height);
	// Note: this relies on Aegisub always rendering at video storage res
	ass_set_storage_size(renderer(), frame.width, frame.height);

	// Add 1e-6 to guard against floating point imprecision errors on int -> float -> *1000 -> int round trips
	long long const milliseconds = floor(time * 1000 + 1e-6);

	bool const is_hdr_video = !frame.hdr.empty(), is_hdr_script = IsHDRScript(ass_track);
	// The renderer is used for all scripts, so this has to be reset for others
	ass_set_hdr_to_sdr(renderer(), is_hdr_script && !is_hdr_video);
	if (is_hdr_video && is_hdr_script) {
		DrawOnHDR(frame, milliseconds);
		return;
	}
	ToneMap(frame);
	auto const converter = GetConverterForSDR(ass_track, frame, is_hdr_video);

	ASS_Image* img = ass_render_frame(renderer(), ass_track, milliseconds, nullptr);

	// libass actually returns several alpha-masked monochrome images.
	// Here, we loop through their linked list, get the colour of the current, and blend into the frame.
	// This is repeated for all of them.

	using namespace boost::gil;
	auto dst = interleaved_view(frame.width, frame.height, (bgra8_pixel_t*)frame.data.data(), frame.pitch);
	if (frame.flipped)
		dst = flipped_up_down_view(dst);

	for (; img; img = img->next) {
		unsigned int opacity = 255 - ((unsigned int)_a(img->color));
		unsigned int r = (unsigned int)_r(img->color);
		unsigned int g = (unsigned int)_g(img->color);
		unsigned int b = (unsigned int)_b(img->color);
		if (converter) {
			float color[] = {r / 255.f, g / 255.f, b / 255.f};
			converter.Convert(color);
			r = std::lround(color[0] * 255);
			g = std::lround(color[1] * 255);
			b = std::lround(color[2] * 255);
		}

		auto srcview = interleaved_view(img->w, img->h, (gray8_pixel_t*)img->bitmap, img->stride);
		auto dstview = subimage_view(dst, img->dst_x, img->dst_y, img->w, img->h);

		transform_pixels(dstview, srcview, dstview, [=](const bgra8_pixel_t frame, const gray8_pixel_t src) -> bgra8_pixel_t {
			unsigned int k = ((unsigned)src) * opacity / 255;
			unsigned int ck = 255 - k;

			bgra8_pixel_t ret;
			ret[0] = (k * b + ck * frame[0]) / 255;
			ret[1] = (k * g + ck * frame[1]) / 255;
			ret[2] = (k * r + ck * frame[2]) / 255;
			ret[3] = 0;
			return ret;
		});
	}
}
}

namespace libass {
std::unique_ptr<SubtitlesProvider> Create(std::string const&, agi::BackgroundRunner *br) {
	return std::make_unique<LibassSubtitlesProvider>(br);
}

void CacheFonts() {
	// Initialize the cache worker thread
	cache_queue = agi::dispatch::Create();

	// Initialize libass
	library = ass_library_init();
	ass_set_message_cb(library, msg_callback, nullptr);

	// Initialize a renderer to force fontconfig to update its cache
	cache_queue->Async([] {
		auto ass_renderer = ass_renderer_init(library);
		ass_set_fonts(ass_renderer, nullptr, "Sans", 1, nullptr, true);
		ass_renderer_done(ass_renderer);
	});
}
}
