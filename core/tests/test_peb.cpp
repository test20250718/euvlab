/*
 * PR2-03 unit tests: teaching-scale L0 Gaussian PEB proxy.
 * No test framework: CHECK prints the source line and increments a failure
 * counter; main() returns 1 if anything failed.
 *
 * 精度话术：教学级 L0 高斯 PEB 代理，非工程级；不含真实反应扩散 PDE 求解。
 */

#include "Peb.h"

#include "Constants.h"
#include "Json.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
            ++g_failures;                                                       \
        }                                                                       \
    } while (false)

bool near(double actual, double expected, double tolerance) {
    return std::fabs(actual - expected) <= tolerance;
}

constexpr double kPi = 3.1415926535897932384626433832795;

/* 在 [begin, end] 的相邻采样对上找第一次越过阈值的线性插值位置（单位 nm）。 */
bool first_crossing(const std::vector<double>& row, int begin, int end,
                    double threshold, bool rising, double dx_nm,
                    double& out_x) {
    for (int i = begin; i + 1 <= end; ++i) {
        const double a = row[static_cast<std::size_t>(i)];
        const double b = row[static_cast<std::size_t>(i + 1)];
        const bool hit = rising ? (a < threshold && b >= threshold)
                                : (a > threshold && b <= threshold);
        if (hit) {
            const double fraction = (threshold - a) / (b - a);
            out_x = (static_cast<double>(i) + fraction) * dx_nm;
            return true;
        }
    }
    return false;
}

/* 10%-90% 过渡宽度；low/high 可用局部谷/峰值归一（方波平台非 0/1 时）。 */
bool edge_width(const std::vector<double>& row, int center, int span,
                double dx_nm, bool rising, double low, double high,
                double& width) {
    const int last = static_cast<int>(row.size()) - 1;
    const int begin = center > span ? center - span : 0;
    const int end = center + span < last ? center + span : last;
    double x_low = 0.0;
    double x_high = 0.0;
    if (!first_crossing(row, begin, end, low, rising, dx_nm, x_low)) {
        return false;
    }
    if (!first_crossing(row, begin, end, high, rising, dx_nm, x_high)) {
        return false;
    }
    width = std::fabs(x_high - x_low);
    return true;
}

void test_analytic_gaussian() {
    const EuvPebDiffusion peb{EuvPebParams()};
    const double sigma = 2.0;
    const double expected_center = 1.0 / (std::sqrt(2.0 * kPi) * sigma);
    CHECK(near(peb.gaussian_1d(0.0, sigma), expected_center, 1e-9));
    CHECK(near(peb.gaussian_1d(sigma, sigma),
               expected_center * std::exp(-0.5), 1e-9));

    /* 数值积分（离散求和 * dx），10 sigma 截断，非解析闭式。 */
    const double step = 0.01;
    double sum = 0.0;
    for (int i = -2000; i <= 2000; ++i) {
        sum += peb.gaussian_1d(static_cast<double>(i) * step, sigma);
    }
    const double integral = sum * step;
    CHECK(near(integral, 1.0, 0.02));
    CHECK(peb.gaussian_1d(0.0, 0.0) == 0.0);
    CHECK(peb.gaussian_1d(0.0, -1.0) == 0.0);

    std::printf("gaussian_1d(0,2)=%.12f expected=%.12f diff=%.3e; "
                "G(2,2)/G(0,2)=%.9f; integral=%.9f\n",
                peb.gaussian_1d(0.0, sigma), expected_center,
                std::fabs(peb.gaussian_1d(0.0, sigma) - expected_center),
                peb.gaussian_1d(sigma, sigma) / peb.gaussian_1d(0.0, sigma),
                integral);
}

void test_delta_vs_analytic() {
    const int width = 41;
    const int height = 1;
    const double dx_nm = 2.0;
    const double diffusion_nm = 5.0;
    const double sigma_nm = diffusion_nm; /* sigma_nm = L_d 约定。 */
    const int radius = 8;                 /* min(ceil(3 * 2.5), 16) = 8。 */

    EuvPebParams params;
    params.diffusion_nm = diffusion_nm;
    params.reaction_rate = 0.0;
    const EuvPebDiffusion peb(params);

    std::vector<double> delta(static_cast<std::size_t>(width), 0.0);
    delta[static_cast<std::size_t>(width / 2)] = 1.0;
    const std::vector<double> profile =
        peb.diffuse(delta, width, height, dx_nm);
    CHECK(profile.size() == delta.size());

    /*
     * 核截断/归一对齐方式：diffuse 的权重 = gaussian_1d(k*dx_nm, sigma_nm)
     * 在 k = -radius..radius 上取值后除以截断和；这里用同一规则构造解析对照，
     * 从而逐点比较的是"截断+归一后"的解析核（保证能量守恒）。
     */
    const EuvPebDiffusion analytic_peb{EuvPebParams()};
    double norm = 0.0;
    for (int k = -radius; k <= radius; ++k) {
        norm += analytic_peb.gaussian_1d(static_cast<double>(k) * dx_nm,
                                        sigma_nm);
    }
    double max_diff = 0.0;
    for (int k = -radius; k <= radius; ++k) {
        const double expected =
            analytic_peb.gaussian_1d(static_cast<double>(k) * dx_nm, sigma_nm) /
            norm;
        const double actual =
            profile[static_cast<std::size_t>(width / 2 + k)];
        CHECK(near(actual, expected, 1e-6));
        const double diff = std::fabs(actual - expected);
        if (diff > max_diff) {
            max_diff = diff;
        }
    }
    for (int x = 0; x < width; ++x) {
        if (x < width / 2 - radius || x > width / 2 + radius) {
            CHECK(profile[static_cast<std::size_t>(x)] == 0.0);
        }
    }
    std::printf("delta profile vs truncated-normalized analytic: "
                "radius=%d max_diff=%.3e center=%.9f\n",
                radius, max_diff,
                profile[static_cast<std::size_t>(width / 2)]);
}

void test_diffusion_length_edge_width() {
    const int width = 201;
    const double dx_nm = 1.0;
    const int edge = 100;
    const std::vector<double> diffusions = {0.0, 5.0, 15.0};
    std::vector<double> widths;

    for (std::size_t i = 0u; i < diffusions.size(); ++i) {
        EuvPebParams params;
        params.diffusion_nm = diffusions[i];
        params.reaction_rate = 0.0; /* 纯扩散，隔离边缘展宽效应。 */
        const EuvPebDiffusion peb(params);
        std::vector<double> step(static_cast<std::size_t>(width), 0.0);
        for (int x = edge + 1; x < width; ++x) {
            step[static_cast<std::size_t>(x)] = 1.0;
        }
        const std::vector<double> profile =
            peb.diffuse(step, width, 1, dx_nm);
        double measured = 0.0;
        const bool ok = edge_width(profile, edge, 60, dx_nm, true, 0.1, 0.9,
                                   measured);
        CHECK(ok);
        CHECK(std::isfinite(measured));
        widths.push_back(measured);
        if (i > 0u) {
            CHECK(measured > widths[i - 1u]);
        }
    }
    CHECK(widths[0u] < widths[1u]);
    CHECK(widths[1u] < widths[2u]);
    std::printf("step 10-90%% rise width (nm) at Ld=0/5/15: "
                "%.4f / %.4f / %.4f (strictly increasing)\n",
                widths[0u], widths[1u], widths[2u]);
}

void test_cd_direction_square_wave() {
    const int width = 201;
    const double dx_nm = 1.0;
    const int pitch_px = 50;
    const int half_px = 25;
    const std::vector<double> diffusions = {0.0, 5.0, 15.0};
    std::vector<double> contrasts;
    std::vector<double> widths;

    /*
     * 方向性推导：1D 线/间距方波（亮线 25nm / 暗区 25nm，pitch 100nm），
     * 纯扩散不增不减总量，只把边缘抹开 -> 亮峰下降、暗谷上升、峰谷差减小。
     * 固定阈值 0.5 的线宽符号依赖占空比与峰值（50% 占空比时因对称性保持不变，
     * 窄亮线被削峰后阈值线宽反而缩小），故按卡片允许的可测代理，
     * 用 10%-90%（按局部峰谷归一）边缘过渡宽度单调增 + 峰谷对比单调减
     * 表示 CD 对扩散的敏感性方向。
     */
    for (std::size_t i = 0u; i < diffusions.size(); ++i) {
        EuvPebParams params;
        params.diffusion_nm = diffusions[i];
        params.reaction_rate = 0.0;
        const EuvPebDiffusion peb(params);
        std::vector<double> square(static_cast<std::size_t>(width), 0.0);
        for (int x = 0; x < width; ++x) {
            if ((x % pitch_px) < half_px) {
                square[static_cast<std::size_t>(x)] = 1.0;
            }
        }
        const std::vector<double> profile =
            peb.diffuse(square, width, 1, dx_nm);

        double peak = 0.0;
        double valley = 1.0;
        for (int x = 5; x < 20; ++x) {
            const double value = profile[static_cast<std::size_t>(x)];
            if (value > peak) {
                peak = value;
            }
        }
        for (int x = 30; x < 45; ++x) {
            const double value = profile[static_cast<std::size_t>(x)];
            if (value < valley) {
                valley = value;
            }
        }
        const double contrast = peak - valley;
        CHECK(contrast > 0.0);
        CHECK(std::isfinite(peak));
        CHECK(std::isfinite(valley));
        CHECK(peak <= 1.0 + 1e-12);
        CHECK(valley >= -1e-12);

        const double low = valley + 0.1 * contrast;
        const double high = valley + 0.9 * contrast;
        /* 扫描窗限制在目标上升沿附近，避免把前一平台被模糊的一侧误判为跨越。 */
        double measured = 0.0;
        const bool ok =
            edge_width(profile, 50, 30, dx_nm, true, low, high, measured);
        CHECK(ok);
        CHECK(std::isfinite(measured));
        contrasts.push_back(contrast);
        widths.push_back(measured);
        if (i > 0u) {
            CHECK(contrast < contrasts[i - 1u]);
            CHECK(measured > widths[i - 1u]);
        }
    }
    CHECK(contrasts[0u] > contrasts[1u]);
    CHECK(contrasts[1u] > contrasts[2u]);
    CHECK(widths[0u] < widths[1u]);
    CHECK(widths[1u] < widths[2u]);
    std::printf("square-wave peak-valley contrast at Ld=0/5/15: "
                "%.6f / %.6f / %.6f (decreasing); "
                "10-90%% edge width (nm): %.4f / %.4f / %.4f (increasing)\n",
                contrasts[0u], contrasts[1u], contrasts[2u], widths[0u],
                widths[1u], widths[2u]);
}

void test_energy_and_reaction() {
    const int width = 32;
    const int height = 16;
    const double dx_nm = 2.0;
    std::vector<double> grid(static_cast<std::size_t>(width) * height);
    for (std::size_t i = 0u; i < grid.size(); ++i) {
        grid[i] = 0.1 + 0.9 * static_cast<double>((i * 7u) % 23u) / 22.0;
    }
    double sum_before = 0.0;
    for (std::size_t i = 0u; i < grid.size(); ++i) {
        sum_before += grid[i];
    }

    EuvPebParams pure;
    pure.diffusion_nm = 5.0;
    pure.reaction_rate = 0.0;
    const EuvPebDiffusion diffusion_only(pure);
    const std::vector<double> diffused =
        diffusion_only.diffuse(grid, width, height, dx_nm);
    CHECK(diffused.size() == grid.size());
    double sum_after = 0.0;
    for (std::size_t i = 0u; i < diffused.size(); ++i) {
        CHECK(std::isfinite(diffused[i]));
        CHECK(diffused[i] >= 0.0);
        sum_after += diffused[i];
    }
    CHECK(near(sum_after, sum_before, 1e-6));
    std::printf("energy conservation (reaction_rate=0): sum %.12f -> %.12f "
                "diff=%.3e\n",
                sum_before, sum_after, std::fabs(sum_after - sum_before));

    /*
     * 反应项：m' = m / (1 + reaction_rate * dt * m)，默认 1*1=1。
     * 钳制边界散射会让均匀输入在边界处增重，故公式核对用"同一网格的纯扩散
     * 结果"作为反应前基线，逐点验证 m' = m/(1+m)，而不是用原始均匀值。
     */
    const EuvPebDiffusion reacting{EuvPebParams()};
    const std::vector<double> uniform(static_cast<std::size_t>(width) * height,
                                      0.5);
    const std::vector<double> pure_uniform =
        diffusion_only.diffuse(uniform, width, height, dx_nm);
    const std::vector<double> reacted =
        reacting.diffuse(uniform, width, height, dx_nm);
    CHECK(reacted.size() == uniform.size());
    double max_reaction_diff = 0.0;
    for (std::size_t i = 0u; i < reacted.size(); ++i) {
        const double expected =
            pure_uniform[i] / (1.0 + 1.0 * 1.0 * pure_uniform[i]);
        CHECK(std::isfinite(reacted[i]));
        CHECK(reacted[i] >= 0.0);
        CHECK(reacted[i] <= pure_uniform[i]);
        CHECK(near(reacted[i], expected, 1e-9));
        const double diff = std::fabs(reacted[i] - expected);
        if (diff > max_reaction_diff) {
            max_reaction_diff = diff;
        }
    }
    double previous = -1.0;
    const std::vector<double> levels = {0.2, 0.5, 1.0};
    for (std::size_t i = 0u; i < levels.size(); ++i) {
        const std::vector<double> single(
            static_cast<std::size_t>(width) * height, levels[i]);
        const std::vector<double> mapped =
            reacting.diffuse(single, width, height, dx_nm);
        CHECK(mapped.size() == single.size());
        CHECK(std::isfinite(mapped[0u]));
        CHECK(mapped[0u] > previous); /* 对 m 单调增。 */
        previous = mapped[0u];
    }
    /* 扩散 + 反应：逐点不放大纯扩散结果（衰减公式的单调性）。 */
    const std::vector<double> both_result =
        reacting.diffuse(grid, width, height, dx_nm);
    CHECK(both_result.size() == grid.size());
    for (std::size_t i = 0u; i < both_result.size(); ++i) {
        CHECK(std::isfinite(both_result[i]));
        CHECK(both_result[i] >= 0.0);
        CHECK(both_result[i] <= diffused[i]);
    }
    std::printf("reaction m'(m)=m/(1+m): max diff=%.3e; "
                "diffusion+reaction first-cell ratio=%.6f\n",
                max_reaction_diff, both_result[0u] / diffused[0u]);
}

void test_identity_and_invalid() {
    const int width = 6;
    const int height = 4;
    const std::vector<double> input = {
        0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1.0, 1.1, 1.2,
        1.3, 1.4, 1.5, 1.6, 1.7, 1.8, 1.9, 2.0, 2.1, 2.2, 2.3, 2.4};

    EuvPebParams zero;
    zero.diffusion_nm = 0.0;
    zero.reaction_rate = 0.0;
    const EuvPebDiffusion no_diffusion(zero);
    const std::vector<double> identity =
        no_diffusion.diffuse(input, width, height, 2.0);
    CHECK(identity.size() == input.size());
    for (std::size_t i = 0u; i < input.size(); ++i) {
        CHECK(near(identity[i], input[i], 0.0));
    }

    const EuvPebDiffusion defaults{EuvPebParams()};
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const std::vector<double> dx_cases = {0.0, -1.0, nan, inf};
    for (std::size_t i = 0u; i < dx_cases.size(); ++i) {
        const std::vector<double> out =
            defaults.diffuse(input, width, height, dx_cases[i]);
        CHECK(out.size() == input.size());
        for (std::size_t j = 0u; j < out.size(); ++j) {
            CHECK(std::isfinite(out[j]));
        }
    }

    EuvPebParams invalid;
    invalid.diffusion_nm = -5.0;
    invalid.reaction_rate = nan;
    invalid.dt = inf;
    const EuvPebDiffusion clamped(invalid);
    const std::vector<double> clamped_result =
        clamped.diffuse(input, width, height, 2.0);
    CHECK(clamped_result.size() == input.size());
    for (std::size_t i = 0u; i < clamped_result.size(); ++i) {
        CHECK(std::isfinite(clamped_result[i]));
        CHECK(clamped_result[i] >= 0.0);
    }

    std::vector<double> with_nonfinite = input;
    with_nonfinite[0u] = nan;
    with_nonfinite[1u] = inf;
    with_nonfinite[2u] = -inf;
    const std::vector<double> sanitized =
        defaults.diffuse(with_nonfinite, width, height, -1.0);
    CHECK(sanitized.size() == with_nonfinite.size());
    CHECK(sanitized[0u] == 0.0);
    CHECK(sanitized[1u] == 0.0);
    CHECK(sanitized[2u] == 0.0);

    CHECK(defaults.diffuse(input, 0, height, 2.0).empty());
    CHECK(defaults.diffuse(input, width, -1, 2.0).empty());
    const std::vector<double> padded =
        defaults.diffuse(std::vector<double>(2u, 1.0), width, height, 2.0);
    CHECK(padded.size() == input.size());
    for (std::size_t i = 0u; i < padded.size(); ++i) {
        CHECK(std::isfinite(padded[i]));
    }
    std::printf("identity/invalid: identity=%u pts, invalid dx cases=%u, "
                "clamped/padded sizes OK\n",
                static_cast<unsigned int>(identity.size()),
                static_cast<unsigned int>(dx_cases.size()));
}

void test_metadata() {
    const EuvPebDiffusion peb{EuvPebParams()};
    const std::string text = peb.metadata_json();
    CHECK(!text.empty());
    bool parsed_ok = false;
    EuvJson parsed;
    try {
        parsed = EuvJson::parse(text);
        parsed_ok = true;
    } catch (...) {
        parsed_ok = false;
    }
    CHECK(parsed_ok);
    CHECK(parsed.raw().is_array());
    CHECK(parsed.raw().size() == 3u);

    const char* const expected_keys[3u] = {
        "resist.peb.diffusion_nm", "resist.peb.reaction_rate",
        "resist.peb.dt"};
    const char* const expected_units[3u] = {"nm", "dimensionless",
                                            "dimensionless"};
    for (std::size_t i = 0u; i < parsed.raw().size() && i < 3u; ++i) {
        const EuvJson item(parsed.raw().at(i));
        CHECK(item.get_string("key") == expected_keys[i]);
        CHECK(item.get_string("value") != "");
        CHECK(item.get_string("unit") == expected_units[i]);
        CHECK(item.get_string("source") == "assumption");
        CHECK(item.get_string("fidelity_level") == EuvConstants::fidelity_level);
        CHECK(item.get_string("ref").find("teaching placeholder") !=
              std::string::npos);
    }
    std::printf("metadata_json: %u entries, fidelity_level=%s\n",
                static_cast<unsigned int>(parsed.raw().size()),
                EuvConstants::fidelity_level);
}

}  // namespace

int main() {
    test_analytic_gaussian();
    test_delta_vs_analytic();
    test_diffusion_length_edge_width();
    test_cd_direction_square_wave();
    test_energy_and_reaction();
    test_identity_and_invalid();
    test_metadata();

    if (g_failures != 0) {
        std::printf("test_peb: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_peb: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
