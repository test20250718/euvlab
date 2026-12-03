/*
 * PR2-03: post-exposure bake (PEB) diffusion (teaching-scale L0).
 *
 * 精度话术硬约束（逐字）：教学级 L0 高斯 PEB 代理，非工程级；
 * 不含真实反应扩散 PDE 求解。
 * 本文件只实现可分离高斯扩散代理与一阶饱和反应项；
 * 不含显影 / Mack / LER（PR2-04+），不产出"真值/可流片"结论。
 */

#include "Peb.h"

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

constexpr double kPi = 3.1415926535897932384626433832795;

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

/* 网格非有限值钳到 0；有限值按原值参与（允许酸代理量超过 1）。 */
double sanitize_grid_value(double value) {
    return std::isfinite(value) ? value : 0.0;
}

int clamp_index(int value, int limit) {
    if (value < 0) {
        return 0;
    }
    return value >= limit ? limit - 1 : value;
}

}  // namespace

EuvPebDiffusion::EuvPebDiffusion(const EuvPebParams& params) : params_(params) {
    /* 非法参数钳制策略见 Peb.h 类注释。 */
    if (!std::isfinite(params_.diffusion_nm) || params_.diffusion_nm < 0.0) {
        params_.diffusion_nm = 0.0;
    }
    if (!std::isfinite(params_.reaction_rate) || params_.reaction_rate < 0.0) {
        params_.reaction_rate = 0.0;
    }
    if (!std::isfinite(params_.dt) || params_.dt < 0.0) {
        params_.dt = 0.0;
    }
}

double EuvPebDiffusion::gaussian_1d(double x_nm, double sigma_nm) const {
    /* sigma <= 0 / 非有限：返回 0 表示无展宽（离散恒等见 diffuse）。 */
    if (!std::isfinite(sigma_nm) || sigma_nm <= 0.0 || !std::isfinite(x_nm)) {
        return 0.0;
    }
    const double scaled = x_nm / sigma_nm;
    const double denominator = std::sqrt(2.0 * kPi) * sigma_nm;
    return std::exp(-0.5 * scaled * scaled) / denominator;
}

std::vector<double> EuvPebDiffusion::diffuse(
    const std::vector<double>& acid_grid, int width, int height,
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
        source[index] = index < acid_grid.size()
                            ? sanitize_grid_value(acid_grid[index])
                            : 0.0;
    }

    const bool valid_dx = std::isfinite(dx_nm) && dx_nm > 0.0;
    const double sigma_px =
        valid_dx ? params_.diffusion_nm / dx_nm : 0.0;
    if (!(sigma_px > 0.0)) {
        /* sigma=0 / 非法 dx：恒等拷贝，反应项也不施加（见 Peb.h 契约）。 */
        return source;
    }

    /* 半径 = min(ceil(3 sigma), 16)，且至少 1 像素（3 sigma < 1 的数值保护）。 */
    double radius_real = std::ceil(kGaussianTruncationSigmas * sigma_px);
    if (!(radius_real >= 1.0)) {
        radius_real = 1.0;
    }
    if (radius_real > static_cast<double>(kMaxKernelRadius)) {
        radius_real = static_cast<double>(kMaxKernelRadius);
    }
    const int radius = static_cast<int>(radius_real);

    /* 归一化离散核：权重取解析高斯在 offset * dx_nm 处的采样值。 */
    std::vector<double> weights(static_cast<std::size_t>(2 * radius + 1), 0.0);
    double sum = 0.0;
    for (int offset = -radius; offset <= radius; ++offset) {
        const double weight =
            gaussian_1d(static_cast<double>(offset) * dx_nm,
                        params_.diffusion_nm);
        weights[static_cast<std::size_t>(offset + radius)] = weight;
        sum += weight;
    }
    if (!(sum > 0.0) || !std::isfinite(sum)) {
        weights.assign(weights.size(), 0.0);
        weights[static_cast<std::size_t>(radius)] = 1.0;
    } else {
        for (std::size_t i = 0u; i < weights.size(); ++i) {
            weights[i] /= sum;
        }
    }

    /* 水平散射：每个源像素向钳制后的邻域分配权重，总和守恒。 */
    std::vector<double> horizontal(count, 0.0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const double value =
                source[static_cast<std::size_t>(y) * w +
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

    /* 垂直散射：同一核作用在列方向，输出总和仍守恒。 */
    result.assign(count, 0.0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const double value =
                horizontal[static_cast<std::size_t>(y) * w +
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

    /* 一阶饱和反应：m' = m / (1 + k m)，k = reaction_rate * dt >= 0。 */
    if (params_.reaction_rate > 0.0 && params_.dt > 0.0) {
        const double k = params_.reaction_rate * params_.dt;
        for (std::size_t i = 0u; i < result.size(); ++i) {
            const double m = result[i];
            if (!(m > 0.0)) {
                result[i] = 0.0; /* m = 0 或非有限（防御）-> 0。 */
                continue;
            }
            const double next = m / (1.0 + k * m);
            /* 有限、非负且不放大：分母 >= 1，溢出时 k*m=inf -> next=0。 */
            result[i] = std::isfinite(next) ? next : 0.0;
        }
    }
    return result;
}

std::string EuvPebDiffusion::metadata_json() const {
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

    add("resist.peb.diffusion_nm", format_number(params_.diffusion_nm), "nm",
        "teaching placeholder; sigma_nm = L_d = sqrt(2*D*t), "
        "from data/examples/params_v0.1.json");
    add("resist.peb.reaction_rate", format_number(params_.reaction_rate),
        "dimensionless",
        "teaching placeholder; first-order saturation m/(1+k*m), "
        "not measured acid catalysis");
    add("resist.peb.dt", format_number(params_.dt), "dimensionless",
        "teaching placeholder; normalized time step, not real bake seconds");

    return EuvJson(result).dump();
}
