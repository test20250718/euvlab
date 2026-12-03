/*
 * PR2-04 unit tests: teaching-scale L0 Mack development and sub-pixel CD.
 * No test framework: CHECK prints the source line and increments a failure
 * counter; main() returns 1 if anything failed.
 *
 * 精度话术：教学级 L0 Mack 显影速率与亚像素 CD 代理，非工程级。
 */

#include "Develop.h"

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

void test_mack_rate() {
    const EuvDevelopment dev{EuvDevelopParams()};
    const double inv_time = 1.0 / 30.0;

    /* 边界：acid=0 -> 0；acid=1 -> r_max/2 = 1/(2*develop_time)。 */
    CHECK(near(dev.development_rate(0.0, 0.0), 0.0, 1e-12));
    CHECK(near(dev.development_rate(1.0, 0.0), 0.5 * inv_time, 1e-12));
    CHECK(near(dev.development_rate(-1.0, 0.0), 0.0, 0.0));

    /* 固定 n=4：酸浓度增大时速率严格单调增（正性胶方向）。 */
    const std::vector<double> acids = {0.0, 0.2, 0.4, 0.6, 0.8, 1.0};
    double previous = -1.0;
    for (std::size_t i = 0u; i < acids.size(); ++i) {
        const double rate = dev.development_rate(acids[i], 0.0);
        CHECK(std::isfinite(rate));
        CHECK(rate >= 0.0);
        CHECK(rate <= inv_time);
        CHECK(rate > previous);
        previous = rate;
    }

    /* inhibitor 从有效酸中扣除，非负且单调压低速率。 */
    CHECK(dev.development_rate(0.8, 0.2) < dev.development_rate(0.8, 0.0));
    CHECK(near(dev.development_rate(0.8, 1.0), 0.0, 0.0));
    CHECK(near(dev.development_rate(0.8,
                                    std::numeric_limits<double>::quiet_NaN()),
               dev.development_rate(0.8, 0.0), 0.0));

    /* n 增大 -> 曲线更陡：在中间酸浓度 0.9 处比较中心差分斜率。 */
    const double h = 1e-5;
    double previous_slope = -1.0;
    for (std::size_t i = 0u; i < 3u; ++i) {
        const double ns[3u] = {2.0, 4.0, 8.0};
        EuvDevelopParams params;
        params.mack_n = ns[i];
        const EuvDevelopment curve{params};
        const double slope = (curve.development_rate(0.9 + h, 0.0) -
                              curve.development_rate(0.9 - h, 0.0)) /
                             (2.0 * h);
        CHECK(std::isfinite(slope));
        CHECK(slope > previous_slope);
        previous_slope = slope;
        if (i == 1u) {
            /* n=4 的中心差分与解析导数 r_max*n*m^(n-1)/(1+m^n)^2 对照。 */
            const double m = 0.9;
            const double analytic =
                inv_time * 4.0 * m * m * m /
                ((1.0 + m * m * m * m) * (1.0 + m * m * m * m));
            CHECK(near(slope, analytic, 1e-6));
        }
    }
    std::printf("Mack rate: r(acid=1)=%.9f (r_max/2); n=2/4/8 slope@0.9 "
                "strictly increasing, last=%.6f\n",
                dev.development_rate(1.0, 0.0), previous_slope);
}

void test_residual_thickness() {
    const EuvDevelopment dev{EuvDevelopParams()};

    /* acid 大 -> 剩余薄；time 大 -> 剩余薄。 */
    double previous = 2.0;
    const std::vector<double> acids = {0.0, 0.2, 0.5, 0.8, 1.0};
    for (std::size_t i = 0u; i < acids.size(); ++i) {
        const double h = dev.residual_thickness(acids[i], 30.0);
        CHECK(std::isfinite(h));
        CHECK(h >= 0.0 && h <= 1.0);
        CHECK(h < previous || (i == 0u && h == 1.0));
        previous = h;
    }
    previous = 2.0;
    const std::vector<double> times = {0.0, 10.0, 30.0, 60.0, 120.0};
    for (std::size_t i = 0u; i < times.size(); ++i) {
        const double h = dev.residual_thickness(0.8, times[i]);
        CHECK(std::isfinite(h));
        CHECK(h >= 0.0 && h <= 1.0);
        CHECK(h <= previous);
        previous = h;
    }
    CHECK(dev.residual_thickness(0.8, 30.0) < dev.residual_thickness(0.8, 10.0));

    /* 与解析式 h = exp(-r(acid,0)*time) 逐点一致（±1e-9）。 */
    double max_diff = 0.0;
    for (std::size_t i = 0u; i < acids.size(); ++i) {
        const double expected =
            std::exp(-dev.development_rate(acids[i], 0.0) * 30.0);
        const double actual = dev.residual_thickness(acids[i], 30.0);
        CHECK(near(actual, expected, 1e-9));
        const double diff = std::fabs(actual - expected);
        if (diff > max_diff) {
            max_diff = diff;
        }
    }
    CHECK(near(dev.residual_thickness(0.8, 0.0), 1.0, 0.0));

    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    CHECK(near(dev.residual_thickness(nan, 30.0), 1.0, 0.0));
    CHECK(near(dev.residual_thickness(0.8, nan), 1.0, 0.0));
    CHECK(near(dev.residual_thickness(0.8, -inf), 1.0, 0.0));
    CHECK(std::isfinite(dev.residual_thickness(inf, inf)));

    std::printf("residual thickness: h(acid=0)=%.9f h(acid=1)=%.9f; "
                "max analytic diff=%.3e\n",
                dev.residual_thickness(0.0, 30.0),
                dev.residual_thickness(1.0, 30.0), max_diff);
}

/* 中心为剩余胶线：左右各一段斜率 slope 的线性过渡，穿越点精确落在给定边缘。 */
std::vector<double> subpixel_line(int width, double left_edge, double right_edge,
                                  double slope, double threshold) {
    std::vector<double> row(static_cast<std::size_t>(width), 0.0);
    for (int x = 0; x < width; ++x) {
        const double px = static_cast<double>(x);
        double value = 0.0;
        if (px < left_edge - 1.0) {
            value = 0.0;
        } else if (px <= left_edge + 1.0) {
            value = threshold + slope * (px - left_edge);
        } else if (px < right_edge - 1.0) {
            value = 1.0;
        } else if (px <= right_edge + 1.0) {
            value = threshold - slope * (px - right_edge);
        } else {
            value = 0.0;
        }
        if (value < 0.0) {
            value = 0.0;
        }
        if (value > 1.0) {
            value = 1.0;
        }
        row[static_cast<std::size_t>(x)] = value;
    }
    return row;
}

void test_subpixel_cd() {
    const EuvDevelopment dev{EuvDevelopParams()};
    const int width = 48;
    const double dx_nm = 2.0;
    const double threshold = 0.5;
    const double edges[2u][2u] = {{10.25, 29.75}, {10.75, 29.25}};

    for (std::size_t i = 0u; i < 2u; ++i) {
        const std::vector<double> row =
            subpixel_line(width, edges[i][0u], edges[i][1u], 0.25, threshold);
        const double expected = (edges[i][1u] - edges[i][0u]) * dx_nm;
        const double measured =
            dev.cd_from_profile(row, width, dx_nm, threshold);
        const double error_nm = std::fabs(measured - expected);
        CHECK(std::isfinite(measured));
        CHECK(measured > 0.0);
        CHECK(error_nm < 0.05); /* 0.025 px * 2 nm = 0.05 nm 容差。 */
        std::printf("sub-pixel CD %u: edges %.2f/%.2f px expected=%.3f nm "
                    "measured=%.9f nm error=%.3e nm (%.3e px)\n",
                    static_cast<unsigned int>(i + 1u), edges[i][0u],
                    edges[i][1u], expected, measured, error_nm,
                    error_nm / dx_nm);
    }
}

void test_redline5_threshold_cd() {
    const EuvDevelopment dev{EuvDevelopParams()};
    const int width = 201;
    const double dx_nm = 1.0;
    const double x0 = 80.0;
    const double x1 = 120.0;
    const double sigma = 6.0;
    const double sqrt2 = std::sqrt(2.0);

    /*
     * 高斯模糊的线宽剖面：宽度 [x0,x1] 的顶部帽（剩余胶线）与一维高斯核卷积，
     * 解析形式为 h(x) = 0.5*(erf((x-x0)/(sqrt2*sigma))
     *                    - erf((x-x1)/(sqrt2*sigma)))。
     * 方向推导（中心厚、两侧薄的剩余胶线）：阈值越高，左右穿越点越向线中心
     * 收缩，故 CD 必须严格单调递减；若测的是中心薄的开口则方向相反。
     */
    std::vector<double> blurred(static_cast<std::size_t>(width), 0.0);
    for (int x = 0; x < width; ++x) {
        const double px = static_cast<double>(x) + 0.5; /* 像素中心坐标。 */
        blurred[static_cast<std::size_t>(x)] =
            0.5 * (std::erf((px - x0) / (sqrt2 * sigma)) -
                   std::erf((px - x1) / (sqrt2 * sigma)));
    }

    const std::vector<double> thresholds = {0.2, 0.4, 0.6};
    std::vector<double> cds;
    for (std::size_t i = 0u; i < thresholds.size(); ++i) {
        const double cd = dev.cd_from_profile(blurred, width, dx_nm,
                                              thresholds[i]);
        CHECK(std::isfinite(cd));
        CHECK(cd > 0.0);
        if (i > 0u) {
            CHECK(cd < cds[i - 1u]); /* 红线第 5 条：严格单调，不放宽。 */
        }
        cds.push_back(cd);
    }
    CHECK(cds[0u] > cds[1u]);
    CHECK(cds[1u] > cds[2u]);
    std::printf("[redline #5] threshold 0.2/0.4/0.6 -> CD = "
                "%.6f/%.6f/%.6f nm (strictly decreasing)\n",
                cds[0u], cds[1u], cds[2u]);
}

void test_develop_grid() {
    const EuvDevelopment dev{EuvDevelopParams()};
    const int width = 16;
    const int height = 8;
    const std::size_t count = static_cast<std::size_t>(width * height);

    const std::vector<double> uniform(count, 0.4);
    const std::vector<double> uniform_out =
        dev.develop_grid(uniform, width, height);
    CHECK(uniform_out.size() == count);
    const double expected_uniform = dev.residual_thickness(0.4, 30.0);
    for (std::size_t i = 0u; i < uniform_out.size(); ++i) {
        CHECK(near(uniform_out[i], expected_uniform, 0.0));
        CHECK(std::isfinite(uniform_out[i]));
    }

    std::vector<double> mixed(count, 0.0);
    for (std::size_t i = 0u; i < count; ++i) {
        mixed[i] = 0.1 + 0.8 * static_cast<double>(i % 17u) / 16.0;
    }
    mixed[0u] = std::numeric_limits<double>::quiet_NaN();
    mixed[1u] = std::numeric_limits<double>::infinity();
    mixed[2u] = -std::numeric_limits<double>::infinity();
    const std::vector<double> mixed_out =
        dev.develop_grid(mixed, width, height);
    CHECK(mixed_out.size() == count);
    double max_diff = 0.0;
    for (std::size_t i = 0u; i < mixed_out.size(); ++i) {
        const double expected = dev.residual_thickness(mixed[i], 30.0);
        CHECK(near(mixed_out[i], expected, 1e-9));
        CHECK(mixed_out[i] >= 0.0 && mixed_out[i] <= 1.0);
        const double diff = std::fabs(mixed_out[i] - expected);
        if (diff > max_diff) {
            max_diff = diff;
        }
    }
    CHECK(near(mixed_out[0u], 1.0, 0.0));

    const std::vector<double> padded = dev.develop_grid(std::vector<double>(2u, 0.5),
                                                        width, height);
    CHECK(padded.size() == count);
    CHECK(near(padded[count - 1u], 1.0, 0.0)); /* 缺项按 0 酸处理。 */
    CHECK(dev.develop_grid(uniform, 0, height).empty());
    CHECK(dev.develop_grid(uniform, width, -1).empty());

    std::printf("develop_grid: %u pts, uniform=%.9f, max pointwise diff=%.3e\n",
                static_cast<unsigned int>(count), expected_uniform, max_diff);
}

void test_invalid_and_metadata() {
    const EuvDevelopment defaults{EuvDevelopParams()};
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    EuvDevelopParams bad;
    bad.threshold = nan;
    bad.mack_n = -1.0;
    bad.mack_m = inf;
    bad.develop_time = 0.0;
    const EuvDevelopment clamped{bad};
    CHECK(std::isfinite(clamped.development_rate(0.8, 0.0)));
    CHECK(std::isfinite(clamped.residual_thickness(0.8, 30.0)));
    const std::vector<double> out = clamped.develop_grid({0.2, 0.8}, 2, 1);
    CHECK(out.size() == 2u);
    for (std::size_t i = 0u; i < out.size(); ++i) {
        CHECK(std::isfinite(out[i]));
        CHECK(out[i] >= 0.0 && out[i] <= 1.0);
    }

    /* 无穿越点：全程高于或低于阈值，或非法输入，均返回 0。 */
    const std::vector<double> flat(static_cast<std::size_t>(16), 0.5);
    CHECK(near(defaults.cd_from_profile(flat, 16, 1.0, 0.5), 0.0, 0.0));
    CHECK(near(defaults.cd_from_profile(flat, 16, 1.0, 0.9), 0.0, 0.0));
    CHECK(near(defaults.cd_from_profile(flat, 16, 0.0, 0.5), 0.0, 0.0));
    CHECK(near(defaults.cd_from_profile(flat, 16, nan, 0.5), 0.0, 0.0));
    CHECK(near(defaults.cd_from_profile(flat, 16, 1.0, nan), 0.0, 0.0));
    CHECK(near(defaults.cd_from_profile(flat, 0, 1.0, 0.5), 0.0, 0.0));

    /* metadata_json 可被 EuvJson::parse 再解析。 */
    const std::string text = defaults.metadata_json();
    CHECK(!text.empty());
    EuvJson parsed;
    bool parsed_ok = false;
    try {
        parsed = EuvJson::parse(text);
        parsed_ok = true;
    } catch (...) {
        parsed_ok = false;
    }
    CHECK(parsed_ok);
    CHECK(parsed.raw().is_array());
    CHECK(parsed.raw().size() == 4u);

    const char* const expected_keys[4u] = {
        "resist.develop.threshold", "resist.develop.mack_n",
        "resist.develop.mack_m", "resist.develop.time"};
    const char* const expected_units[4u] = {
        "normalized", "dimensionless", "dimensionless", "normalized_time"};
    for (std::size_t i = 0u; i < parsed.raw().size() && i < 4u; ++i) {
        const EuvJson item(parsed.raw().at(i));
        CHECK(item.get_string("key") == expected_keys[i]);
        CHECK(item.get_string("value") != "");
        CHECK(item.get_string("unit") == expected_units[i]);
        CHECK(item.get_string("source") == "assumption");
        CHECK(item.get_string("fidelity_level") ==
              EuvConstants::fidelity_level);
        CHECK(item.get_string("ref").find("teaching placeholder") !=
              std::string::npos);
    }
    std::printf("invalid inputs clamped; metadata_json: %u entries, "
                "fidelity_level=%s\n",
                static_cast<unsigned int>(parsed.raw().size()),
                EuvConstants::fidelity_level);
}

}  // namespace

int main() {
    test_mack_rate();
    test_residual_thickness();
    test_subpixel_cd();
    test_redline5_threshold_cd();
    test_develop_grid();
    test_invalid_and_metadata();

    if (g_failures != 0) {
        std::printf("test_develop: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_develop: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
