/*
 * PR2-01: Dill ABC exposure (teaching-scale L0).
 *
 * 精度话术硬约束（逐字）：教学级 L0 Dill 单层近似非工程级。
 * 本文件只实现曝光阶段的光酸代理量与 Dill 吸收深度衰减；
 * 不含 PEB / 显影 / LER（PR2-03+），不产出"真值/可流片"结论。
 */

#include "Resist.h"

#include "Constants.h"
#include "Json.h"

#include <cmath>
#include <cstddef>
#include <limits>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

/* 非法/非有限查询入参统一钳到 0；有限输入按原值参与计算，见 Resist.h 契约。 */
double sanitize_intensity(double value) {
    if (!std::isfinite(value) || value < 0.0) {
        return 0.0;
    }
    return value;
}

double sanitize_depth(double value) {
    if (!std::isfinite(value) || value < 0.0) {
        return 0.0;
    }
    return value;
}

/*
 * C[cm^2/mJ] * D[mJ/cm^2] 的无量纲指数，SI 侧复用 EuvConstants：
 *   C_SI [m^2/J]  = C * EuvConstants::cm2_to_m2 / EuvConstants::mJ_to_J
 *   D_SI [J/m^2]  = EuvConstants::dose_mJ_cm2_to_J_m2(D)
 *   C_SI * D_SI   = C * D （数值一致，不新增任何换算因子）
 * 再乘归一化强度得到有效曝光量；非正强度直接返回 0，避免 0 * inf -> NaN。
 */
double exposure_exponent(const EuvDillParams& params,
                         double weighted_intensity) {
    if (!(weighted_intensity > 0.0)) {
        return 0.0;
    }
    const double c_si = params.C *
                        (EuvConstants::cm2_to_m2 / EuvConstants::mJ_to_J);
    const double dose_si =
        EuvConstants::dose_mJ_cm2_to_J_m2(params.dose_mJ_cm2);
    return c_si * dose_si * weighted_intensity;
}

/* Stable textual form used by metadata_json(); integers get a ".0" suffix. */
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

EuvDillExposure::EuvDillExposure(const EuvDillParams& params)
    : params_(params) {
    /* --- invalid-parameter clamping (no throw, no crash) --- */
    if (!std::isfinite(params_.A) || params_.A < 0.0) {
        params_.A = 0.0;
    }
    if (!std::isfinite(params_.B) || params_.B < 0.0) {
        params_.B = 0.0;
    }
    if (!std::isfinite(params_.C) || params_.C <= 0.0) {
        params_.C = EuvDillParams().C;
    }
    if (!std::isfinite(params_.thickness_nm) ||
        params_.thickness_nm <= 0.0) {
        params_.thickness_nm = EuvDillParams().thickness_nm;
    }
    if (!std::isfinite(params_.dose_mJ_cm2) ||
        params_.dose_mJ_cm2 < 0.0) {
        params_.dose_mJ_cm2 = 0.0;
    }
}

double EuvDillExposure::acid_concentration(double intensity,
                                            double depth_nm) const {
    /*
     * 单层近似：先按 M = 1 算深度衰减 I(z)，再代入
     *   1 - exp(-C * I(z) * D) = 1 - M(D_eff)
     * 得到教学量级光酸生成代理量，不是真实化学浓度。
     */
    const double intensity_z = intensity_at_depth(intensity, depth_nm);
    if (!(intensity_z > 0.0)) {
        return 0.0;
    }
    const double exponent = exposure_exponent(params_, intensity_z);
    if (!(exponent > 0.0)) {
        return 0.0;
    }
    if (!std::isfinite(exponent)) {
        return 1.0;
    }
    /* expm1(-x) = exp(-x) - 1，等价于 1 - exp(-x)，小剂量时数值更稳定。 */
    return -std::expm1(-exponent);
}

double EuvDillExposure::intensity_at_depth(double intensity0,
                                            double depth_nm) const {
    const double i0 = sanitize_intensity(intensity0);
    const double z = sanitize_depth(depth_nm);
    const double absorption = params_.A + params_.B; /* M 取曝光前初值 1 */
    if (!(z > 0.0) || !(absorption > 0.0)) {
        return i0;
    }
    const double exponent = absorption * z;
    if (!std::isfinite(exponent)) {
        return 0.0;
    }
    return i0 * std::exp(-exponent);
}

std::vector<double> EuvDillExposure::expose_grid(
    const std::vector<double>& intensity_grid, int width, int height,
    double depth_nm) const {
    if (width <= 0 || height <= 0) {
        return std::vector<double>();
    }
    const std::size_t w = static_cast<std::size_t>(width);
    const std::size_t h = static_cast<std::size_t>(height);
    if (w > std::numeric_limits<std::size_t>::max() / h) {
        return std::vector<double>();
    }
    const std::size_t count = w * h;

    std::vector<double> result;
    result.reserve(count);
    for (std::size_t index = 0u; index < count; ++index) {
        const double input = index < intensity_grid.size()
                                 ? intensity_grid[index]
                                 : 0.0;
        result.push_back(acid_concentration(input, depth_nm));
    }
    return result;
}

std::string EuvDillExposure::metadata_json() const {
    nlohmann::json result = nlohmann::json::array();

    const std::string ref =
        std::string("teaching-scale Dill ABC placeholder, not measured resist; "
                    "nominal EUV wavelength ") +
        format_number(EuvConstants::wavelength_nm) +
        " nm (EuvConstants::wavelength_nm)";

    const auto add = [&result, &ref](const std::string& key,
                                     const std::string& value,
                                     const std::string& unit) {
        nlohmann::json item;
        item["key"] = key;
        item["value"] = value;
        item["unit"] = unit;
        item["source"] = "assumption";
        item["fidelity_level"] = EuvConstants::fidelity_level;
        item["ref"] = ref;
        result.push_back(std::move(item));
    };

    add("resist.dill_a", format_number(params_.A), "1/nm");
    add("resist.dill_b", format_number(params_.B), "1/nm");
    add("resist.dill_c", format_number(params_.C), "cm^2/mJ");
    add("resist.thickness_nm", format_number(params_.thickness_nm), "nm");
    add("resist.dose_mJ_cm2", format_number(params_.dose_mJ_cm2), "mJ/cm^2");

    return EuvJson(result).dump();
}
