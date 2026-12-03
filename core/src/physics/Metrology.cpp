/*
 * PR2-05: LER/LWR statistics (teaching-scale L0).
 *
 * 精度话术硬约束（逐字）：教学级 L0 LER/LWR 统计（合成边缘 + 简单统计量），非工程级；
 * 真实 CD-SEM 量测与频谱分析不在范围。
 *
 * 本文件只实现合成边缘扰动、残差 3sigma、简化自相关长度与移动平均差带通；
 * 不含 NILS/EPE/CD 指标链（PR2-06）与 Bossung（PR2-07），
 * 不产出"真值/可流片"结论。
 */

#include "Metrology.h"

#include "Constants.h"
#include "Json.h"
#include "Source.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

/*
 * assumption: 与 PR2-02 EuvStochasticParams::photons_per_unit 同量级的教学占位值，
 * 只用于把剂量换算成固定的参考泊松均值；不是真实光子通量。
 */
constexpr double kPhotonsPerUnit = 1000.0;

/* assumption: 与 PR1-04 EuvSourceParams::dose_mJ_cm2 默认值同量级的参考剂量。 */
constexpr double kReferenceDose = 30.0;

/* 参考泊松均值：1000 * 30 = 30000，固定且与剂量扫描无关。 */
constexpr double kReferencePhotons = kPhotonsPerUnit * kReferenceDose;

/* 相关长度估计所需最小样本数；更少样本不做 1/e 交叉外推。 */
constexpr std::size_t kMinCorrelationSamples = 8u;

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

double sanitize_value(double value) {
    return std::isfinite(value) ? value : 0.0;
}

/* 减样本均值、除总体标准差；标准差为 0 时退化为全零序列。 */
void normalize_zero_mean_unit_std(std::vector<double>& values) {
    if (values.empty()) {
        return;
    }
    double sum = 0.0;
    for (std::size_t i = 0u; i < values.size(); ++i) {
        sum += values[i];
    }
    const double mean = sum / static_cast<double>(values.size());
    for (std::size_t i = 0u; i < values.size(); ++i) {
        values[i] -= mean;
    }

    double squared = 0.0;
    for (std::size_t i = 0u; i < values.size(); ++i) {
        squared += values[i] * values[i];
    }
    const double variance = squared / static_cast<double>(values.size());
    const double sigma = variance > 0.0 ? std::sqrt(variance) : 0.0;
    if (!(sigma > 0.0) || !std::isfinite(sigma)) {
        values.assign(values.size(), 0.0);
        return;
    }
    for (std::size_t i = 0u; i < values.size(); ++i) {
        values[i] /= sigma;
    }
}

/*
 * 残差自相关首次降到 1/e 的滞后（样本数），线性插值；失败返回 0。
 * residual 应为已减均值的序列；这里输入前再统一钳掉非有限值。
 */
double correlation_lag_samples(const std::vector<double>& residual,
                               double dx_nm) {
    if (!std::isfinite(dx_nm) || dx_nm <= 0.0 ||
        residual.size() < kMinCorrelationSamples) {
        return 0.0;
    }

    std::vector<double> clean;
    clean.reserve(residual.size());
    double energy = 0.0;
    for (std::size_t i = 0u; i < residual.size(); ++i) {
        const double value = sanitize_value(residual[i]);
        clean.push_back(value);
        energy += value * value;
    }
    if (!(energy > 0.0) || !std::isfinite(energy)) {
        return 0.0;
    }

    const double target = std::exp(-1.0);
    const std::size_t max_lag = residual.size() / 2u;
    double previous = 1.0;
    for (std::size_t lag = 1u; lag <= max_lag; ++lag) {
        double product = 0.0;
        for (std::size_t i = lag; i < clean.size(); ++i) {
            product += clean[i] * clean[i - lag];
        }
        const double acf = product / energy;
        if (!std::isfinite(acf)) {
            return 0.0;
        }
        if (acf <= target) {
            double position = static_cast<double>(lag);
            if (previous > acf) {
                const double fraction =
                    (previous - target) / (previous - acf);
                const double clamped =
                    std::min(1.0, std::max(0.0, fraction));
                position = static_cast<double>(lag - 1u) + clamped;
            }
            return position > 0.0 && std::isfinite(position) ? position : 0.0;
        }
        previous = acf;
    }
    /* 未降到 1/e：相关长度超过可估计范围，按契约返回 0，不外推。 */
    return 0.0;
}

/* 由波长换算移动平均半宽（样本）；下限 1 像素。 */
int half_width_from_wavelength(double lambda_nm, double dx_nm,
                               std::size_t count) {
    const double raw = lambda_nm / (2.0 * dx_nm);
    if (!std::isfinite(raw) || raw < 1.0) {
        return 1;
    }
    const double capped = std::min(raw, static_cast<double>(count));
    const long long rounded = std::llround(capped);
    if (rounded < 1) {
        return 1;
    }
    if (rounded > static_cast<long long>(count)) {
        return static_cast<int>(count);
    }
    return static_cast<int>(rounded);
}

/* 钳制边界的移动平均；half >= 0 且 half < values.size() 由调用方保证。 */
double moving_average(const std::vector<double>& values, std::size_t center,
                      int half) {
    const std::size_t n = values.size();
    const std::size_t radius = static_cast<std::size_t>(half);
    const std::size_t first = center > radius ? center - radius : 0u;
    const std::size_t last =
        center + radius < n ? center + radius : n - 1u;
    double sum = 0.0;
    for (std::size_t i = first; i <= last; ++i) {
        sum += sanitize_value(values[i]);
    }
    return sum / static_cast<double>(last - first + 1u);
}

}  // namespace

EuvLineEdgeRoughness::EuvLineEdgeRoughness(
    const EuvMetrologyParams& params) : params_(params) {
    /* 非法参数钳制策略见 Metrology.h 类注释与各字段注释。 */
    if (!std::isfinite(params_.edge_sample_nm) || params_.edge_sample_nm <= 0.0) {
        params_.edge_sample_nm = EuvMetrologyParams().edge_sample_nm;
    }
    if (!std::isfinite(params_.correlation_length_nm) ||
        params_.correlation_length_nm <= 0.0) {
        params_.correlation_length_nm =
            EuvMetrologyParams().correlation_length_nm;
    }
    if (!std::isfinite(params_.ler_amplitude_nm) ||
        params_.ler_amplitude_nm < 0.0) {
        params_.ler_amplitude_nm = EuvMetrologyParams().ler_amplitude_nm;
    }
    /* seed 的任意 uint32_t 位模式均合法，不钳制。 */
}

std::vector<double> EuvLineEdgeRoughness::synthetic_edge(
    int n_points, double dose_mJ_cm2) const {
    std::vector<double> result;
    if (n_points <= 0) {
        return result;
    }
    const std::size_t count = static_cast<std::size_t>(n_points);
    result.assign(count, 0.0);

    /*
     * 泊松相对噪声在 dose <= 0 时无定义：本教学模型返回全零有限序列，
     * 而不是放大到 inf。
     */
    if (!std::isfinite(dose_mJ_cm2) || dose_mJ_cm2 <= 0.0) {
        return result;
    }

    /* 固定 lambda_ref + 固定 seed + 索引：逐步可复现，且序列形状与剂量无关。 */
    std::vector<double> white(count, 0.0);
    for (std::size_t i = 0u; i < count; ++i) {
        const std::uint64_t photons = EuvPhotonStats::sample_poisson(
            kReferencePhotons, params_.seed, static_cast<std::uint64_t>(i));
        white[i] = static_cast<double>(photons);
    }
    normalize_zero_mean_unit_std(white);

    /*
     * 一阶自回归 AR(1)：rho = exp(-Delta_x / L_c)。
     * 对 AR(1) 有 ACF(k) = rho^k，因此 1/e 交叉的理论滞后
     * k = L_c / Delta_x，相关长度参数进入方式明确。
     */
    std::vector<double> colored = white;
    const double rho = std::exp(-params_.edge_sample_nm /
                                params_.correlation_length_nm);
    if (std::isfinite(rho) && rho > 0.0 && rho < 1.0) {
        const double orthogonal = std::sqrt(
            std::max(0.0, 1.0 - rho * rho));
        for (std::size_t i = 1u; i < colored.size(); ++i) {
            colored[i] = rho * colored[i - 1u] + orthogonal * white[i];
        }
    }
    normalize_zero_mean_unit_std(colored);

    /*
     * 红线第 4 条：N ∝ photons_per_unit * dose，sigma_rel ∝ 1/sqrt(N)，
     * 故相对参考剂量的边缘扰动幅度为 sqrt(reference_dose / dose)。
     * 由于 colored 已归一到 stddev=1，measure() 的 LER 随剂量严格单调下降。
     */
    const double scale = params_.ler_amplitude_nm *
                         std::sqrt(kReferenceDose / dose_mJ_cm2);
    for (std::size_t i = 0u; i < count; ++i) {
        result[i] = colored[i] * scale;
    }
    return result;
}

EuvLineEdgeRoughness::LerStats EuvLineEdgeRoughness::measure(
    const std::vector<double>& edge_positions_nm, double dx_nm) const {
    LerStats stats;
    if (edge_positions_nm.empty()) {
        return stats; /* 空序列：四项统计全 0。 */
    }

    const std::size_t count = edge_positions_nm.size();
    stats.sample_count = count > static_cast<std::size_t>(
                                    std::numeric_limits<int>::max())
                             ? std::numeric_limits<int>::max()
                             : static_cast<int>(count);

    std::vector<double> residual;
    residual.reserve(count);
    double sum = 0.0;
    for (std::size_t i = 0u; i < count; ++i) {
        const double value = sanitize_value(edge_positions_nm[i]);
        residual.push_back(value);
        sum += value;
    }
    const double mean = sum / static_cast<double>(count);
    double squared = 0.0;
    for (std::size_t i = 0u; i < count; ++i) {
        residual[i] -= mean;
        squared += residual[i] * residual[i];
    }

    const double variance = squared / static_cast<double>(count);
    const double sigma = variance > 0.0 && std::isfinite(variance)
                             ? std::sqrt(variance)
                             : 0.0;
    stats.ler_3sigma_nm = 3.0 * sigma;
    stats.lwr_3sigma_nm =
        3.0 * std::sqrt(2.0) * sigma; /* 两侧独立同分布：方差 2*sigma^2。 */
    stats.correlation_length_nm =
        correlation_lag_samples(residual, dx_nm) * dx_nm;

    if (!std::isfinite(stats.ler_3sigma_nm)) {
        stats.ler_3sigma_nm = 0.0;
    }
    if (!std::isfinite(stats.lwr_3sigma_nm)) {
        stats.lwr_3sigma_nm = 0.0;
    }
    if (!std::isfinite(stats.correlation_length_nm) ||
        stats.correlation_length_nm < 0.0) {
        stats.correlation_length_nm = 0.0;
    }
    return stats;
}

std::vector<double> EuvLineEdgeRoughness::bandpass(
    const std::vector<double>& edge, double dx_nm, double lambda_min_nm,
    double lambda_max_nm) const {
    if (edge.size() < 3u || !std::isfinite(dx_nm) || dx_nm <= 0.0 ||
        !std::isfinite(lambda_min_nm) || lambda_min_nm <= 0.0 ||
        !std::isfinite(lambda_max_nm) || lambda_max_nm <= lambda_min_nm) {
        return edge; /* 非法参数：逐点返回原序列。 */
    }

    const std::size_t count = edge.size();
    int fine_half = half_width_from_wavelength(lambda_min_nm, dx_nm, count);
    int coarse_half = half_width_from_wavelength(lambda_max_nm, dx_nm, count);
    fine_half = std::min(fine_half, static_cast<int>(count) - 2);
    if (fine_half < 1) {
        fine_half = 1;
    }
    coarse_half = std::max(coarse_half, fine_half + 1);
    coarse_half = std::min(coarse_half, static_cast<int>(count) - 1);

    /* 粗尺度均值 - 细尺度均值：近似带通，不是 FFT 滤波。 */
    std::vector<double> result;
    result.reserve(count);
    for (std::size_t i = 0u; i < count; ++i) {
        const double coarse = moving_average(edge, i, coarse_half);
        const double fine = moving_average(edge, i, fine_half);
        result.push_back(coarse - fine);
    }

    /* 显式去直流：移动平均差在钳制边界可能残留微小均值，直接减掉。 */
    double sum = 0.0;
    for (std::size_t i = 0u; i < count; ++i) {
        sum += result[i];
    }
    const double mean = sum / static_cast<double>(count);
    for (std::size_t i = 0u; i < count; ++i) {
        result[i] = sanitize_value(result[i] - mean);
    }
    return result;
}

std::string EuvLineEdgeRoughness::metadata_json() const {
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

    add("metrology.seed", std::to_string(params_.seed), "dimensionless",
        "teaching placeholder; fixed seed for reproducible Poisson sampling");
    add("metrology.edge_sample_nm", format_number(params_.edge_sample_nm),
        "nm", "teaching placeholder; AR(1) step, not measured CD-SEM pitch");
    add("metrology.correlation_length_nm",
        format_number(params_.correlation_length_nm), "nm",
        "teaching placeholder; AR(1) rho=exp(-dx/Lc), not fitted Lc");
    add("metrology.ler_amplitude_nm",
        format_number(params_.ler_amplitude_nm), "nm",
        "teaching placeholder; LER stddev at 30 mJ/cm^2, 1/sqrt(dose) scaling");

    return EuvJson(result).dump();
}
