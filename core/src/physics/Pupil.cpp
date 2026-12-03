/*
 * PR1-07: teaching-scale (L0) geometric pupil and basic aberrations.
 * See Pupil.h for the parameter source grades, pupil coordinate convention
 * and the invalid-parameter clamping policy. No imaging / source / mask /
 * resist code lives here (Hopkins/SOCS imaging is PR1-08).
 *
 * 精度话术硬约束（逐字）：
 * 本卡为教学级（L0）几何光瞳与基础像差模型，非工程级；不声明"真值/可流片"结论。
 */

#include "Pupil.h"

#include "Constants.h"
#include "Json.h"

#include <cmath>
#include <cstddef>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <utility>

namespace {

/* pi to double precision (self-written constant, not copied from any project). */
constexpr double kPi = 3.141592653589793238462643383279502884;

/* Teaching allocation cap; see the invalid-parameter policy in Pupil.h. */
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

/* Stable textual form used by metadata_json(). */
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

}  // namespace

EuvPupil::EuvPupil(const EuvPupilParams& params)
    : params_(params) {
    /* --- invalid-parameter clamping (no throw, no crash) --- */
    if (!std::isfinite(params_.na) || params_.na <= 0.0 ||
        params_.na >= 1.0) {
        params_.na = EuvPupilParams().na;
    }
    params_.grid_width = sanitize_dimension(params_.grid_width);
    params_.grid_height = sanitize_dimension(params_.grid_height);
    if (!std::isfinite(params_.defocus_nm)) {
        params_.defocus_nm = 0.0;
    }
    if (!std::isfinite(params_.zernike_defocus)) {
        params_.zernike_defocus = 0.0;
    }
    if (!std::isfinite(params_.zernike_astig)) {
        params_.zernike_astig = 0.0;
    }
    if (!std::isfinite(params_.zernike_sphere)) {
        params_.zernike_sphere = 0.0;
    }

    cutoff_ = params_.na / EuvConstants::wavelength_nm;
}

double EuvPupil::cutoff_frequency_cycles_per_nm() const {
    return cutoff_;
}

bool EuvPupil::passes_frequency(double fx, double fy) const {
    if (!std::isfinite(fx) || !std::isfinite(fy)) {
        return false;
    }
    const double r2 = fx * fx + fy * fy;
    return r2 <= cutoff_ * cutoff_;
}

double EuvPupil::defocus_phase_rad(double fx, double fy) const {
    if (!std::isfinite(fx) || !std::isfinite(fy)) {
        return 0.0;
    }

    /*
     * 采用的主公式（物理离焦深度 d = defocus_nm，单位 nm；lambda 单位 nm）：
     *   phi_defocus(f) = pi * lambda * d * (fx^2 + fy^2).
     *
     * 自研推导（非参考代码）：
     *   方向余弦 s = lambda * f；离焦 d 造成的光程差
     *     W_pupil(f) = d * (1 - cos(theta)) ~ d * s^2 / 2
     *                = (d * lambda^2 / 2) * (fx^2 + fy^2),
     *   相位 = 2*pi*W_pupil/lambda = pi * lambda * d * (fx^2 + fy^2)。
     *
     * 与 rho 归一化写法的核对（题目要求写明采用的约定和系数）：
     *   rho = r / fc = r * lambda / na  =>  lambda * f = na * rho,
     *   故 W_pupil = (d * na^2 / 2) * rho^2。也就是说
     *   "W = (1/2) * defocus * rho^2" 里的 defocus 必须理解为 d * na^2
     *   （已吸收 na^2 的波前系数）；若把裸 d 代入该式会得到
     *   pi * d * rho^2 / lambda = pi * lambda * d * f^2 / na^2，
     *   与采用式相差 na^2 倍。本实现统一采用上面的主公式，
     *   系数 = pi * lambda * d，不含额外 na 幂次；na 仅通过 fc
     *   影响归一化半径和通带边界。
     */
    const double r2 = fx * fx + fy * fy;
    return kPi * EuvConstants::wavelength_nm * params_.defocus_nm * r2;
}

double EuvPupil::aberration_phase_rad(double fx, double fy) const {
    if (!std::isfinite(fx) || !std::isfinite(fy)) {
        return 0.0;
    }

    const double r = std::sqrt(fx * fx + fy * fy);
    const double rho = r / cutoff_; /* = r * lambda / na; rho <= 1 在通带内 */
    if (!(rho <= 1.0)) {
        return 0.0; /* rho > 1（以及异常的 NaN）统一返回 0 */
    }
    const double rho2 = rho * rho;
    const double rho4 = rho2 * rho2;

    /*
     * Noll 序号采用从 1 开始的经典编号（j=4 离焦、j=5/6 像散、j=11 球差）。
     * 各项在单位圆上正交归一：(1/pi) * integral(Z_i * Z_j) dA = delta_ij，
     * 因此系数单位是波长 RMS，相位 = 2*pi * (系数 * Z)。
     *   Z4  = sqrt(3) * (2*rho^2 - 1)
     *   Z5  = sqrt(6) * rho^2 * cos(2*theta)   （像散 cos 正交项）
     *   Z6  = sqrt(6) * rho^2 * sin(2*theta)   （sin 正交项；本卡只有一个
     *         zernike_astig 幅值并固定轴向为 0，故不启用 Z6）
     *   Z11 = sqrt(5) * (6*rho^4 - 6*rho^2 + 1)
     */
    const double z4 = std::sqrt(3.0) * (2.0 * rho2 - 1.0);
    const double theta = std::atan2(fy, fx); /* (0,0) 处为 0，Z5=0，无奇点 */
    const double z5 = std::sqrt(6.0) * rho2 * std::cos(2.0 * theta);
    const double z11 = std::sqrt(5.0) * (6.0 * rho4 - 6.0 * rho2 + 1.0);
    const double waves = params_.zernike_defocus * z4 +
                         params_.zernike_astig * z5 +
                         params_.zernike_sphere * z11;
    return 2.0 * kPi * waves;
}

std::vector<EuvComplex> EuvPupil::pupil_grid() const {
    const int width = params_.grid_width;
    const int height = params_.grid_height;

    /*
     * 频率网格约定（与 EuvIllumination 归一化网格的区别）：
     *   - 本卡是频率网格，bin 直接对应物理频率 cycles/nm：
     *       fx = (i + 0.5) / width  * 2 * fc - fc,
     *       fy = (j + 0.5) / height * 2 * fc - fc,
     *     覆盖 [-fc, fc)^2，中心原点；偶数 2 的幂尺寸没有恰好落在 (0,0) 的采样。
     *   - EuvIllumination 使用归一化光瞳坐标（半径 1、覆盖 [-1, 1)^2），
     *     返回的是强度权重且归一化到 sum = 1；本卡返回复光瞳透过率，
     *     通带内为单位模的相位因子 exp(i*phi)，通带外为 0，不做能量归一化。
     *   - row-major：行 j 列 i 的索引 = j * width + i。
     */
    std::vector<EuvComplex> grid(static_cast<std::size_t>(width) *
                                 static_cast<std::size_t>(height));
    for (int j = 0; j < height; ++j) {
        const double fy = (static_cast<double>(j) + 0.5) /
                          static_cast<double>(height) * 2.0 * cutoff_ - cutoff_;
        const std::size_t row = static_cast<std::size_t>(j) *
                                static_cast<std::size_t>(width);
        for (int i = 0; i < width; ++i) {
            const double fx = (static_cast<double>(i) + 0.5) /
                              static_cast<double>(width) * 2.0 * cutoff_ - cutoff_;
            const std::size_t index = row + static_cast<std::size_t>(i);
            if (!passes_frequency(fx, fy)) {
                grid[index] = EuvComplex(0.0, 0.0);
                continue;
            }
            const double phase = defocus_phase_rad(fx, fy) +
                                 aberration_phase_rad(fx, fy);
            grid[index] = EuvComplex(std::cos(phase), std::sin(phase));
        }
    }
    return grid;
}

std::string EuvPupil::metadata_json() const {
    nlohmann::json result = nlohmann::json::array();

    const auto add = [&result](const std::string& key,
                               const std::string& value,
                               const std::string& unit,
                               const std::string& ref) {
        nlohmann::json item;
        item["key"] = key;
        item["value"] = value;
        item["unit"] = unit;
        item["source"] = "assumption";
        item["fidelity_level"] = EuvConstants::fidelity_level;
        item["ref"] = ref;
        result.push_back(std::move(item));
    };

    add("pupil.na", format_number(params_.na), "dimensionless",
        "teaching-scale (L0) geometric-pupil NA placeholder, literature order of magnitude; not a measured projection optic");
    add("pupil.defocus_nm", format_number(params_.defocus_nm), "nm",
        "teaching-scale (L0) physical defocus depth placeholder, not an engineering-grade focus setting");
    add("pupil.zernike_defocus", format_number(params_.zernike_defocus), "waves_rms",
        "teaching-scale (L0) Noll(1-based) Z4 coefficient placeholder, not a measured wavefront");
    add("pupil.zernike_astig", format_number(params_.zernike_astig), "waves_rms",
        "teaching-scale (L0) Noll(1-based) Z5 cos(2*theta) coefficient placeholder, not a measured wavefront");
    add("pupil.zernike_sphere", format_number(params_.zernike_sphere), "waves_rms",
        "teaching-scale (L0) Noll(1-based) Z11 coefficient placeholder, not a measured wavefront");
    add("pupil.grid_width", std::to_string(params_.grid_width), "samples",
        "teaching-scale (L0) power-of-two frequency-grid width");
    add("pupil.grid_height", std::to_string(params_.grid_height), "samples",
        "teaching-scale (L0) power-of-two frequency-grid height");

    return EuvJson(result).dump();
}
