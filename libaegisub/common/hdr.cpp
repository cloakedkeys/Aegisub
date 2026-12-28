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

#include "libaegisub/hdr.h"

#include "libaegisub/exception.h"
#include "libaegisub/ycbcr.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>

namespace {
using agi::hdr::Matrix;
using agi::hdr::PQ_PEAK;
using agi::hdr::HLG_PEAK;
using agi::hdr::DEFAULT_REFERENCE_WHITE;

struct Primaries {
	double r[2], g[2], b[2], w[2];
};

constexpr double D65[] = {0.3127, 0.3290};

constexpr Primaries bt709{{0.640, 0.330}, {0.300, 0.600}, {0.150, 0.060}, {D65[0], D65[1]}};
constexpr Primaries bt470m{{0.670, 0.330}, {0.210, 0.710}, {0.140, 0.080}, {0.310, 0.316}};
constexpr Primaries bt601_625{{0.640, 0.330}, {0.290, 0.600}, {0.150, 0.060}, {D65[0], D65[1]}};
constexpr Primaries bt601_525{{0.630, 0.340}, {0.310, 0.595}, {0.155, 0.070}, {D65[0], D65[1]}};
constexpr Primaries film{{0.681, 0.319}, {0.243, 0.692}, {0.145, 0.049}, {0.310, 0.316}};
constexpr Primaries bt2020{{0.708, 0.292}, {0.170, 0.797}, {0.131, 0.046}, {D65[0], D65[1]}};
constexpr Primaries xyz{{1, 0}, {0, 1}, {0, 0}, {1. / 3, 1. / 3}};
constexpr Primaries dci_p3{{0.680, 0.320}, {0.265, 0.690}, {0.150, 0.060}, {0.314, 0.351}};
constexpr Primaries display_p3{{0.680, 0.320}, {0.265, 0.690}, {0.150, 0.060}, {D65[0], D65[1]}};
constexpr Primaries ebu3213{{0.630, 0.340}, {0.295, 0.605}, {0.155, 0.077}, {D65[0], D65[1]}};

const Primaries *get_primaries(int primaries) {
	using namespace agi::hdr;
	switch (primaries) {
		case PRIMARIES_BT709:      return &bt709;
		case PRIMARIES_BT470M:     return &bt470m;
		case PRIMARIES_BT601_625:  return &bt601_625;
		case PRIMARIES_BT601_525:
		case PRIMARIES_SMPTE240M:  return &bt601_525;
		case PRIMARIES_FILM:       return &film;
		case PRIMARIES_BT2020:     return &bt2020;
		case PRIMARIES_XYZ:        return &xyz;
		case PRIMARIES_DCI_P3:     return &dci_p3;
		case PRIMARIES_DISPLAY_P3: return &display_p3;
		case PRIMARIES_EBU3213:    return &ebu3213;
		default:                   return nullptr;
	}
}

/// NaN-safe clamp returning lo for NaN
template<typename T>
inline T clamp_safe(T value, T lo, T hi) {
	return value > lo ? (value < hi ? value : hi) : lo;
}

Matrix multiply(Matrix const& a, Matrix const& b) {
	Matrix result{};
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j)
			for (int k = 0; k < 3; ++k)
				result[i][j] += a[i][k] * b[k][j];
	return result;
}

Matrix invert(Matrix const& m) {
	Matrix result;
	for (int i = 0; i < 3; ++i) {
		for (int j = 0; j < 3; ++j) {
			int const a = (j + 1) % 3, b = (j + 2) % 3, c = (i + 1) % 3, d = (i + 2) % 3;
			result[i][j] = m[a][c] * m[b][d] - m[a][d] * m[b][c];
		}
	}
	double const det = m[0][0] * result[0][0] + m[0][1] * result[1][0] + m[0][2] * result[2][0];
	for (auto& row : result)
		for (auto& value : row) value /= det;
	return result;
}

std::array<double, 3> to_xyz(const double (&xy)[2]) {
	return {xy[0] / xy[1], 1, (1 - xy[0] - xy[1]) / xy[1]};
}

Matrix rgb_to_xyz(Primaries const& p) {
	// x, y and z of each color, scaled so that their sum is white
	Matrix m;
	const double (*colors[])[2] = {&p.r, &p.g, &p.b};
	for (int i = 0; i < 3; ++i) {
		m[0][i] = (*colors[i])[0];
		m[1][i] = (*colors[i])[1];
		m[2][i] = 1 - (*colors[i])[0] - (*colors[i])[1];
	}
	auto const inverse = invert(m);
	auto const white = to_xyz(p.w);
	for (int i = 0; i < 3; ++i) {
		double const factor = inverse[i][0] * white[0] + inverse[i][1] * white[1] + inverse[i][2] * white[2];
		for (int j = 0; j < 3; ++j) m[j][i] *= factor;
	}
	return m;
}

/// Bradford adaptation from one white point to another
Matrix adapt_white(Primaries const& from, Primaries const& to) {
	constexpr Matrix bradford{{{0.8951, 0.2664, -0.1614}, {-0.7502, 1.7135, 0.0367}, {0.0389, -0.0685, 1.0296}}};
	auto const a = to_xyz(from.w), b = to_xyz(to.w);
	Matrix scale{};
	for (int i = 0; i < 3; ++i) {
		auto const& row = bradford[i];
		scale[i][i] = (row[0] * b[0] + row[1] * b[1] + row[2] * b[2]) / (row[0] * a[0] + row[1] * a[1] + row[2] * a[2]);
	}
	return multiply(invert(bradford), multiply(scale, bradford));
}

double pq_to_linear(double value) {
	value = clamp_safe(value, 0., 1.);
	double const x = std::pow(value, 32 / 2523.);
	return PQ_PEAK * std::pow(std::max(x - 3424 / 4096., 0.) / (2413 / 128. - 2392 / 128. * x), 16384 / 2610.);
}

constexpr double HLG_GAMMA = 1.2;
constexpr double HLG_A = 0.17883277, HLG_B = 0.28466892, HLG_C = 0.55991073;

double linear_to_pq(double value) {
	value = clamp_safe(value, 0., PQ_PEAK);
	double const x = std::pow(value / PQ_PEAK, 2610 / 16384.);
	return std::pow((3424 / 4096. + 2413 / 128. * x) / (1 + 2392 / 128. * x), 2523 / 32.);
}

double hlg_to_scene(double value) {
	value = clamp_safe(value, 0., 1.);
	return value > 0.5 ? (std::exp((value - HLG_C) / HLG_A) + HLG_B) / 12 : value * value / 3;
}

double scene_to_hlg(double value) {
	value = clamp_safe(value, 0., 1.);
	return value > 1 / 12. ? HLG_A * std::log(12 * value - HLG_B) + HLG_C : std::sqrt(3 * value);
}

double srgb_to_linear(double value) {
	value = clamp_safe(value, 0., 1.);
	return value > 0.04045 ? std::pow((value + 0.055) / 1.055, 2.4) : value / 12.92;
}

double linear_to_srgb(double value) {
	value = clamp_safe(value, 0., 1.);
	return value > 0.0031308 ? 1.055 * std::pow(value, 1 / 2.4) - 0.055 : 12.92 * value;
}

double get_luminance(double value, double fallback) {
	return value > 0 ? clamp_safe(value, 1., PQ_PEAK) : fallback;
}

/// ITU-R BT.2390 Hermite spline tone mapping matching libass's ass_track_color_to_sdr()
double tone_map(double val, double white, double peak) {
	if (peak <= white) return val;

	double const pq_peak = linear_to_pq(peak);
	double const max = linear_to_pq(white) / pq_peak;
	double x = linear_to_pq(val) / pq_peak;
	double const knee = std::max(2 * max - 1, 0.);
	if (x > knee) {
		double const slope = std::min(3 * (max - knee) / (1 - knee), 1.);
		double const t = (x - knee) / (1 - knee), t2 = t * t, t3 = t2 * t;
		x = (2 * t3 - 3 * t2 + 1) * knee + (t3 - 2 * t2 + t) * slope * (1 - knee) +
			(3 * t2 - 2 * t3) * max;
	}
	return pq_to_linear(x * pq_peak);
}

/// Get the coefficients of a matrix for red and blue
bool get_coefficients(int matrix, double &kr, double &kb) {
	using agi::ycbcr_matrix;
	switch (static_cast<ycbcr_matrix>(matrix)) {
		case ycbcr_matrix::BT709:       kr = 0.2126; kb = 0.0722; return true;
		case ycbcr_matrix::FCC:         kr = 0.30;   kb = 0.11;   return true;
		case ycbcr_matrix::BT470BG:
		case ycbcr_matrix::SMPTE170M:   kr = 0.299;  kb = 0.114;  return true;
		case ycbcr_matrix::SMPTE240M:   kr = 0.212;  kb = 0.087;  return true;
		case ycbcr_matrix::Unspecified: // HDR without any information is most likely BT.2020
		case ycbcr_matrix::BT2020_NCL:  kr = 0.2627; kb = 0.0593; return true;
		default: return false;
	}
}

/// Interpolate chroma for each pixel. If the samples are in the center of two
/// pixels, the closer one counts for three quarters.
void upsample_row(const float *src, float *dst, int width, bool centered) {
	int const last = (width + 1) / 2 - 1;
	for (int x = 0; x < width; ++x) {
		int const i = x / 2;
		if (centered) {
			int const other = std::clamp(x & 1 ? i + 1 : i - 1, 0, last);
			dst[x] = 0.75f * src[i] + 0.25f * src[other];
		}
		else
			dst[x] = x & 1 ? 0.5f * (src[i] + src[std::min(i + 1, last)]) : src[i];
	}
}

/// Multiply values from 0 to 65535 as if they were from 0 to 1
inline uint32_t multiply(uint32_t a, uint32_t b) {
	return (uint64_t(a) * b + 32767) / 65535;
}

inline uint16_t to_16bit(float value) {
	return static_cast<uint16_t>(clamp_safe(value, 0.f, 65535.f) + 0.5f);
}

inline uint16_t unit_to_16bit(double value) {
	return static_cast<uint16_t>(std::lround(clamp_safe(value, 0., 1.) * 65535));
}

/// Persistent thread pool for data-parallel HDR passes (avoids per-frame OS thread churn
/// and propagates worker exceptions cleanly without std::terminate)
class ParallelPool {
	std::mutex call_mutex;
	std::mutex work_mutex;
	std::condition_variable cv_work, cv_done;
	std::vector<std::thread> workers;
	bool stop = false;
	uint64_t generation = 0;
	int active_threads = 0;
	int total_count = 0;
	int remaining = 0;
	const std::function<void (int, int)> *task = nullptr;
	std::exception_ptr worker_exception;

	static thread_local bool in_worker;

	void WorkerLoop(int index) {
		in_worker = true;
		uint64_t seen = 0;
		for (;;) {
			int start = 0, end = 0;
			const std::function<void (int, int)> *fn = nullptr;
			{
				std::unique_lock lock(work_mutex);
				cv_work.wait(lock, [&] { return stop || (generation != seen && index < active_threads); });
				if (stop) return;
				seen = generation;
				fn = task;
				start = static_cast<int>(int64_t(total_count) * index / active_threads);
				end = static_cast<int>(int64_t(total_count) * (index + 1) / active_threads);
			}
			std::exception_ptr local_exc;
			try {
				(*fn)(start, end);
			}
			catch (...) {
				local_exc = std::current_exception();
			}
			{
				std::lock_guard lock(work_mutex);
				if (local_exc && !worker_exception)
					worker_exception = local_exc;
				if (--remaining == 0)
					cv_done.notify_one();
			}
		}
	}

	void Shutdown() {
		{
			std::lock_guard lock(work_mutex);
			stop = true;
		}
		cv_work.notify_all();
		for (auto& w : workers) {
			if (w.joinable()) w.join();
		}
		workers.clear();
	}

public:
	ParallelPool() {
		int const max_threads = std::clamp<int>(std::thread::hardware_concurrency(), 1, 16);
		workers.reserve(max_threads - 1);
		try {
			for (int i = 1; i < max_threads; ++i)
				workers.emplace_back(&ParallelPool::WorkerLoop, this, i);
		}
		catch (...) {
			Shutdown();
			throw;
		}
	}

	~ParallelPool() { Shutdown(); }

	void Run(int count, std::function<void (int, int)> const& func) {
		if (count <= 0) return;
		int const max_threads = static_cast<int>(workers.size()) + 1;
		int const threads = std::clamp(count / 16, 1, max_threads);
		if (threads <= 1 || in_worker) {
			func(0, count);
			return;
		}

		std::unique_lock call_lock(call_mutex);
		{
			std::lock_guard lock(work_mutex);
			active_threads = threads;
			total_count = count;
			remaining = threads - 1;
			task = &func;
			worker_exception = nullptr;
			++generation;
		}
		cv_work.notify_all();

		std::exception_ptr main_exception;
		try {
			func(0, count / threads);
		}
		catch (...) {
			main_exception = std::current_exception();
		}

		{
			std::unique_lock lock(work_mutex);
			cv_done.wait(lock, [&] { return remaining == 0; });
			if (!main_exception) main_exception = worker_exception;
			worker_exception = nullptr;
			task = nullptr;
		}
		if (main_exception) std::rethrow_exception(main_exception);
	}
};

thread_local bool ParallelPool::in_worker = false;
}

namespace agi::hdr {
bool ColorInfo::IsSupported() const {
	double kr, kb;
	return (transfer == TRANSFER_PQ || transfer == TRANSFER_HLG) && (matrix == 0 || get_coefficients(matrix, kr, kb));
}

bool IsKnownPrimaries(int primaries) {
	return get_primaries(primaries) != nullptr;
}

int ResolvePrimaries(int primaries, bool is_hdr) {
	return IsKnownPrimaries(primaries) ? primaries : is_hdr ? PRIMARIES_BT2020 : PRIMARIES_BT709;
}

double PQToLinear(double value) {
	return pq_to_linear(value);
}

double LinearToPQ(double luminance) {
	return linear_to_pq(luminance);
}

bool GetPrimariesMatrix(int from, int to, Matrix &result) {
	auto const source = get_primaries(from), target = get_primaries(to);
	auto const& a = source ? *source : bt709;
	auto const& b = target ? *target : bt709;
	auto m = rgb_to_xyz(a);
	if (a.w[0] != b.w[0] || a.w[1] != b.w[1])
		m = multiply(adapt_white(a, b), m);
	result = multiply(invert(rgb_to_xyz(b)), m);
	return source && target;
}

void ParallelFor(int count, std::function<void (int start, int end)> const& func) {
	static ParallelPool pool;
	pool.Run(count, func);
}

void ToRGB(Planes const& planes, ColorInfo const& color, std::vector<uint16_t> &rgb) {
	if (planes.width <= 0 || planes.height <= 0) {
		rgb.clear();
		return;
	}
	if (planes.depth < 8 || planes.depth > 16)
		throw agi::InternalError("Bit depth isn't supported");

	int const width = planes.width;
	rgb.resize(size_t(width) * planes.height * 3);

	// Range of the values as in ITU-T H.273
	float const max = (1 << planes.depth) - 1;
	int const shift = planes.depth - 8;
	float const luma_offset = color.full_range ? 0 : 16 << shift;
	float const luma_scale = 65535 / (color.full_range ? max : float(219 << shift));

	auto get_row = [&](int plane, int y) {
		return reinterpret_cast<const uint16_t *>(planes.data[plane] + y * planes.stride[plane]);
	};

	if (color.matrix == 0) {
		ParallelFor(planes.height, [&](int start, int end) {
			for (int y = start; y < end; ++y) {
				auto const g = get_row(0, y), b = get_row(1, y), r = get_row(2, y);
				auto dst = &rgb[size_t(y) * width * 3];
				for (int x = 0; x < width; ++x) {
					dst[3 * x] = to_16bit((r[x] - luma_offset) * luma_scale);
					dst[3 * x + 1] = to_16bit((g[x] - luma_offset) * luma_scale);
					dst[3 * x + 2] = to_16bit((b[x] - luma_offset) * luma_scale);
				}
			}
		});
		return;
	}

	double kr, kb;
	if (!get_coefficients(color.matrix, kr, kb))
		throw agi::InternalError("Matrix isn't supported");
	double const kg = 1 - kr - kb;
	float const chroma_offset = 128 << shift;
	double const chroma_scale = 65535 / (color.full_range ? max : double(224 << shift));
	float const r_v = 2 * (1 - kr) * chroma_scale;
	float const g_u = -2 * (1 - kb) * kb / kg * chroma_scale;
	float const g_v = -2 * (1 - kr) * kr / kg * chroma_scale;
	float const b_u = 2 * (1 - kb) * chroma_scale;

	// Position of chroma: 1 left, 2 center, 3 top left, 4 top, 5 bottom left, 6 bottom
	int const location = planes.chroma_location ? planes.chroma_location : color.full_range ? 2 : 1;
	bool const centered_x = location == 2 || location == 4 || location == 6;
	bool const centered_y = location == 1 || location == 2;
	int const lines_above = location == 5 || location == 6 ? 1 : 0;
	int const chroma_width = planes.half_width ? (width + 1) / 2 : width;
	int const last_line = (planes.half_height ? (planes.height + 1) / 2 : planes.height) - 1;

	ParallelFor(planes.height, [&](int start, int end) {
		std::vector<float> chroma[2], full[2];
		for (auto& row : chroma) row.resize(chroma_width);
		for (auto& row : full) row.resize(width);

		for (int y = start; y < end; ++y) {
			// The two closest lines of chroma, and how much the second one counts
			int line = y, other = y;
			float weight = 0;
			if (planes.half_height) {
				line = y / 2;
				if (centered_y) {
					other = y & 1 ? line + 1 : line - 1;
					weight = 0.25f;
				}
				else if ((y & 1) != lines_above) {
					other = lines_above ? line - 1 : line + 1;
					weight = 0.5f;
				}
				other = std::clamp(other, 0, last_line);
			}

			for (int i = 0; i < 2; ++i) {
				auto const a = get_row(i + 1, line), b = get_row(i + 1, other);
				auto dst = chroma[i].data();
				for (int x = 0; x < chroma_width; ++x)
					dst[x] = a[x] * (1 - weight) + b[x] * weight - chroma_offset;
				if (planes.half_width)
					upsample_row(dst, full[i].data(), width, centered_x);
				else
					full[i].swap(chroma[i]);
			}

			auto const luma = get_row(0, y);
			auto const u = full[0].data(), v = full[1].data();
			auto dst = &rgb[size_t(y) * width * 3];
			for (int x = 0; x < width; ++x) {
				float const l = (luma[x] - luma_offset) * luma_scale;
				dst[3 * x] = to_16bit(l + r_v * v[x]);
				dst[3 * x + 1] = to_16bit(l + g_u * u[x] + g_v * v[x]);
				dst[3 * x + 2] = to_16bit(l + b_u * u[x]);
			}
		}
	});
}

ToneMapper::ToneMapper(ColorInfo const& color)
: color(color)
, linear(65536)
, scale(65536)
, encode(65536)
{
	bool const is_hlg = color.transfer == TRANSFER_HLG;
	double const white = DEFAULT_REFERENCE_WHITE;
	double const peak = std::max(is_hlg ? HLG_PEAK : get_luminance(color.peak, 1000.), white);

	for (int i = 0; i < 65536; ++i) {
		double const value = i / 65535.;
		linear[i] = is_hlg ? hlg_to_scene(value) : pq_to_linear(value);
		encode[i] = static_cast<uint8_t>(linear_to_srgb(value * value) * 255 + 0.5);
		double const luminance = is_hlg ? value * value * HLG_PEAK : linear[i];
		scale[i] = luminance > 0 ? tone_map(std::min(luminance, peak), white, peak) / luminance / white : 0;
	}
	if (is_hlg) {
		ootf.resize(65536);
		for (int i = 1; i < 65536; ++i)
			ootf[i] = HLG_PEAK * std::pow(i / 65535., 2 * (HLG_GAMMA - 1));
	}

	auto const primaries = ResolvePrimaries(color.primaries, true);
	Matrix m;
	GetPrimariesMatrix(primaries, PRIMARIES_BT709, m);
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j) matrix[i][j] = m[i][j];
	auto const xyz = rgb_to_xyz(*get_primaries(primaries));
	for (int i = 0; i < 3; ++i) luma[i] = xyz[1][i];
}

void ToneMapper::Convert(const uint16_t *rgb, uint8_t *bgr0, size_t pixels) const {
	auto sqrt_index = [](float value) { return static_cast<int>(std::sqrt(clamp_safe(value, 0.f, 1.f)) * 65535 + 0.5f); };
	bool const is_hlg = !ootf.empty();

	for (size_t i = 0; i < pixels; ++i, rgb += 3, bgr0 += 4) {
		float r = linear[rgb[0]], g = linear[rgb[1]], b = linear[rgb[2]];
		float factor;
		if (is_hlg) {
			// The brightness depends on the luminance, not on each component
			factor = ootf[sqrt_index(luma[0] * r + luma[1] * g + luma[2] * b)];
			factor *= scale[sqrt_index(std::max({r, g, b}) * factor / float(HLG_PEAK))];
		}
		else
			factor = scale[std::max({rgb[0], rgb[1], rgb[2]})];
		r *= factor;
		g *= factor;
		b *= factor;
		for (int c = 0; c < 3; ++c)
			bgr0[2 - c] = encode[sqrt_index(matrix[c][0] * r + matrix[c][1] * g + matrix[c][2] * b)];
		bgr0[3] = 0;
	}
}

std::shared_ptr<const ToneMapper> GetToneMapper(ColorInfo const& color) {
	// Key only on fields that affect the LUTs, normalizing NaN peaks
	auto normalize = [](ColorInfo const& c) {
		bool const is_hlg = c.transfer == TRANSFER_HLG;
		return std::tuple{
			ResolvePrimaries(c.primaries, true),
			is_hlg,
			is_hlg ? HLG_PEAK : get_luminance(c.peak, 1000.)
		};
	};
	static std::mutex mutex;
	static std::shared_ptr<const ToneMapper> last;
	std::lock_guard<std::mutex> lock(mutex);
	if (!last || normalize(last->GetColorInfo()) != normalize(color))
		last = std::make_shared<ToneMapper>(color);
	return last;
}

ColorConverter::ColorConverter(int from_primaries, int from_transfer, int to_primaries, int to_transfer, double white)
: from(from_transfer)
, to(to_transfer)
, is_needed(from_primaries != to_primaries || from_transfer != to_transfer)
, same_primaries(from_primaries == to_primaries)
, white(get_luminance(white, DEFAULT_REFERENCE_WHITE))
{
	if (!same_primaries)
		GetPrimariesMatrix(from_primaries, to_primaries, matrix);
	auto get_luma = [](int primaries) {
		auto const known = get_primaries(primaries);
		return rgb_to_xyz(known ? *known : bt709)[1];
	};
	luma_from = get_luma(from_primaries);
	luma_to = get_luma(to_primaries);
}

bool ColorConverter::Convert(float (&rgb)[3]) const {
	if (!is_needed) return true;

	auto get_luminance_3 = [](std::array<double, 3> const& color, std::array<double, 3> const& luma) {
		return color[0] * luma[0] + color[1] * luma[1] + color[2] * luma[2];
	};

	// To cd/m^2
	std::array<double, 3> color;
	for (int i = 0; i < 3; ++i) {
		double const value = clamp_safe(rgb[i], 0.f, 1.f);
		switch (from) {
			case TRANSFER_PQ:     color[i] = pq_to_linear(value); break;
			case TRANSFER_HLG:    color[i] = hlg_to_scene(value); break;
			case TRANSFER_LINEAR: color[i] = value * white; break;
			default:              color[i] = srgb_to_linear(value) * white; break;
		}
	}
	if (from == TRANSFER_HLG) {
		double const luminance = get_luminance_3(color, luma_from);
		double const factor = luminance > 0 ? HLG_PEAK * std::pow(luminance, HLG_GAMMA - 1) : 0;
		for (auto& value : color) value *= factor;
	}

	// Tiny differences are only rounding errors
	constexpr double tolerance = 0.001;
	bool fits = true;
	std::array<double, 3> result;
	if (same_primaries) {
		result = color;
	}
	else {
		double const max = std::max({color[0], color[1], color[2]});
		for (int i = 0; i < 3; ++i) {
			double const value = matrix[i][0] * color[0] + matrix[i][1] * color[1] + matrix[i][2] * color[2];
			if (value < -tolerance * max) fits = false;
			result[i] = std::max(value, 0.);
		}
	}

	if (to == TRANSFER_HLG) {
		double const luminance = get_luminance_3(result, luma_to) / HLG_PEAK;
		double const factor = luminance > 0 ? std::pow(luminance, 1 / HLG_GAMMA - 1) / HLG_PEAK : 0;
		for (auto& value : result) value *= factor;
	}
	double const limit = to == TRANSFER_PQ ? PQ_PEAK : to == TRANSFER_HLG ? 1 : white;
	for (int i = 0; i < 3; ++i) {
		double value = result[i];
		if (value > limit * (1 + tolerance)) fits = false;
		switch (to) {
			case TRANSFER_PQ:     value = linear_to_pq(std::min(value, PQ_PEAK)); break;
			case TRANSFER_HLG:    value = scene_to_hlg(value); break;
			case TRANSFER_LINEAR: value /= white; break;
			default:              value = linear_to_srgb(value / white); break;
		}
		rgb[i] = clamp_safe(value, 0., 1.);
	}
	return fits;
}

Color16 ConvertColor(ColorConverter const& converter, Color16 color, bool *fits) {
	// This is exact if nothing has to be converted
	float rgb[] = {color.r / 65535.f, color.g / 65535.f, color.b / 65535.f};
	bool const result = converter.Convert(rgb);
	if (fits) *fits = result;
	return {unit_to_16bit(rgb[0]), unit_to_16bit(rgb[1]), unit_to_16bit(rgb[2])};
}

void DialogueLayer::DrawSigns(std::vector<Region> const& regions, uint16_t *rgb, int frame_width, int frame_height, ToneMapper const& mapper) {
	// Only the area with dialogue is needed
	int left = frame_width, top = frame_height, right = 0, bottom = 0;
	for (auto const& region : regions) {
		if (!region.is_dialogue) continue;
		left = std::min(left, region.x);
		top = std::min(top, region.y);
		right = std::max(right, region.x + region.width);
		bottom = std::max(bottom, region.y + region.height);
	}
	x = std::max(left, 0);
	y = std::max(top, 0);
	width = std::max(std::min(right, frame_width) - x, 0);
	height = std::max(std::min(bottom, frame_height) - y, 0);
	if (width == 0 || height == 0) width = height = 0;
	pixels.assign(size_t(width) * height * 4, 0);

	for (auto const& region : regions) {
		int const start_x = std::max(region.x, 0), end_x = std::min(region.x + region.width, frame_width);
		int const start_y = std::max(region.y, 0), end_y = std::min(region.y + region.height, frame_height);
		if (start_x >= end_x || start_y >= end_y) continue;

		auto draw_rows = [&](int start, int end) {
			for (int line = start_y + start; line < start_y + end; ++line) {
				auto source = reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(region.pixels)
					+ (line - region.y) * region.stride) + (start_x - region.x) * 4;
				bool const in_layer = line >= y && line < y + height;
				auto const layer = in_layer ? &pixels[size_t(line - y) * width * 4] : nullptr;
				auto video = rgb + (size_t(line) * frame_width + start_x) * 3;

				for (int column = start_x; column < end_x; ++column, source += 4, video += 3) {
					uint32_t const alpha = source[3], transparency = 65535 - alpha;
					if (alpha == 0) continue;
					auto const above = layer && column >= x && column < x + width ? layer + (column - x) * 4 : nullptr;

					if (region.is_dialogue) {
						for (int i = 0; i < 4; ++i)
							above[i] = std::min<uint32_t>(source[i] + multiply(above[i], transparency), 65535u);
						continue;
					}

					for (int i = 0; i < 3; ++i)
						video[i] = std::min<uint32_t>(source[i] + multiply(video[i], transparency), 65535u);
					if (!above || above[3] == 0) continue;

					// This part of the sign covers dialogue. With S for the sign, D for
					// dialogue and V for the video, it has to be S + (1 - Sa) * (D + (1 - Da) * V),
					// which is Da * S + (1 - Sa) * D + (1 - Da) * (S + (1 - Sa) * V). The last
					// part has just been drawn.
					uint16_t color[3];
					for (int i = 0; i < 3; ++i)
						color[i] = std::min<uint32_t>((source[i] * 65535u + alpha / 2) / alpha, 65535);
					uint8_t converted[4];
					mapper.Convert(color, converted, 1);
					uint32_t const covered = multiply(above[3], alpha);
					for (int i = 0; i < 3; ++i)
						above[i] = std::min(multiply(converted[2 - i] * 257, covered) + multiply(above[i], transparency), 65535u);
				}
			}
		};

		int const region_rows = end_y - start_y;
		if (int64_t(region_rows) * (end_x - start_x) >= 4096)
			ParallelFor(region_rows, draw_rows);
		else
			draw_rows(0, region_rows);
	}
}

void DialogueLayer::Draw(uint8_t *bgr0, ptrdiff_t stride) const {
	if (width <= 0 || height <= 0) return;
	ParallelFor(height, [&](int start, int end) {
		for (int line = start; line < end; ++line) {
			auto source = &pixels[size_t(line) * width * 4];
			auto dst = bgr0 + (y + line) * stride + x * 4;
			for (int column = 0; column < width; ++column, source += 4, dst += 4) {
				if (source[3] == 0) continue;
				for (int i = 0; i < 3; ++i)
					dst[2 - i] = (std::min(source[i] + multiply(dst[2 - i] * 257, 65535 - source[3]), 65535u) + 128) / 257;
			}
		}
	});
}
}
