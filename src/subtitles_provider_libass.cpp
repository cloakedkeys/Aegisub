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
#include <cmath>
#include <memory>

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
	/// Only valid for the current renderer and the colors below
	std::unique_ptr<ASS_Compositor, decltype(&ass_compositor_free)> compositor{nullptr, ass_compositor_free};
	agi::hdr::DialogueLayer dialogue_layer;

	/// Everything the conversion of colors depends on
	struct Colors {
		/// Signs of scripts for HDR are part of HDR video, so they're drawn before tone mapping
		bool signs_in_hdr = false;
		bool is_hdr_video = false;
		int video_primaries = 0, video_transfer = 0;
		int script_primaries = 0, script_transfer = 0, match = 0;
		double white = 0, peak = 0;
		bool operator==(Colors const&) const = default;
	} colors;
	agi::hdr::ColorConverter script_converter, font_converter;

	void SetColors(ASS_Renderer *r, Colors const& new_colors);
	void ConvertColor(float rgb[3], ASS_ColorSource source, ASS_RegionRole role) const;
	/// Draw signs before tone mapping, and dialogue after it
	void DrawOnHDR(VideoFrame &frame, const ASS_Region *regions);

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
		return shared->ready ? shared->renderer : nullptr;
	}

public:
	LibassSubtitlesProvider(agi::BackgroundRunner *br);
	~LibassSubtitlesProvider();

	void LoadSubtitles(const char *data, size_t len) override {
		if (ass_track) {
			ass_free_track(ass_track);
			ass_track = nullptr;
		}
		ass_track = ass_read_memory(library, const_cast<char *>(data), len, nullptr);
		if (!ass_track) throw agi::InternalError("libass failed to load subtitles.");
		ass_track_set_feature(ass_track, ASS_FEATURE_COLOR_GLYPHS, 1);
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
	bool SupportsGroups() const override { return true; }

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
	// Compositor must be freed before shared frees the ASS_Renderer
	compositor.reset();
	if (ass_track) ass_free_track(ass_track);
}

bool IsHDRScript(const ASS_Track *track) {
	return track->TransferFunction == ASS_TRANSFER_PQ || track->TransferFunction == ASS_TRANSFER_HLG;
}

int GetScriptPrimaries(const ASS_Track *track) {
	using namespace agi::hdr;
	switch (track->ColorPrimaries) {
		case ASS_PRIMARIES_BT709:      return PRIMARIES_BT709;
		case ASS_PRIMARIES_BT2020:     return PRIMARIES_BT2020;
		case ASS_PRIMARIES_DISPLAY_P3: return PRIMARIES_DISPLAY_P3;
		case ASS_PRIMARIES_BT601_525:  return PRIMARIES_BT601_525;
		case ASS_PRIMARIES_BT601_625:  return PRIMARIES_BT601_625;
		default:                       return IsHDRScript(track) ? PRIMARIES_BT2020 : PRIMARIES_BT709;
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

/// Blend premultiplied B, G, R and A with 8 bits
void Blend(VideoFrame &frame, const ASS_Region *region) {
	for (; region; region = region->next) {
		for (int y = 0; y < region->h; ++y) {
			auto src = static_cast<const uint8_t *>(region->bitmap) + ptrdiff_t(y) * region->stride;
			int const row = frame.flipped ? frame.height - 1 - region->dst_y - y : region->dst_y + y;
			auto dst = &frame.data[size_t(row) * frame.pitch + size_t(region->dst_x) * 4];
			for (int x = 0; x < region->w; ++x, src += 4, dst += 4) {
				uint8_t const alpha = src[3];
				if (alpha == 0) continue;
				if (alpha == 255) {
					dst[0] = src[0];
					dst[1] = src[1];
					dst[2] = src[2];
					dst[3] = 0;
					continue;
				}
				int const transparency = 255 - alpha;
				for (int i = 0; i < 3; ++i)
					dst[i] = static_cast<uint8_t>(std::min<int>(src[i] + (dst[i] * transparency + 127) / 255, 255));
				dst[3] = 0;
			}
		}
	}
}

void LibassSubtitlesProvider::SetColors(ASS_Renderer *r, Colors const& new_colors) {
	if (compositor && new_colors == colors) return;

	if (!compositor || new_colors.signs_in_hdr != colors.signs_in_hdr)
		compositor.reset(ass_compositor_new(r, new_colors.signs_in_hdr ? ASS_PIXFMT_RGBA16 : ASS_PIXFMT_BGRA8));
	if (!compositor) throw agi::InternalError("Failed to create a compositor");
	colors = new_colors;

	using namespace agi::hdr;
	int const primaries = colors.signs_in_hdr ? colors.video_primaries
		: colors.is_hdr_video ? PRIMARIES_BT709 : colors.video_primaries;
	int const transfer = colors.signs_in_hdr ? colors.video_transfer : TRANSFER_SRGB;

	font_converter = {PRIMARIES_BT709, TRANSFER_SRGB, primaries, transfer, colors.white};
	if (!colors.is_hdr_video && IsHDRScript(ass_track))
		// Signs are converted to sRGB first
		script_converter = font_converter;
	else if (colors.is_hdr_video || colors.match == ASS_COLOR_MATCH_GENERIC)
		script_converter = {colors.script_primaries, colors.script_transfer, primaries, transfer, colors.white};
	else
		// Colors for SDR are supposed to match SDR video, whatever the script declares
		script_converter = {};

	void (*convert)(float *, ASS_ColorSource, ASS_RegionRole, void *) = nullptr;
	if (script_converter || font_converter || IsHDRScript(ass_track)) {
		convert = [](float *rgb, ASS_ColorSource source, ASS_RegionRole role, void *data) {
			static_cast<const LibassSubtitlesProvider *>(data)->ConvertColor(rgb, source, role);
		};
	}
	ass_compositor_set_color_func(compositor.get(), convert, this);
}

void LibassSubtitlesProvider::ConvertColor(float rgb[3], ASS_ColorSource source, ASS_RegionRole role) const {
	bool const is_sign = role == ASS_ROLE_TYPESETTING;
	// Dialogue always is sRGB, and drawn after tone mapping
	if (colors.signs_in_hdr && !is_sign) return;

	float color[] = {rgb[0], rgb[1], rgb[2]};
	if (source == ASS_COLOR_FONT)
		font_converter.Convert(color);
	else {
		// Does nothing for scripts for SDR
		if (!colors.signs_in_hdr && is_sign)
			ass_track_color_to_sdr(ass_track, color);
		script_converter.Convert(color);
	}
	std::copy(std::begin(color), std::end(color), rgb);
}

void LibassSubtitlesProvider::DrawOnHDR(VideoFrame &frame, const ASS_Region *region) {
	std::vector<agi::hdr::Region> regions;
	for (; region; region = region->next)
		regions.push_back({region->bitmap, region->stride, region->dst_x, region->dst_y, region->w, region->h, region->role == ASS_ROLE_DIALOGUE});

	dialogue_layer.DrawSigns(regions, frame.hdr.data(), frame.width, frame.height, *agi::hdr::GetToneMapper(frame.color));
	ToneMap(frame);
	dialogue_layer.Draw(frame.data.data(), frame.pitch);
}

void LibassSubtitlesProvider::DrawSubtitles(VideoFrame &frame, double time) {
	auto *r = renderer();
	if (!r || !ass_track) {
		ToneMap(frame);
		return;
	}

	ass_set_frame_size(r, frame.width, frame.height);
	// Note: this relies on Aegisub always rendering at video storage res
	ass_set_storage_size(r, frame.width, frame.height);

	bool const is_hdr_video = !frame.hdr.empty();
	bool const signs_in_hdr = is_hdr_video && IsHDRScript(ass_track);
	SetColors(r, {
		signs_in_hdr, is_hdr_video,
		agi::hdr::ResolvePrimaries(frame.color.primaries, signs_in_hdr), frame.color.transfer,
		GetScriptPrimaries(ass_track), GetScriptTransfer(ass_track), ass_track->ColorMatch,
		ass_track->ReferenceWhite > 0 ? std::max(ass_track->ReferenceWhite, 1.) : agi::hdr::DEFAULT_REFERENCE_WHITE,
		signs_in_hdr ? 0. : ass_track->PeakLuminance
	});

	// Add 1e-6 to guard against floating point imprecision errors on int -> float -> *1000 -> int round trips
	long long const milliseconds = floor(time * 1000 + 1e-6);
	std::unique_ptr<const ASS_Frame, decltype(&ass_frame_unref)> result(ass_compositor_render(compositor.get(), ass_track, milliseconds, nullptr), ass_frame_unref);
	auto const regions = result ? result->regions : nullptr;

	if (colors.signs_in_hdr)
		DrawOnHDR(frame, regions);
	else {
		ToneMap(frame);
		Blend(frame, regions);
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
