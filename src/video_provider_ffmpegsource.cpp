// Copyright (c) 2008-2009, Karl Blomster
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

/// @file video_provider_ffmpegsource.cpp
/// @brief FFmpegSource2-based video provider
/// @ingroup video_input ffms
///

#ifdef WITH_FFMS2
#include "ffmpegsource_common.h"
#include "include/aegisub/video_provider.h"

#include "options.h"
#include "utils.h"
#include "video_frame.h"

#include <libaegisub/fs.h>
#include <libaegisub/hdr.h>

#include <algorithm>
#include <cmath>
#include <string_view>

using agi::ycbcr_matrix;
using agi::ycbcr_range;
namespace ycbcr = agi::ycbcr;

namespace {
bool IsHDRFrame(const FFMS_Frame *frame) {
	using namespace agi::hdr;
	switch (frame->TransferCharateristics) {
		case TRANSFER_PQ:	// SMPTE ST 2084 (PQ)
		case TRANSFER_HLG:	// ARIB_STD_B67 (HLG)
			return true;
		default:
			break;
	}

	switch (frame->ColorPrimaries) {
		case PRIMARIES_BT2020:		// BT.2020
		case PRIMARIES_DCI_P3:		// SMPTE ST 431-2 (2011) (DCI P3)
		case PRIMARIES_DISPLAY_P3:	// SMPTE ST 432-1 (2010) (Display P3)
			return true;
		default:
			break;
	}

	if (frame->DolbyVisionRPUSize) {
		return true;
	}

	return false;
}

/// Formats for HDR. FFMS2 uses the one of the video if it's in the list, and
/// then doesn't convert anything.
struct HDRFormat {
	const char *name;
	int depth;
	bool half_width, half_height, is_rgb;
};
constexpr HDRFormat hdr_formats[] = {
	{"yuv420p10le", 10, true, true, false},
	{"yuv422p10le", 10, true, false, false},
	{"yuv444p10le", 10, false, false, false},
	{"yuv420p12le", 12, true, true, false},
	{"yuv422p12le", 12, true, false, false},
	{"yuv444p12le", 12, false, false, false},
	{"yuv420p16le", 16, true, true, false},
	{"yuv422p16le", 16, true, false, false},
	{"yuv444p16le", 16, false, false, false},
	{"gbrp10le", 10, false, false, true},
	{"gbrp12le", 12, false, false, true},
	{"gbrp16le", 16, false, false, true},
};

agi::hdr::ColorInfo GetColorInfo(const FFMS_Frame *frame) {
	agi::hdr::ColorInfo color;
	color.primaries = frame->ColorPrimaries;
	color.transfer = frame->TransferCharateristics;
	color.matrix = frame->ColorSpace;
	color.full_range = frame->ColorRange == FFMS_CR_JPEG;
	// Broken files can contain anything, and NaN is never equal to itself
	if (frame->HasMasteringDisplayLuminance && std::isfinite(frame->MasteringDisplayMaxLuminance) && frame->MasteringDisplayMaxLuminance > 0)
		color.peak = frame->MasteringDisplayMaxLuminance;
	return color;
}

/// @class FFmpegSourceVideoProvider
/// @brief Implements video loading through the FFMS library.
class FFmpegSourceVideoProvider final : public VideoProvider, FFmpegSourceProvider {
	/// video source object
	agi::scoped_holder<FFMS_VideoSource*, void (FFMS_CC*)(FFMS_VideoSource*)> VideoSource;
	const FFMS_VideoProperties *VideoInfo = nullptr; ///< video properties

	int Width = -1;                 ///< width in pixels
	int Height = -1;                ///< height in pixels
	ycbcr::header_colorspace VideoColorSpace = ycbcr::header_colorspace::unspecified();
	double DAR;                     ///< display aspect ratio
	std::vector<int> KeyFramesList; ///< list of keyframes
	agi::vfr::Framerate Timecodes;  ///< vfr object
	ycbcr::header_colorspace ColorSpace;   ///< color space currently used to convert the video to RGB

	bool HDR = false;
	bool DolbyVisionOnly = false;
	agi::hdr::ColorInfo Color;
	/// Is the video converted to 16-bit RGB instead of 8 bits? This also means that
	/// the matrix of the script isn't used for the video.
	bool Use16Bits = false;
	std::vector<std::pair<int, HDRFormat const*>> HDRFormats;

	/// Flip and rotate the pixels as requested by the file. This can also change
	/// the size of the frame.
	/// @tparam Channels Number of values for each pixel
	/// @param[in,out] pitch Number of values from one line to the next
	template<int Channels, typename T>
	void apply_orientation(std::vector<T> &pixels, int &pitch, VideoFrame &out) const;

	char FFMSErrMsg[1024];          ///< FFMS error message
	FFMS_ErrorInfo ErrInfo;         ///< FFMS error codes/messages
	bool has_audio = false;

	void LoadVideo(agi::fs::path const& filename, ycbcr::Header colormatrix);

public:
	FFmpegSourceVideoProvider(agi::fs::path const& filename, ycbcr::Header colormatrix, agi::BackgroundRunner *br);

	void GetFrame(int n, VideoFrame &out) override;

	void SetColorSpace(ycbcr::Header matrix) override {
		// HDR always needs the matrix of the video. The one of the script is only for SDR.
		if (Use16Bits) {
			ColorSpace = VideoColorSpace;
			return;
		}

		auto [CM, CR] = VideoColorSpace;
		matrix.override_colorspace(CM, CR, Width, Height);

		if (FFMS_SetInputFormatV(VideoSource, static_cast<int>(CM), static_cast<int>(CR), FFMS_GetPixFmt(""), &ErrInfo))
			throw VideoOpenError(std::string("Failed to set input format: ") + ErrInfo.Buffer);

		ColorSpace = {CM, CR};
	}

	int GetFrameCount() const override             { return VideoInfo->NumFrames; }

	int GetWidth() const override  { return (VideoInfo->Rotation % 180 == 90 || VideoInfo->Rotation % 180 == -90) ? Height : Width; }
	int GetHeight() const override { return (VideoInfo->Rotation % 180 == 90 || VideoInfo->Rotation % 180 == -90) ? Width : Height; }
	double GetDAR() const override { return (VideoInfo->Rotation % 180 == 90 || VideoInfo->Rotation % 180 == -90) ? 1 / DAR : DAR; }

	agi::vfr::Framerate GetFPS() const override    { return Timecodes; }
	ycbcr::header_colorspace GetColorSpace() const override     { return ColorSpace; }
	ycbcr::header_colorspace GetRealColorSpace() const override { return VideoColorSpace; }
	bool IsHDRorWCG() const override { return HDR; }
	agi::hdr::ColorInfo GetColorInfo() const override { return Color; }
	bool IsDolbyVisionOnly() const override { return DolbyVisionOnly; }
	std::vector<int> GetKeyFrames() const override { return KeyFramesList; };
	std::string GetDecoderName() const override    { return "FFmpegSource"; }
	bool WantsCaching() const override             { return true; }
	bool HasAudio() const override                 { return has_audio; }
};

FFmpegSourceVideoProvider::FFmpegSourceVideoProvider(agi::fs::path const& filename, ycbcr::Header colormatrix, agi::BackgroundRunner *br) try
: FFmpegSourceProvider(br)
, VideoSource(nullptr, FFMS_DestroyVideoSource)
{
	ErrInfo.Buffer		= FFMSErrMsg;
	ErrInfo.BufferSize	= sizeof(FFMSErrMsg);
	ErrInfo.ErrorType	= FFMS_ERROR_SUCCESS;
	ErrInfo.SubType		= FFMS_ERROR_SUCCESS;

	SetLogLevel();

	LoadVideo(filename, colormatrix);
}
catch (agi::EnvironmentError const& err) {
	throw VideoOpenError(err.GetMessage());
}

void FFmpegSourceVideoProvider::LoadVideo(agi::fs::path const& filename, ycbcr::Header colormatrix) {
	FFMS_Indexer *Indexer = FFMS_CreateIndexer(filename.string().c_str(), &ErrInfo);
	if (!Indexer) {
		if (ErrInfo.SubType == FFMS_ERROR_FILE_READ)
			throw agi::fs::FileNotFound(std::string(ErrInfo.Buffer));
		else
			throw VideoNotSupported(ErrInfo.Buffer);
	}

	std::map<int, std::string> TrackList = GetTracksOfType(Indexer, FFMS_TYPE_VIDEO);
	if (TrackList.size() <= 0)
		throw VideoNotSupported("no video tracks found");

	int TrackNumber = -1;
	if (TrackList.size() > 1) {
		auto Selection = AskForTrackSelection(TrackList, FFMS_TYPE_VIDEO);
		if (Selection == TrackSelection::None)
			throw agi::UserCancelException("video loading cancelled by user");
		TrackNumber = static_cast<int>(Selection);
	}

	// generate a name for the cache file
	auto CacheName = GetCacheFilename(filename);

	// try to read index
	agi::scoped_holder<FFMS_Index*, void (FFMS_CC*)(FFMS_Index*)>
		Index(FFMS_ReadIndex(CacheName.string().c_str(), &ErrInfo), FFMS_DestroyIndex);

	if (Index && FFMS_IndexBelongsToFile(Index, filename.string().c_str(), &ErrInfo))
		Index = nullptr;

	// time to examine the index and check if the track we want is indexed
	// technically this isn't really needed since all video tracks should always be indexed,
	// but a bit of sanity checking never hurt anyone
	if (Index && TrackNumber >= 0) {
		FFMS_Track *TempTrackData = FFMS_GetTrackFromIndex(Index, TrackNumber);
		if (FFMS_GetNumFrames(TempTrackData) <= 0)
			Index = nullptr;
	}

	// moment of truth
	if (!Index) {
		auto TrackMask = TrackSelection::None;
		if (OPT_GET("Provider/FFmpegSource/Index All Tracks")->GetBool() || OPT_GET("Video/Open Audio")->GetBool())
			TrackMask = TrackSelection::All;
		Index = DoIndexing(Indexer, CacheName, TrackMask, GetErrorHandlingMode());
	}
	else {
		FFMS_CancelIndexing(Indexer);
	}

	// update access time of index file so it won't get cleaned away
	agi::fs::Touch(CacheName);

	// we have now read the index and may proceed with cleaning the index cache
	CleanCache();

	// track number still not set?
	if (TrackNumber < 0) {
		// just grab the first track
		TrackNumber = FFMS_GetFirstIndexedTrackOfType(Index, FFMS_TYPE_VIDEO, &ErrInfo);
		if (TrackNumber < 0)
			throw VideoNotSupported(std::string("Couldn't find any video tracks: ") + ErrInfo.Buffer);
	}

	// Check if there's an audio track
	has_audio = FFMS_GetFirstTrackOfType(Index, FFMS_TYPE_AUDIO, nullptr) != -1;

	// set thread count
	int Threads = OPT_GET("Provider/Video/FFmpegSource/Decoding Threads")->GetInt();

	// set seekmode
	// TODO: give this its own option?
	int SeekMode;
	if (OPT_GET("Provider/Video/FFmpegSource/Unsafe Seeking")->GetBool())
		SeekMode = FFMS_SEEK_UNSAFE;
	else
		SeekMode = FFMS_SEEK_NORMAL;

	VideoSource = FFMS_CreateVideoSource(filename.string().c_str(), TrackNumber, Index, Threads, SeekMode, &ErrInfo);
	if (!VideoSource)
		throw VideoOpenError(std::string("Failed to open video track: ") + ErrInfo.Buffer);

	// load video properties
	VideoInfo = FFMS_GetVideoProperties(VideoSource);

	const FFMS_Frame *TempFrame = FFMS_GetFrame(VideoSource, 0, &ErrInfo);
	if (!TempFrame)
		throw VideoOpenError(std::string("Failed to decode first frame: ") + ErrInfo.Buffer);

	Width  = TempFrame->EncodedWidth;
	Height = TempFrame->EncodedHeight;
	if (VideoInfo->SARDen > 0 && VideoInfo->SARNum > 0)
		DAR = double(Width) * VideoInfo->SARNum / ((double)Height * VideoInfo->SARDen);
	else
		DAR = double(Width) / Height;

	VideoColorSpace = {static_cast<ycbcr_matrix>(TempFrame->ColorSpace), static_cast<ycbcr_range>(TempFrame->ColorRange)};
	HDR = IsHDRFrame(TempFrame);
	Color = ::GetColorInfo(TempFrame);
	// Everything else is at least declared as what other players show
	DolbyVisionOnly = TempFrame->DolbyVisionRPUSize && Color.transfer == 2 && Color.matrix == 2;
	Use16Bits = Color.IsSupported();

	SetColorSpace(colormatrix);

	std::vector<int> TargetFormats;
	HDRFormats.clear();
	if (Use16Bits) {
		for (auto const& format : hdr_formats) {
			int const id = FFMS_GetPixFmt(format.name);
			if (id != -1) {
				TargetFormats.push_back(id);
				HDRFormats.emplace_back(id, &format);
			}
		}
	}
	else
		TargetFormats.push_back(FFMS_GetPixFmt("bgra"));
	TargetFormats.push_back(-1);
	if (FFMS_SetOutputFormatV2(VideoSource, TargetFormats.data(), Width, Height, FFMS_RESIZER_BICUBIC, &ErrInfo))
		throw VideoOpenError(std::string("Failed to set output format: ") + ErrInfo.Buffer);

	// get frame info data
	FFMS_Track *FrameData = FFMS_GetTrackFromVideo(VideoSource);
	if (FrameData == nullptr)
		throw VideoOpenError("failed to get frame data");
	const FFMS_TrackTimeBase *TimeBase = FFMS_GetTimeBase(FrameData);
	if (TimeBase == nullptr)
		throw VideoOpenError("failed to get track time base");

	// build list of keyframes and timecodes
	std::vector<int> TimecodesVector;
	for (int CurFrameNum = 0; CurFrameNum < VideoInfo->NumFrames; CurFrameNum++) {
		const FFMS_FrameInfo *CurFrameData = FFMS_GetFrameInfo(FrameData, CurFrameNum);
		if (!CurFrameData)
			throw VideoOpenError("Couldn't get info about frame " + std::to_string(CurFrameNum));

		// keyframe?
		if (CurFrameData->KeyFrame)
			KeyFramesList.push_back(CurFrameNum);

		// calculate timestamp and add to timecodes vector
		int Timestamp = (int)((CurFrameData->PTS * TimeBase->Num) / TimeBase->Den);
		TimecodesVector.push_back(Timestamp);
	}
	if (TimecodesVector.size() < 2)
		Timecodes = 25.0;
	else
		Timecodes = agi::vfr::Framerate(TimecodesVector);
}

template<int Channels, typename T>
void FFmpegSourceVideoProvider::apply_orientation(std::vector<T> &pixels, int &pitch, VideoFrame &out) const {
	// Handle flip
	if (VideoInfo->Flip > 0)
		for (int x = 0; x < Height; ++x)
			for (int y = 0; y < Width / 2; ++y)
				for (int ch = 0; ch < Channels; ++ch)
					std::swap(pixels[pitch * x + Channels * y + ch], pixels[pitch * x + Channels * (Width - 1 - y) + ch]);

	else if (VideoInfo->Flip < 0)
		for (int x = 0; x < Height / 2; ++x)
			for (int y = 0; y < Width; ++y)
				for (int ch = 0; ch < Channels; ++ch)
					std::swap(pixels[pitch * x + Channels * y + ch], pixels[pitch * (Height - 1 - x) + Channels * y + ch]);

	// Handle rotation
	if (VideoInfo->Rotation % 360 == 180 || VideoInfo->Rotation % 360 == -180) {
		std::vector<T> data(std::move(pixels));
		pixels.resize(Width * Height * Channels);
		for (int x = 0; x < Height; ++x)
			for (int y = 0; y < Width; ++y)
				for (int ch = 0; ch < Channels; ++ch)
					pixels[Channels * (Width * x + y) + ch] = data[pitch * (Height - 1 - x) + Channels * (Width - 1 - y) + ch];
		pitch = Channels * Width;
	}
	else if (VideoInfo->Rotation % 180 == 90 || VideoInfo->Rotation % 360 == -270) {
		std::vector<T> data(std::move(pixels));
		pixels.resize(Width * Height * Channels);
		for (int x = 0; x < Width; ++x)
			for (int y = 0; y < Height; ++y)
				for (int ch = 0; ch < Channels; ++ch)
					pixels[Channels * (Height * x + y) + ch] = data[pitch * y + Channels * (Width - 1 - x) + ch];
		out.width = Height;
		out.height = Width;
		pitch = Channels * Height;
	}
	else if (VideoInfo->Rotation % 180 == 270 || VideoInfo->Rotation % 360 == -90) {
		std::vector<T> data(std::move(pixels));
		pixels.resize(Width * Height * Channels);
		for (int x = 0; x < Width; ++x)
			for (int y = 0; y < Height; ++y)
				for (int ch = 0; ch < Channels; ++ch)
					pixels[Channels * (Height * x + y) + ch] = data[pitch * (Height - 1 - y) + Channels * x + ch];
		out.width = Height;
		out.height = Width;
		pitch = Channels * Height;
	}
}

void FFmpegSourceVideoProvider::GetFrame(int n, VideoFrame &out) {
	n = mid(0, n, GetFrameCount() - 1);

	auto frame = FFMS_GetFrame(VideoSource, n, &ErrInfo);
	if (!frame)
		throw VideoDecodeError(std::string("Failed to retrieve frame: ") +  ErrInfo.Buffer);

	out.flipped = false;
	out.width = Width;
	out.height = Height;
	out.hdr.clear();
	out.color = Color;

	if (Use16Bits) {
		// The buffer can still have an old frame, which would also be cached
		out.data.clear();

		auto it = std::ranges::find_if(HDRFormats,
			[&](auto const& entry) { return entry.first == frame->ConvertedPixelFormat; });
		if (it == HDRFormats.end())
			throw VideoDecodeError("Unexpected pixel format of HDR video");
		auto const *format = it->second;

		agi::hdr::Planes planes{{}, {}, Width, Height, format->depth, format->half_width, format->half_height, frame->ChromaLocation};
		for (int i = 0; i < 3; ++i) {
			planes.data[i] = frame->Data[i];
			planes.stride[i] = frame->Linesize[i];
		}
		if (format->is_rgb) out.color.matrix = 0;
		agi::hdr::ToRGB(planes, out.color, out.hdr);
	}
	else {
		out.data.assign(frame->Data[0], frame->Data[0] + frame->Linesize[0] * Height);
		out.pitch = frame->Linesize[0];
	}

	if (out.hdr.empty())
		apply_orientation<4>(out.data, out.pitch, out);
	else {
		int pitch = Width * 3;
		apply_orientation<3>(out.hdr, pitch, out);
	}
}
}

std::unique_ptr<VideoProvider> CreateFFmpegSourceVideoProvider(agi::fs::path const& path, ycbcr::Header colormatrix, agi::BackgroundRunner *br) {
	return std::make_unique<FFmpegSourceVideoProvider>(path, colormatrix, br);
}

#endif /* WITH_FFMS2 */
