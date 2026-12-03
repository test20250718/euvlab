/*
 * PR2-04: Mack development rate and sub-pixel CD extraction (teaching-scale L0).
 *
 * 精度话术硬约束（逐字）：教学级 L0 Mack 显影速率与亚像素 CD 代理，非工程级。
 * 本文件只实现归一化 Mack 型速率、指数剩余胶厚与阈值穿越亚像素定位；
 * 不含 LER/LWR/NILS/EPE 指标链（PR2-05/06），不产出"真值/可流片"结论。
 */

#include "Develop.h"

#include "Constants.h"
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

/* 查询入参/网格值的统一钳制：非有限或负数按 0 处理。 */
double sanitize_nonnegative(double value) {
    return std::isfinite(value) && value > 0.0 ? value : 0.0;
}

}  // namespace

EuvDevelopment::EuvDevelopment(const EuvDevelopParams& params) : params_(params) {
    /* 非法参数钳制策略见 Develop.h 类注释与各字段注释。 */
    if (!std::isfinite(params_.threshold) || params_.threshold < 0.0 ||
        params_.threshold > 1.0) {
        params_.threshold = 0.3;
    }
    if (!std::isfinite(params_.mack_n) || params_.mack_n <= 0.0) {
        params_.mack_n = 4.0;
    }
    if (!std::isfinite(params_.mack_m) || params_.mack_m < 0.0) {
        params_.mack_m = 0.0;
    }
    if (!std::isfinite(params_.develop_time) || params_.develop_time <= 0.0) {
        params_.develop_time = 30.0;
    }
}

double EuvDevelopment::development_rate(double acid, double inhibitor) const {
    const double a = sanitize_nonnegative(acid);
    const double inh = sanitize_nonnegative(inhibitor);
    const double m_eff = std::max(0.0, a + params_.mack_m - inh);
    const double r_max = 1.0 / params_.develop_time;
    if (!(m_eff > 0.0) || !std::isfinite(m_eff)) {
        return 0.0;
    }
    /*
     * 与 r_max * m^n / (1 + m^n) 代数等价，但先取倒数再幂，
     * 避免大 m 时 m^n 溢出；倒数溢出为 inf 时结果趋近 0，仍有限。
     */
    const double denominator = 1.0 + std::pow(1.0 / m_eff, params_.mack_n);
    const double rate = r_max / denominator;
    return std::isfinite(rate) ? rate : 0.0;
}

double EuvDevelopment::residual_thickness(double acid, double time) const {
    const double t = sanitize_nonnegative(time);
    const double rate = development_rate(acid, 0.0);
    if (!(t > 0.0) || !(rate > 0.0)) {
        return 1.0; /* 未显影：完整剩余胶厚。 */
    }
    double remaining = std::exp(-rate * t);
    if (!std::isfinite(remaining)) {
        remaining = 0.0;
    }
    return std::min(1.0, std::max(0.0, remaining));
}

double EuvDevelopment::cd_from_profile(const std::vector<double>& thickness,
                                       int width, double dx_nm,
                                       double threshold_resist) const {
    if (width <= 0 || thickness.size() < static_cast<std::size_t>(width) ||
        !std::isfinite(dx_nm) || dx_nm <= 0.0 ||
        !std::isfinite(threshold_resist) || threshold_resist < 0.0 ||
        threshold_resist > 1.0) {
        return 0.0;
    }

    const double center = 0.5 * static_cast<double>(width - 1);
    bool have_left = false;
    bool have_right = false;
    double left = 0.0;
    double right = 0.0;

    const auto above = [threshold_resist](double value) {
        const double safe = std::isfinite(value) ? value : 0.0;
        return safe >= threshold_resist;
    };
    const std::size_t w = static_cast<std::size_t>(width);
    for (std::size_t i = 0u; i + 1u < w; ++i) {
        const bool a_above = above(thickness[i]);
        const bool b_above = above(thickness[i + 1u]);
        if (a_above == b_above) {
            continue; /* 同一侧，无穿越。 */
        }
        const double a = std::isfinite(thickness[i]) ? thickness[i] : 0.0;
        const double b = std::isfinite(thickness[i + 1u]) ? thickness[i + 1u] : 0.0;
        const double span = b - a;
        double fraction = span != 0.0 ? (threshold_resist - a) / span : 0.0;
        if (!std::isfinite(fraction)) {
            fraction = 0.0;
        }
        fraction = std::min(1.0, std::max(0.0, fraction));
        const double x = static_cast<double>(i) + fraction;

        if (x <= center) {
            /* 左侧候选：取最靠近中心者（逐次覆盖即得到最大 x）。 */
            if (!have_left || x > left) {
                left = x;
                have_left = true;
            }
        }
        if (x >= center) {
            /* 右侧候选：取最靠近中心者（逐次覆盖即得到最小 x）。 */
            if (!have_right || x < right) {
                right = x;
                have_right = true;
            }
        }
    }

    if (!have_left || !have_right || !(right > left)) {
        return 0.0; /* 穿越点不足或左右重合。 */
    }
    return (right - left) * dx_nm;
}

std::vector<double> EuvDevelopment::develop_grid(
    const std::vector<double>& acid_grid, int width, int height) const {
    std::vector<double> result;
    if (width <= 0 || height <= 0) {
        return result;
    }
    const std::size_t w = static_cast<std::size_t>(width);
    const std::size_t h = static_cast<std::size_t>(height);
    if (w > std::numeric_limits<std::size_t>::max() / h) {
        return result; /* 尺寸溢出保护，不崩溃。 */
    }
    const std::size_t count = w * h;
    result.reserve(count);
    for (std::size_t index = 0u; index < count; ++index) {
        const double acid = index < acid_grid.size()
                                ? sanitize_nonnegative(acid_grid[index])
                                : 0.0;
        result.push_back(residual_thickness(acid, params_.develop_time));
    }
    return result;
}

std::string EuvDevelopment::metadata_json() const {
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

    add("resist.develop.threshold", format_number(params_.threshold),
        "normalized",
        "teaching placeholder; data/examples/params_v0.1.json default "
        "develop threshold");
    add("resist.develop.mack_n", format_number(params_.mack_n),
        "dimensionless",
        "teaching placeholder; r = r_max*m^n/(1+m^n), not measured contrast");
    add("resist.develop.mack_m", format_number(params_.mack_m),
        "dimensionless",
        "teaching placeholder; additive effective-acid offset in m_eff, "
        "not fitted Mack selectivity");
    add("resist.develop.time", format_number(params_.develop_time),
        "normalized_time",
        "teaching placeholder; r_max = 1/develop_time, not real seconds");

    return EuvJson(result).dump();
}
