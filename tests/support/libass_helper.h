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

#pragma once

#include <ass/ass.h>

#include <memory>

namespace test_libass {
template<typename T, void (*Deleter)(T *)>
struct AssDeleter {
	void operator()(T *ptr) const noexcept { Deleter(ptr); }
};

using LibraryPtr = std::unique_ptr<ASS_Library, AssDeleter<ASS_Library, ass_library_done>>;
using RendererPtr = std::unique_ptr<ASS_Renderer, AssDeleter<ASS_Renderer, ass_renderer_done>>;
using CompositorPtr = std::unique_ptr<ASS_Compositor, AssDeleter<ASS_Compositor, ass_compositor_free>>;
using TrackPtr = std::unique_ptr<ASS_Track, AssDeleter<ASS_Track, ass_free_track>>;
using FramePtr = std::unique_ptr<const ASS_Frame, AssDeleter<const ASS_Frame, ass_frame_unref>>;

inline LibraryPtr MakeSilentLibrary() {
	LibraryPtr library(ass_library_init());
	if (library)
		ass_set_message_cb(library.get(), [](int, const char *, va_list, void *) { }, nullptr);
	return library;
}
}
