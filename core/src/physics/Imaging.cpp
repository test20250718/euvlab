/*
 * PR1-08: scalar Hopkins imaging by direct source-point integration.
 * See Imaging.h for the frozen frequency-grid alignment, normalization and
 * invalid-parameter policy. Self-derived formulas; no external imaging or
 * optical library is used. 教学级（L0），非工程级。
 *
 * 精度话术硬约束（逐字）：
 * 本卡为教学级（L0）薄掩模 + 标量 Hopkins 成像模型，非工程级；不产出"真值/可流片"结论。
 */

#include "Imaging.h"

#include "Constants.h"
#include "Fft.h"
#include "Json.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr int kMaxGridDimension = 1024;

/* Clamp to [1, 1024], then round DOWN to a power of two (63 -> 32). */
int sanitize_dimension(int value) {
    if (value <= 0) {
        return 1;
    }
    if (value > kMaxGridDimension) {
        return kMaxGridDimension;
    }
    int result = 1;
    while (result <= value / 2) {
        result *= 2;
    }
    return result;
}

/* FFT bin with even-grid signed-frequency convention; see Imaging.h. */
int signed_bin(int index, int size) {
    if (size == 1) {
        return 0;
    }
    const int half = (size + 1) / 2; /* = size/2 for powers of two >= 2 */
    return index < half ? index : index - size;
}

std::string format_number(double value) {
    std::ostringstream stream;
    stream << value;
    std::string text = stream.str();
    if (text.find('.') == std::string::npos &&
        text.find('e') == std::string::npos &&
        text.find('E') == std::string::npos) {
        text += ".0";
    }
    return text;
}

struct SourcePoint {
    double sx = 0.0; /* normalized pupil coordinate */
    double sy = 0.0;
    double weight = 0.0;
};

}  // namespace

EuvAerialImage::EuvAerialImage(
    const EuvMaskParams& mask_params,
    const EuvIlluminationParams& illumination_params,
    const EuvPupilParams& pupil_params,
    const EuvImagingParams& imaging_params)
    : params_(imaging_params) {
    params_.grid_width = sanitize_dimension(params_.grid_width);
    params_.grid_height = sanitize_dimension(params_.grid_height);
    if (!std::isfinite(params_.dose_scale)) {
        params_.dose_scale = 1.0;
    }
    if (params_.dose_scale < 0.0) {
        params_.dose_scale = 0.0;
    }

    width_ = params_.grid_width;
    height_ = params_.grid_height;
    const std::size_t count = static_cast<std::size_t>(width_) *
                              static_cast<std::size_t>(height_);
    intensity_.assign(count, 0.0);

    /*
     * 采样数一致性：以 EuvImagingParams 的统一网格为准覆盖三个上游参数，
     * 再构造 Mask/Illumination/Pupil；这样 field_grid、sampled_grid 与
     * 本卡的 FFT 网格严格同尺寸，无需任何插值或重采样。
     */
    EuvMaskParams effective_mask = mask_params;
    effective_mask.grid_width = width_;
    effective_mask.grid_height = height_;
    EuvIlluminationParams effective_illum = illumination_params;
    effective_illum.grid_width = width_;
    effective_illum.grid_height = height_;
    EuvPupilParams effective_pupil = pupil_params;
    effective_pupil.grid_width = width_;
    effective_pupil.grid_height = height_;

    const EuvThinMask mask(effective_mask);
    const EuvIllumination illumination(effective_illum);
    const EuvPupil pupil(effective_pupil);

    dx_nm_ = mask.dx_nm();
    target_cd_nm_ = mask.params().cd_nm;

    std::vector<EuvComplex> spectrum;
    if (!EuvFft::fft2d(mask.field_grid(), spectrum, width_, height_, false)) {
        return; /* 钳制后的尺寸必为 2 的幂，此分支仅为防御性保护 */
    }

    /* Only mask bins with nonzero spectrum can contribute to the image. */
    std::vector<std::size_t> active_bins;
    bool row_supported = true;
    for (std::size_t index = 0u; index < count; ++index) {
        if (euv_norm_sq(spectrum[index]) > 0.0) {
            active_bins.push_back(index);
            if (static_cast<int>(index / static_cast<std::size_t>(width_)) != 0) {
                row_supported = false;
            }
        }
    }
    if (active_bins.empty() || !(dx_nm_ > 0.0) || !std::isfinite(dx_nm_)) {
        return;
    }

    const double fc = pupil.cutoff_frequency_cycles_per_nm();
    const std::vector<double> weights = illumination.sampled_grid();
    std::vector<SourcePoint> sources;
    double clear_reference = 0.0;
    for (int j = 0; j < height_; ++j) {
        const double sy =
            (static_cast<double>(j) + 0.5) / static_cast<double>(height_) *
                2.0 -
            1.0;
        for (int i = 0; i < width_; ++i) {
            const std::size_t index = static_cast<std::size_t>(j) *
                                      static_cast<std::size_t>(width_) +
                                      static_cast<std::size_t>(i);
            if (index >= weights.size() || !(weights[index] > 0.0) ||
                !std::isfinite(weights[index])) {
                continue;
            }
            const double sx =
                (static_cast<double>(i) + 0.5) / static_cast<double>(width_) *
                    2.0 -
                1.0;
            SourcePoint source;
            source.sx = sx;
            source.sy = sy;
            source.weight = weights[index];
            sources.push_back(source);

            /*
             * Clear-mask reference I_clear = sum_s w_s |P(-s)|^2:
             * DC 处的偏移频率为 -s_phys；通带内 P 是单位模相位因子。
             */
            if (pupil.passes_frequency(-sx * fc, -sy * fc)) {
                clear_reference += source.weight;
            }
        }
    }
    if (sources.empty() || !(clear_reference > 0.0) ||
        !std::isfinite(clear_reference)) {
        return; /* 空光源 / DC 全部被挡：输出保持全 0，不做除零 */
    }

    std::vector<EuvComplex> filtered(count, EuvComplex(0.0, 0.0));
    std::vector<EuvComplex> row_spectrum(static_cast<std::size_t>(width_));
    std::vector<EuvComplex> row_image;
    std::vector<EuvComplex> image;
    std::vector<double> accumulated(count, 0.0);

    for (const SourcePoint& source : sources) {
        std::fill(filtered.begin(), filtered.end(), EuvComplex(0.0, 0.0));

        /* fl = (fx - s_phys_x, fy - s_phys_y), in cycles/nm. */
        const double shift_x = source.sx * fc;
        const double shift_y = source.sy * fc;
        for (const std::size_t index : active_bins) {
            const int kx = static_cast<int>(index % static_cast<std::size_t>(width_));
            const int ky = static_cast<int>(index / static_cast<std::size_t>(width_));
            const double fx = static_cast<double>(signed_bin(kx, width_)) /
                              (static_cast<double>(width_) * dx_nm_);
            const double fy = static_cast<double>(signed_bin(ky, height_)) /
                              (static_cast<double>(height_) * dx_nm_);
            const double flx = fx - shift_x;
            const double fly = fy - shift_y;
            if (!pupil.passes_frequency(flx, fly)) {
                continue; /* 通带外 P=0 */
            }
            const double phase = pupil.defocus_phase_rad(flx, fly) +
                                 pupil.aberration_phase_rad(flx, fly);
            filtered[index] =
                spectrum[index] * EuvComplex(std::cos(phase), std::sin(phase));
        }

        if (row_supported) {
            /*
             * 1D 掩模的频谱只落在 ky=0 行：2D 逆变换等价于
             *   1) 对 x 做长度 width 的逆 FFT（已除以 width）；
             *   2) y 方向只有 DC 项，逆 FFT 再除以 height 且沿 y 恒定。
             * 这与调用 fft2d(..., inverse=true) 逐点完全相同，
             * 只是跳过对全零行的无用变换。
             */
            for (int kx = 0; kx < width_; ++kx) {
                row_spectrum[static_cast<std::size_t>(kx)] =
                    filtered[static_cast<std::size_t>(kx)];
            }
            if (!EuvFft::fft1d(row_spectrum, row_image, true)) {
                return;
            }
            const double inv_height = 1.0 / static_cast<double>(height_);
            for (int j = 0; j < height_; ++j) {
                const std::size_t row = static_cast<std::size_t>(j) *
                                        static_cast<std::size_t>(width_);
                for (int i = 0; i < width_; ++i) {
                    const EuvComplex amplitude =
                        row_image[static_cast<std::size_t>(i)] * inv_height;
                    accumulated[row + static_cast<std::size_t>(i)] +=
                        source.weight * euv_norm_sq(amplitude);
                }
            }
        } else {
            if (!EuvFft::fft2d(filtered, image, width_, height_, true)) {
                return;
            }
            for (std::size_t index = 0u; index < count; ++index) {
                accumulated[index] += source.weight * euv_norm_sq(image[index]);
            }
        }
    }

    const double inv_reference = 1.0 / clear_reference;
    for (std::size_t index = 0u; index < count; ++index) {
        const double value = accumulated[index] * inv_reference * params_.dose_scale;
        intensity_[index] = std::isfinite(value) ? std::min(1.0, std::max(0.0, value))
                                                 : 0.0;
    }
}

double EuvAerialImage::nils(double threshold, int row) const {
    if (row < 0 || row >= height_ || target_cd_nm_ <= 0.0 ||
        !std::isfinite(threshold) || threshold <= 0.0 || threshold >= 1.0 ||
        width_ <= 1 || !(dx_nm_ > 0.0)) {
        return 0.0;
    }

    const std::size_t base = static_cast<std::size_t>(row) *
                             static_cast<std::size_t>(width_);
    double best_slope = 0.0;
    for (int i = 0; i < width_; ++i) {
        const int next = (i + 1) % width_;
        const int prev = (i + width_ - 1) % width_;
        const double value = intensity_[base + static_cast<std::size_t>(i)];
        const double value_next = intensity_[base + static_cast<std::size_t>(next)];
        if (!std::isfinite(value) || !std::isfinite(value_next) ||
            value == value_next) {
            continue;
        }
        /* 穿越判定含端点相等，用严格乘积符号判断是否跨过 threshold。 */
        if ((value - threshold) * (value_next - threshold) > 0.0) {
            continue;
        }
        const double value_prev = intensity_[base + static_cast<std::size_t>(prev)];
        if (!std::isfinite(value_prev)) {
            continue;
        }
        const double slope = std::fabs((value_next - value_prev) /
                                       (2.0 * dx_nm_));
        if (std::isfinite(slope) && slope > best_slope) {
            best_slope = slope;
        }
    }
    if (!(best_slope > 0.0)) {
        return 0.0;
    }
    return (target_cd_nm_ / threshold) * best_slope;
}

std::string EuvAerialImage::metadata_json() const {
    nlohmann::json result = nlohmann::json::array();

    const auto add = [&result](const std::string& key,
                               const std::string& value,
                               const std::string& unit,
                               const std::string& source,
                               const std::string& ref) {
        nlohmann::json item;
        item["key"] = key;
        item["value"] = value;
        item["unit"] = unit;
        item["source"] = source;
        item["fidelity_level"] = EuvConstants::fidelity_level;
        item["ref"] = ref;
        result.push_back(std::move(item));
    };

    add("imaging.model", "scalar_hopkins_source_integration", "identifier",
        "definition",
        "teaching-level L0 scalar Hopkins imaging: direct incoherent "
        "summation over source points; mathematically equivalent to "
        "TCC/SOCS but without eigen-decomposition");
    add("imaging.fidelity_level", EuvConstants::fidelity_level, "grade",
        "definition",
        "教学级（L0）薄掩模 + 标量 Hopkins 成像模型，非工程级；不产出真值/可流片结论");
    add("imaging.grid_width", std::to_string(width_), "samples", "assumption",
        "teaching-scale power-of-two unified imaging grid; overrides upstream grids");
    add("imaging.grid_height", std::to_string(height_), "samples", "assumption",
        "teaching-scale power-of-two unified imaging grid; overrides upstream grids");
    add("imaging.dx_nm", format_number(dx_nm_), "nm", "assumption",
        "mask.dx_nm() = pitch / unified grid width; one pitch spans the FFT aperture");
    add("imaging.dose_scale", format_number(params_.dose_scale), "dimensionless",
        "assumption",
        "teaching-scale dose multiplier applied only to the normalized aerial image");
    add("imaging.normalization", "clear_mask_reference", "identifier",
        "definition",
        "divide by sum_s w_s |P(-s)|^2 of an all-transparent mask; clamp to [0,1]");
    add("imaging.nils_cd", "mask_target_cd", "identifier", "definition",
        "NILS uses the frozen 1D mask target CD, not the sampled crossing spacing");
    add("imaging.frequency_mapping", "signed_fft_bin_over_width_times_dx",
        "identifier", "definition",
        "fx=kx_signed/(width*dx_nm); source sx*fc with fc=NA/lambda");
    add("imaging.notes",
        "标量 Hopkins 光源点积分；薄掩模近似，非工程级，不含光刻胶与显影（PR2）",
        "text", "assumption",
        "teaching-grade L0 scalar imaging only; no resist, development or CD extraction");

    return EuvJson(result).dump();
}
