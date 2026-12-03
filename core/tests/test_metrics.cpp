/*
 * PR2-06 unit tests: teaching-scale L0 NILS / EPE / CD metric extraction.
 * No test framework: CHECK prints the source line and increments a failure
 * counter; main() returns 1 if anything failed. Thresholds are fixed in
 * advance and are not relaxed to make tests pass.
 *
 * 精度话术：教学级 L0 指标提取，非工程级；不确定带为占位值，非真实量测统计。
 */

#include "Metrics.h"

#include "Constants.h"
#include "Illumination.h"
#include "Imaging.h"
#include "Json.h"
#include "Mask.h"
#include "Pupil.h"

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

/* 与 test_imaging.cpp 同构的 1:1 光栅，目标 CD=50 nm（与 EuvMetrics 默认一致）。 */
EuvMaskParams grating_mask() {
    EuvMaskParams params;
    params.pitch_nm = 100.0;
    params.cd_nm = 50.0;
    params.grid_width = 64;
    params.grid_height = 64;
    params.absorber_transmission = 0.0;
    return params;
}

EuvImagingParams unified_grid() {
    EuvImagingParams params;
    params.grid_width = 64;
    params.grid_height = 64;
    params.dose_scale = 1.0;
    return params;
}

/* 与 test_develop.cpp 同构的中心剩余胶线：线性过渡穿越点精确落在给定边缘。 */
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

/* 教学用正弦 aerial 行（周期 16 点），用于单网格的 all_from_profiles 测试。 */
std::vector<double> sinusoid_row(int width) {
    const double two_pi = 6.28318530717958647692;
    std::vector<double> row(static_cast<std::size_t>(width), 0.0);
    for (int x = 0; x < width; ++x) {
        row[static_cast<std::size_t>(x)] =
            0.5 + 0.5 * std::sin(two_pi * static_cast<double>(x) / 16.0);
    }
    return row;
}

/* 从整幅 aerial image 中抽第 row 行，作为单行输入喂给 nils_from_aerial。 */
std::vector<double> extract_row(const std::vector<double>& intensity,
                                int width, int row) {
    const std::size_t base = static_cast<std::size_t>(row) *
                             static_cast<std::size_t>(width);
    std::vector<double> result(static_cast<std::size_t>(width), 0.0);
    for (int x = 0; x < width; ++x) {
        result[static_cast<std::size_t>(x)] =
            intensity[base + static_cast<std::size_t>(x)];
    }
    return result;
}

void test_nils_from_aerial() {
    const EuvMetrics metrics{EuvMetricsParams()};
    const int width = 64;
    const double dx_nm = 1.0;

    /* 均匀光强：无任何阈值穿越，NILS 必须为 0。 */
    const std::vector<double> uniform(static_cast<std::size_t>(width), 0.5);
    const EuvMetricValue flat =
        metrics.nils_from_aerial(uniform, width, dx_nm, 0.3);
    CHECK(near(flat.value, 0.0, 0.0));
    CHECK(std::isfinite(flat.value));
    CHECK(flat.name == "NILS");
    CHECK(flat.unit == "dimensionless");
    CHECK(flat.fidelity_level == EuvConstants::fidelity_level);
    CHECK(flat.uncertainty == 0.0);

    /* 阶跃光强 0->1（周期边界两处穿越）：中心差分斜率=1/(2dx)，
     * NILS = (50/0.5)*(1/(2*1)) = 50，有限且 > 0。 */
    std::vector<double> step(static_cast<std::size_t>(width), 0.0);
    for (int x = width / 2; x < width; ++x) {
        step[static_cast<std::size_t>(x)] = 1.0;
    }
    const EuvMetricValue stepped =
        metrics.nils_from_aerial(step, width, dx_nm, 0.5);
    CHECK(stepped.value > 0.0);
    CHECK(std::isfinite(stepped.value));
    CHECK(near(stepped.value, 50.0, 1e-9));
    CHECK(stepped.fidelity_level == EuvConstants::fidelity_level);
    std::printf("NILS step: %.9f (analytic 50); uniform: %.9f\n",
                stepped.value, flat.value);

    /*
     * 与 EuvAerialImage::nils 的同一输入对照：
     * 取真实 1D 光栅的 aerial image 第 32 行（0/±1 级主导，近似正弦剖面），
     * 同一行数据同时喂给成像层 nils(threshold,row) 与本卡 nils_from_aerial。
     * 两者 CD 都取 50 nm、中心差分公式逐字同构，故应逐点一致（1e-6）。
     */
    EuvIlluminationParams illum;
    illum.shape = EuvIlluminationShape::Circle;
    illum.sigma = 0.7;
    const EuvPupilParams pupil;
    const EuvAerialImage image(grating_mask(), illum, pupil, unified_grid());
    const std::vector<double> aerial =
        extract_row(image.intensity_nm(), image.width(), 32);
    const double aerial_threshold = 0.3;
    const double nils_image = image.nils(aerial_threshold, 32);
    const double nils_metrics =
        metrics.nils_from_aerial(aerial, image.width(), image.dx_nm(),
                                 aerial_threshold).value;
    CHECK(nils_image > 0.0);
    CHECK(nils_metrics > 0.0);
    CHECK(near(nils_metrics, nils_image, 1e-6));
    CHECK(std::isfinite(nils_metrics));
    std::printf("NILS consistency: imaging=%.12f metrics=%.12f diff=%.3e\n",
                nils_image, nils_metrics, std::fabs(nils_metrics - nils_image));
}

void test_cd_from_thickness() {
    const EuvMetrics metrics{EuvMetricsParams()};
    const int width = 48;
    const double dx_nm = 2.0;
    const double threshold = 0.5;
    const std::vector<double> row =
        subpixel_line(width, 10.25, 29.75, 0.25, threshold);

    const EuvMetricValue cd =
        metrics.cd_from_thickness(row, width, dx_nm, threshold);
    CHECK(near(cd.value, 39.0, 1e-6)); /* (29.75-10.25)*2 = 39 nm */
    CHECK(std::isfinite(cd.value));
    CHECK(cd.name == "CD");
    CHECK(cd.unit == "nm");
    CHECK(cd.fidelity_level == EuvConstants::fidelity_level);
    CHECK(near(cd.uncertainty, 2.0, 0.0));
    std::printf("CD subpixel: %.9f nm (expected 39.000000000), "
                "uncertainty=%.1f nm\n",
                cd.value, cd.uncertainty);
}

void test_epe() {
    const EuvMetrics metrics{EuvMetricsParams()};
    const int width = 48;
    const double dx_nm = 2.0;
    const double threshold = 0.5;
    const std::vector<double> row =
        subpixel_line(width, 10.25, 29.75, 0.25, threshold);

    /* target=40 nm -> EPE = 39 - 40 = -1 nm（负 = 线宽偏小）。 */
    const EuvMetricValue short_by_one = metrics.epe(row, width, dx_nm,
                                                    threshold, 40.0);
    CHECK(near(short_by_one.value, -1.0, 1e-6));
    CHECK(short_by_one.name == "EPE");
    CHECK(short_by_one.unit == "nm");
    CHECK(short_by_one.fidelity_level == EuvConstants::fidelity_level);
    CHECK(near(short_by_one.uncertainty, 2.0, 0.0));

    /* 覆盖参数生效：target=39.5 -> EPE=-0.5；target=41 -> EPE=+2（偏大）。 */
    const EuvMetricValue overridden = metrics.epe(row, width, dx_nm,
                                                  threshold, 39.5);
    CHECK(near(overridden.value, -0.5, 1e-6));
    const std::vector<double> wide_row =
        subpixel_line(width, 10.25, 30.75, 0.25, threshold);
    const EuvMetricValue positive = metrics.epe(wide_row, width, dx_nm,
                                                threshold, 40.0);
    CHECK(near(positive.value, 1.0, 1e-6)); /* 41 - 40 = +1，线宽偏大 */

    /* 非法覆盖回退到构造参数 50 nm -> 39 - 50 = -11 nm。 */
    const double nan = std::numeric_limits<double>::quiet_NaN();
    CHECK(near(metrics.epe(row, width, dx_nm, threshold, nan).value, -11.0,
               1e-6));
    CHECK(near(metrics.epe(row, width, dx_nm, threshold, 0.0).value, -11.0,
               1e-6));
    std::printf("EPE: target40=%.6f target39.5=%.6f positive=%.6f "
                "fallback50=%.6f nm\n",
                short_by_one.value, overridden.value, positive.value,
                metrics.epe(row, width, dx_nm, threshold, nan).value);
}

void test_all_from_profiles() {
    const EuvMetrics metrics{EuvMetricsParams()};

    /* 两项输入共用同一 48 点 / dx=2 nm 网格（真实 CLI 中两者本就同网格）。 */
    const std::vector<double> aerial = sinusoid_row(48);
    const std::vector<double> thickness =
        subpixel_line(48, 10.25, 29.75, 0.25, 0.5);
    const double dx_nm = 2.0;

    const std::vector<EuvMetricValue> result = metrics.all_from_profiles(
        aerial, thickness, 48, dx_nm, 0.3, 0.5);

    CHECK(result.size() == 3u);
    const char* const expected_names[3u] = {"NILS", "CD", "EPE"};
    const char* const expected_units[3u] = {"dimensionless", "nm", "nm"};
    for (std::size_t i = 0u; i < result.size() && i < 3u; ++i) {
        CHECK(result[i].name == expected_names[i]);
        CHECK(result[i].unit == expected_units[i]);
        CHECK(result[i].fidelity_level == EuvConstants::fidelity_level);
        CHECK(std::isfinite(result[i].value));
        CHECK(std::isfinite(result[i].uncertainty));
    }
    CHECK(near(result[1u].value, 39.0, 1e-6));
    CHECK(near(result[2u].value, -11.0, 1e-6)); /* 默认目标 50 nm */
    std::printf("all_from_profiles: NILS=%.6f CD=%.6f EPE=%.6f\n",
                result[0u].value, result[1u].value, result[2u].value);
}

void test_to_json() {
    const EuvMetrics metrics{EuvMetricsParams()};
    const std::vector<double> aerial = sinusoid_row(48);
    const std::vector<double> thickness =
        subpixel_line(48, 10.25, 29.75, 0.25, 0.5);
    const std::vector<EuvMetricValue> values = metrics.all_from_profiles(
        aerial, thickness, 48, 2.0, 0.3, 0.5);

    const std::string text = metrics.to_json(values);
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
    CHECK(parsed.raw().size() == 3u);

    const char* const expected_names[3u] = {"NILS", "CD", "EPE"};
    for (std::size_t i = 0u; i < parsed.raw().size() && i < 3u; ++i) {
        const nlohmann::json& item = parsed.raw().at(i);
        CHECK(item.is_object());
        CHECK(item.contains("name"));
        CHECK(item.contains("value"));
        CHECK(item.contains("unit"));
        CHECK(item.contains("fidelity_level"));
        CHECK(item.contains("uncertainty"));
        CHECK(item.contains("source")); /* 第六字段 */
        const EuvJson view(item);
        CHECK(view.get_string("name") == expected_names[i]);
        CHECK(std::isfinite(view.get_double("value", 0.0)));
        CHECK(view.get_string("fidelity_level") ==
              EuvConstants::fidelity_level);
        CHECK(view.get_string("source") == "assumption");
        CHECK(near(view.get_double("value", 0.0), values[i].value, 1e-12));
    }
    std::printf("to_json: %u entries, 6 fields each; %s\n",
                static_cast<unsigned int>(parsed.raw().size()), text.c_str());
}

void test_boundary_and_invalid() {
    const EuvMetrics metrics{EuvMetricsParams()};
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const int width = 64;
    const double dx_nm = 1.0;

    std::vector<double> step(static_cast<std::size_t>(width), 0.0);
    for (int x = width / 2; x < width; ++x) {
        step[static_cast<std::size_t>(x)] = 1.0;
    }
    const std::vector<double> uniform(static_cast<std::size_t>(width), 0.5);

    /* NILS 边界：width<=0 / dx<=0 / threshold 不在 (0,1) / 剖面不足 -> 0。 */
    CHECK(near(metrics.nils_from_aerial(step, 0, dx_nm, 0.5).value, 0.0, 0.0));
    CHECK(near(metrics.nils_from_aerial(step, -1, dx_nm, 0.5).value, 0.0, 0.0));
    CHECK(near(metrics.nils_from_aerial(step, 1, dx_nm, 0.5).value, 0.0, 0.0));
    CHECK(near(metrics.nils_from_aerial(step, width, 0.0, 0.5).value, 0.0, 0.0));
    CHECK(near(metrics.nils_from_aerial(step, width, -1.0, 0.5).value, 0.0, 0.0));
    CHECK(near(metrics.nils_from_aerial(step, width, nan, 0.5).value, 0.0, 0.0));
    CHECK(near(metrics.nils_from_aerial(step, width, dx_nm, 0.0).value, 0.0, 0.0));
    CHECK(near(metrics.nils_from_aerial(step, width, dx_nm, 1.0).value, 0.0, 0.0));
    CHECK(near(metrics.nils_from_aerial(step, width, dx_nm, nan).value, 0.0, 0.0));
    CHECK(near(metrics.nils_from_aerial(step, width, dx_nm, inf).value, 0.0, 0.0));
    CHECK(near(metrics.nils_from_aerial(step, 10, dx_nm, 0.5).value, 0.0, 0.0));
    CHECK(near(metrics.nils_from_aerial(uniform, width, dx_nm, 0.5).value,
               0.0, 0.0));

    /* CD/EPE 边界：非法入参与无穿越剖面 -> 0，且字段齐全有限。 */
    const EuvMetricValue bad_cd =
        metrics.cd_from_thickness(uniform, 0, dx_nm, 0.5);
    CHECK(near(bad_cd.value, 0.0, 0.0));
    CHECK(std::isfinite(bad_cd.value));
    CHECK(bad_cd.fidelity_level == EuvConstants::fidelity_level);
    CHECK(near(metrics.cd_from_thickness(uniform, width, 0.0, 0.5).value,
               0.0, 0.0));
    CHECK(near(metrics.cd_from_thickness(uniform, width, dx_nm, nan).value,
               0.0, 0.0));
    CHECK(near(metrics.cd_from_thickness(uniform, width, dx_nm, 0.5).value,
               0.0, 0.0));
    const EuvMetricValue bad_epe = metrics.epe(uniform, width, dx_nm, 0.5, 40.0);
    CHECK(near(bad_epe.value, 0.0, 0.0)); /* 明确定义：无穿越 -> EPE=0 */
    CHECK(std::isfinite(bad_epe.value));
    CHECK(bad_epe.fidelity_level == EuvConstants::fidelity_level);

    /* 全部非法构造参数被钳制，输出仍有限、符号正确、不确定带为占位值。 */
    EuvMetricsParams bad_params;
    bad_params.target_cd_nm = nan;
    bad_params.epe_threshold = 1.5;
    bad_params.cd_uncertainty_nm = -3.0;
    const EuvMetrics clamped{bad_params};
    const EuvMetricValue fixed_cd =
        clamped.cd_from_thickness(subpixel_line(48, 10.25, 29.75, 0.25, 0.5),
                                  48, 2.0, 0.5);
    CHECK(near(fixed_cd.value, 39.0, 1e-6));
    CHECK(near(fixed_cd.uncertainty, 2.0, 0.0));
    const EuvMetricValue fixed_nils =
        clamped.nils_from_aerial(step, width, dx_nm, 0.5);
    CHECK(near(fixed_nils.value, 50.0, 1e-9)); /* target_cd 钳回 50 nm */
    CHECK(std::isfinite(fixed_nils.value));

    /* all_from_profiles 在非法输入下返回三项 0 值，字段仍齐全有限。 */
    const std::vector<EuvMetricValue> zeros = metrics.all_from_profiles(
        uniform, uniform, width, dx_nm, nan, nan);
    CHECK(zeros.size() == 3u);
    for (std::size_t i = 0u; i < zeros.size(); ++i) {
        CHECK(near(zeros[i].value, 0.0, 0.0));
        CHECK(std::isfinite(zeros[i].value));
        CHECK(std::isfinite(zeros[i].uncertainty));
        CHECK(zeros[i].fidelity_level == EuvConstants::fidelity_level);
    }
    CHECK(metrics.to_json(zeros).find("\"NILS\"") != std::string::npos);
    std::printf("boundary: invalid inputs -> finite zeros; "
                "clamped target_cd NILS=%.6f CD=%.6f uncertainty=%.1f\n",
                fixed_nils.value, fixed_cd.value, fixed_cd.uncertainty);
}

}  // namespace

int main() {
    test_nils_from_aerial();
    test_cd_from_thickness();
    test_epe();
    test_all_from_profiles();
    test_to_json();
    test_boundary_and_invalid();

    if (g_failures != 0) {
        std::printf("test_metrics: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_metrics: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
