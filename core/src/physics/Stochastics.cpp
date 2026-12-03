/*
 * PR2-02: shot noise and secondary-electron blur (teaching-scale L0).
 *
 * 精度话术硬约束（逐字）：教学级 L0 散粒噪声与电子模糊代理模型，非工程级。
 * 本文件只实现泊松光子计数代理与可分离高斯电子扩散代理；
 * 不含 PEB / 显影 / LER（PR2-03+），临界剂量、真实二次电子产额不在范围，
 * 不产出"真值/可流片"结论。
 */

#include "Stochastics.h"

#include "Constants.h"
#include "Json.h"
#include "Source.h"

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

/* 教学用数值保护：lambda 极小时 n/lambda 会爆炸，见 Stochastics.h 契约。 */
constexpr double kMaxNoiseIntensity = 3.0;

/* 高斯核截断到 3 sigma，且半径上限 16 像素，避免引入大核或 FFT。 */
constexpr double kGaussianTruncationSigmas = 3.0;
constexpr int kMaxKernelRadius = 16;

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

double sanitize_unit_interval(double value) {
    if (!std::isfinite(value) || value < 0.0) {
        return 0.0;
    }
    return value > 1.0 ? 1.0 : value;
}

/* 模糊输入允许任意有限强度；仅把非有限值钳到 0，不做 [0,1] 截断。 */
double sanitize_grid_value(double value) {
    return std::isfinite(value) ? value : 0.0;
}

/* 截断、归一化的一维高斯核；sigma > 0 由调用方保证。 */
std::vector<double> make_gaussian_kernel(double sigma_px) {
    double radius_real = std::ceil(kGaussianTruncationSigmas * sigma_px);
    if (!(radius_real >= 1.0)) {
        radius_real = 1.0;
    }
    if (radius_real > static_cast<double>(kMaxKernelRadius)) {
        radius_real = static_cast<double>(kMaxKernelRadius);
    }
    const int radius = static_cast<int>(radius_real);

    std::vector<double> weights(
        static_cast<std::size_t>(2 * radius + 1), 0.0);
    double sum = 0.0;
    for (int offset = -radius; offset <= radius; ++offset) {
        const double scaled = static_cast<double>(offset) / sigma_px;
        const double weight = std::exp(-0.5 * scaled * scaled);
        const std::size_t slot = static_cast<std::size_t>(offset + radius);
        weights[slot] = weight;
        sum += weight;
    }
    if (!(sum > 0.0) || !std::isfinite(sum)) {
        weights.assign(weights.size(), 0.0);
        weights[static_cast<std::size_t>(radius)] = 1.0;
        return weights;
    }
    for (std::size_t i = 0u; i < weights.size(); ++i) {
        weights[i] /= sum;
    }
    return weights;
}

int clamp_index(int value, int limit) {
    if (value < 0) {
        return 0;
    }
    return value >= limit ? limit - 1 : value;
}

}  // namespace

EuvStochasticModel::EuvStochasticModel(const EuvStochasticParams& params)
    : params_(params) {
    /* seed 的任意 uint32_t 位模式均合法，不钳制。 */
    if (!std::isfinite(params_.electron_blur_nm) ||
        params_.electron_blur_nm < 0.0) {
        params_.electron_blur_nm = 0.0;
    }
    if (!std::isfinite(params_.photons_per_unit) ||
        params_.photons_per_unit <= 0.0) {
        params_.photons_per_unit = EuvStochasticParams().photons_per_unit;
    }
}

double EuvStochasticModel::relative_shot_noise(double expected_photons) {
    /* N <= 0 / 非有限：本模型以 0 表示无可解释的泊松相对噪声。 */
    if (!std::isfinite(expected_photons) || expected_photons <= 0.0) {
        return 0.0;
    }
    return 1.0 / std::sqrt(expected_photons);
}

std::vector<double> EuvStochasticModel::apply_shot_noise(
    const std::vector<double>& intensity_grid, double dose_mJ_cm2,
    int width, int height) const {
    std::vector<double> result;
    if (width <= 0 || height <= 0) {
        return result;
    }
    const std::size_t w = static_cast<std::size_t>(width);
    const std::size_t h = static_cast<std::size_t>(height);
    if (w > std::numeric_limits<std::size_t>::max() / h) {
        return result;
    }
    const std::size_t count = w * h;

    const double dose = std::isfinite(dose_mJ_cm2) && dose_mJ_cm2 > 0.0
                            ? dose_mJ_cm2
                            : 0.0;
    result.reserve(count);
    for (std::size_t index = 0u; index < count; ++index) {
        const double input = index < intensity_grid.size()
                                 ? intensity_grid[index]
                                 : 0.0;
        const double intensity = sanitize_unit_interval(input);
        const double lambda = params_.photons_per_unit * dose * intensity;
        if (!(lambda > 0.0) || !std::isfinite(lambda)) {
            result.push_back(0.0);
            continue;
        }
        const std::uint64_t photons = EuvPhotonStats::sample_poisson(
            lambda, params_.seed, static_cast<std::uint64_t>(index));
        const double noisy = static_cast<double>(photons) / lambda;
        result.push_back(noisy > kMaxNoiseIntensity ? kMaxNoiseIntensity : noisy);
    }
    return result;
}

std::vector<double> EuvStochasticModel::apply_electron_blur(
    const std::vector<double>& grid, int width, int height,
    double dx_nm) const {
    std::vector<double> result;
    if (width <= 0 || height <= 0) {
        return result;
    }
    const std::size_t w = static_cast<std::size_t>(width);
    const std::size_t h = static_cast<std::size_t>(height);
    if (w > std::numeric_limits<std::size_t>::max() / h) {
        return result;
    }
    const std::size_t count = w * h;

    std::vector<double> source(count, 0.0);
    for (std::size_t index = 0u; index < count; ++index) {
        source[index] = index < grid.size() ? sanitize_grid_value(grid[index])
                                            : 0.0;
    }

    const bool valid_dx = std::isfinite(dx_nm) && dx_nm > 0.0;
    const double sigma_px = valid_dx ? params_.electron_blur_nm / dx_nm : 0.0;
    if (!(sigma_px > 0.0)) {
        return source; /* sigma=0：恒等拷贝（非有限输入已钳到 0）。 */
    }

    const std::vector<double> weights = make_gaussian_kernel(sigma_px);
    const int radius = (static_cast<int>(weights.size()) - 1) / 2;

    /* 水平散射：源像素向钳制后的邻域分配权重，和守恒。 */
    std::vector<double> horizontal(count, 0.0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const double value = source[static_cast<std::size_t>(y) * w +
                                        static_cast<std::size_t>(x)];
            if (value == 0.0) {
                continue;
            }
            for (int offset = -radius; offset <= radius; ++offset) {
                const int target = clamp_index(x + offset, width);
                horizontal[static_cast<std::size_t>(y) * w +
                           static_cast<std::size_t>(target)] +=
                    value * weights[static_cast<std::size_t>(offset + radius)];
            }
        }
    }

    /* 垂直散射：同一核作用在列方向，输出同样保持总和守恒。 */
    result.assign(count, 0.0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const double value = horizontal[static_cast<std::size_t>(y) * w +
                                            static_cast<std::size_t>(x)];
            if (value == 0.0) {
                continue;
            }
            for (int offset = -radius; offset <= radius; ++offset) {
                const int target = clamp_index(y + offset, height);
                result[static_cast<std::size_t>(target) * w +
                       static_cast<std::size_t>(x)] +=
                    value * weights[static_cast<std::size_t>(offset + radius)];
            }
        }
    }
    return result;
}

std::string EuvStochasticModel::metadata_json() const {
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

    add("stochastics.seed", std::to_string(params_.seed), "dimensionless",
        "teaching placeholder; fixed seed for reproducible Poisson sampling");
    add("stochastics.electron_blur_nm", format_number(params_.electron_blur_nm),
        "nm", "teaching placeholder; not measured secondary-electron range");
    add("stochastics.photons_per_unit",
        format_number(params_.photons_per_unit), "1/(mJ/cm^2)",
        "teaching placeholder; normalization only, not real photon flux");

    return EuvJson(result).dump();
}
