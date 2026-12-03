/*
 * PR2-06: NILS / EPE / CD metric extraction (teaching-scale L0).
 *
 * 精度话术硬约束（逐字）：教学级 L0 指标提取，非工程级；不确定带为占位值，非真实量测统计。
 *
 * 公式自行推导：NILS 的中心差分穿越搜索与 EuvAerialImage::nils 逐字同构，
 * 只是输入从整幅图+行号换成单行；CD 直接委托 PR2-04 的
 * EuvDevelopment::cd_from_profile；EPE 是两者之差并沿用 CD 的不确定带。
 * 不修改任何既有模块，不含 Bossung/工艺窗口与 CLI 全链。
 */

#include "Metrics.h"

#include "Constants.h"
#include "Develop.h"
#include "Json.h"

#include <cmath>
#include <cstddef>
#include <nlohmann/json.hpp>
#include <utility>

namespace {

/* 统一构造出口：保证每项的 fidelity_level 都来自冻结常量，且数值有限。 */
EuvMetricValue make_metric(const std::string& name, double value,
                           const std::string& unit, double uncertainty) {
    EuvMetricValue result;
    result.name = name;
    result.value = std::isfinite(value) ? value : 0.0;
    result.unit = unit;
    result.fidelity_level = EuvConstants::fidelity_level;
    result.uncertainty =
        std::isfinite(uncertainty) && uncertainty >= 0.0 ? uncertainty : 0.0;
    return result;
}

}  // namespace

EuvMetrics::EuvMetrics(const EuvMetricsParams& params) : params_(params) {
    /* 非法参数钳制策略见 Metrics.h 类注释。 */
    if (!std::isfinite(params_.target_cd_nm) || params_.target_cd_nm <= 0.0) {
        params_.target_cd_nm = 50.0;
    }
    if (!std::isfinite(params_.epe_threshold) || params_.epe_threshold <= 0.0 ||
        params_.epe_threshold >= 1.0) {
        params_.epe_threshold = 0.3;
    }
    if (!std::isfinite(params_.cd_uncertainty_nm) ||
        params_.cd_uncertainty_nm < 0.0) {
        params_.cd_uncertainty_nm = 2.0;
    }
}

EuvMetricValue EuvMetrics::nils_from_aerial(
    const std::vector<double>& intensity_row, int width, double dx_nm,
    double threshold) const {
    EuvMetricValue result = make_metric("NILS", 0.0, "dimensionless", 0.0);

    if (width <= 1 ||
        intensity_row.size() < static_cast<std::size_t>(width) ||
        !std::isfinite(dx_nm) || dx_nm <= 0.0 ||
        !std::isfinite(threshold) || threshold <= 0.0 || threshold >= 1.0 ||
        !(params_.target_cd_nm > 0.0)) {
        return result;
    }

    /*
     * 与 EuvAerialImage::nils 同构：对 i=0..width-1，用 (i,i+1) 判穿越，
     * 用周期边界的 (i-1,i+1) 算中心差分，取最大斜率穿越点。
     */
    double best_slope = 0.0;
    for (int i = 0; i < width; ++i) {
        const int next = (i + 1) % width;
        const int prev = (i + width - 1) % width;
        const double value =
            intensity_row[static_cast<std::size_t>(i)];
        const double value_next =
            intensity_row[static_cast<std::size_t>(next)];
        if (!std::isfinite(value) || !std::isfinite(value_next) ||
            value == value_next) {
            continue;
        }
        /* 严格乘积符号判穿越，端点相等视为穿越（与成像层一致）。 */
        if ((value - threshold) * (value_next - threshold) > 0.0) {
            continue;
        }
        const double value_prev =
            intensity_row[static_cast<std::size_t>(prev)];
        if (!std::isfinite(value_prev)) {
            continue;
        }
        const double slope =
            std::fabs((value_next - value_prev) / (2.0 * dx_nm));
        if (std::isfinite(slope) && slope > best_slope) {
            best_slope = slope;
        }
    }
    if (!(best_slope > 0.0)) {
        return result;
    }

    result.value = (params_.target_cd_nm / threshold) * best_slope;
    if (!std::isfinite(result.value)) {
        result.value = 0.0;
    }
    return result;
}

EuvMetricValue EuvMetrics::cd_from_thickness(
    const std::vector<double>& thickness_row, int width, double dx_nm,
    double threshold_resist) const {
    /* 亚像素定位完全复用 PR2-04，非法入参由其统一钳制为 0。 */
    const EuvDevelopment development{EuvDevelopParams()};
    const double cd =
        development.cd_from_profile(thickness_row, width, dx_nm, threshold_resist);
    return make_metric("CD", cd, "nm", params_.cd_uncertainty_nm);
}

EuvMetricValue EuvMetrics::epe(const std::vector<double>& thickness_row,
                               int width, double dx_nm,
                               double threshold_resist,
                               double target_cd_nm) const {
    const EuvMetricValue measured =
        cd_from_thickness(thickness_row, width, dx_nm, threshold_resist);
    double target = target_cd_nm;
    if (!std::isfinite(target) || target <= 0.0) {
        target = params_.target_cd_nm; /* 非法覆盖值回退到构造参数。 */
    }

    /*
     * 符号约定：正 = 线宽偏大，负 = 线宽偏小。
     * CD=0 表示无有效穿越点（非法输入或平坦剖面），此时 EPE 明确定义为 0，
     * 不输出 0-target 这种伪误差。
     */
    double error = 0.0;
    if (measured.value > 0.0) {
        error = measured.value - target;
    }
    return make_metric("EPE", error, "nm", params_.cd_uncertainty_nm);
}

std::vector<EuvMetricValue> EuvMetrics::all_from_profiles(
    const std::vector<double>& aerial_row,
    const std::vector<double>& thickness_row, int width, double dx_nm,
    double aerial_threshold, double resist_threshold) const {
    std::vector<EuvMetricValue> result;
    result.reserve(3u);
    result.push_back(
        nils_from_aerial(aerial_row, width, dx_nm, aerial_threshold));
    result.push_back(
        cd_from_thickness(thickness_row, width, dx_nm, resist_threshold));
    /* all_from_profiles 无覆盖入参，目标 CD 取构造参数。 */
    result.push_back(
        epe(thickness_row, width, dx_nm, resist_threshold, params_.target_cd_nm));
    return result;
}

std::string EuvMetrics::to_json(
    const std::vector<EuvMetricValue>& metrics) const {
    nlohmann::json result = nlohmann::json::array();
    for (const EuvMetricValue& metric : metrics) {
        nlohmann::json item;
        item["name"] = metric.name;
        item["value"] = std::isfinite(metric.value) ? metric.value : 0.0;
        item["unit"] = metric.unit;
        item["fidelity_level"] = metric.fidelity_level;
        item["uncertainty"] =
            std::isfinite(metric.uncertainty) && metric.uncertainty >= 0.0
                ? metric.uncertainty
                : 0.0;
        item["source"] = "assumption";
        result.push_back(std::move(item));
    }
    return EuvJson(result).dump();
}
