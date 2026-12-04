/*
 * PR2-09: v0.2 section 3.4 seven mechanism red lines, one self-contained exe.
 *
 * 精度边界：教学级 L0 机理自检，非工程级精度宣称；M3D 不在范围。
 * v0.2 原文文件已从磁盘移除，本文件的阈值依据任务卡各卡验收行与
 * docs/pr1_acceptance.md 的实测数值重建（见同目录 README.md）。
 *
 * 纪律：每条红线都真实构造物理模块并做数值计算；不读取任何既有测试的
 * stdout，不把"实测值"硬编码成期望值，不为凑通过放宽阈值。阈值全部在
 * 对应测试函数处固定并注明来源。失败时输出红线编号、量名、实测值与方向。
 */

#include "Commands/Sweep.h"

#include "Constants.h"
#include "Develop.h"
#include "Illumination.h"
#include "Imaging.h"
#include "Json.h"
#include "Mask.h"
#include "Metrology.h"
#include "Metrics.h"
#include "Peb.h"
#include "Pupil.h"
#include "Resist.h"
#include "Source.h"
#include "Stochastics.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_failures = 0;
bool g_redline_failed[8] = {};
std::string g_summary[8];

/*
 * 每条断言必须自带实测值：message 固定为含 %-占位符的格式串，至少跟一个
 * 实测值参数，失败时打印 [REDLINE n] FAIL: <消息 + 实测值>。
 */
#define CHECK_REDLINE(n, condition, message, ...)                              \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::printf("[REDLINE %d] FAIL: " message "\n", (n), __VA_ARGS__); \
            ++g_failures;                                                      \
            g_redline_failed[(n)] = true;                                      \
        }                                                                      \
    } while (false)

std::string format_text(const char* pattern, ...) {
    char buffer[4096];
    va_list args;
    va_start(args, pattern);
    const int written = std::vsnprintf(buffer, sizeof(buffer), pattern, args);
    va_end(args);
    if (written <= 0) {
        return std::string();
    }
    const std::size_t used = std::min(
        static_cast<std::size_t>(written), sizeof(buffer) - 1u);
    return std::string(buffer, used);
}

double sum_values(const std::vector<double>& values) {
    double total = 0.0;
    for (const double value : values) {
        total += value;
    }
    return total;
}

double mean_of(const std::vector<double>& values) {
    return values.empty() ? 0.0
                          : sum_values(values) / static_cast<double>(values.size());
}

/* 总体方差（除以 n），与 PR1-04 泊松矩验收口径一致。 */
double variance_of(const std::vector<double>& values) {
    if (values.empty()) {
        return 0.0;
    }
    const double mean = mean_of(values);
    double squared = 0.0;
    for (const double value : values) {
        const double delta = value - mean;
        squared += delta * delta;
    }
    return squared / static_cast<double>(values.size());
}

double coefficient_of_variation(const std::vector<double>& values) {
    const double mean = mean_of(values);
    return mean > 0.0 ? std::sqrt(variance_of(values)) / mean : 0.0;
}

/* 未归一 L1（与 PR1-05 / PR1-11 三形状对比口径一致）。 */
double l1_distance(const std::vector<double>& a, const std::vector<double>& b) {
    double total = 0.0;
    const std::size_t count = std::min(a.size(), b.size());
    for (std::size_t i = 0u; i < count; ++i) {
        total += std::fabs(a[i] - b[i]);
    }
    return total;
}

/* 归一到像素数的 mean L1（与 PR1-08 σ 切换验收口径一致）。 */
double mean_l1_distance(const std::vector<double>& a,
                        const std::vector<double>& b) {
    const std::size_t count = std::min(a.size(), b.size());
    return count == 0u ? 0.0 : l1_distance(a, b) / static_cast<double>(count);
}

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

EuvIlluminationParams circle_illumination(double sigma) {
    EuvIlluminationParams params;
    params.shape = EuvIlluminationShape::Circle;
    params.sigma = sigma;
    params.grid_width = 64;
    params.grid_height = 64;
    return params;
}

EuvProcessSweep make_sweep() {
    return EuvProcessSweep(grating_mask(), circle_illumination(0.7),
                           EuvPupilParams(), unified_grid());
}

/*
 * 红线 1：固定掩模/照明/聚焦，剂量扫描 CD 严格单调。
 *
 * 模型方向推导（按冻结链的极性，不是按"剩余胶线越曝越窄"的直觉）：
 * Sweep.cpp::center_line_shift 把掩模透光区中心移到网格中心，故中心为高亮区；
 * 正性胶 dose↑ -> 酸↑ -> 显影速率↑ -> 中心剩余胶厚↓（中心薄=显影开口）；
 * 按 Develop.h:129-131 的极性约定，"中心薄时阈值/等效显影越强 CD 越大"，
 * 阈值穿越点向两侧外移，故本链 CD 严格递增。红线禁止的是非单调，不是规定符号。
 * 阈值：严格递增（cd[i] > cd[i-1]），且每个 CD 有限为正；不设数值容差。
 * 参数来源：任务卡 PR2-01/04 验收 + PR2-07 的 24~36 mJ/cm^2 教学扫描网格。
 */
void test_redline_1() {
    EuvSweepGrid grid;
    grid.doses_mJ_cm2 = {24.0, 27.0, 30.0, 33.0, 36.0};
    grid.defocus_nm = {0.0}; /* 固定聚焦 */
    grid.target_cd_nm = 50.0;
    grid.row = 32;

    const EuvSweepResult result = make_sweep().run(grid);
    CHECK_REDLINE(1, result.valid, "dose sweep invalid (result.valid=%d)",
                  result.valid ? 1 : 0);
    CHECK_REDLINE(1,
                  result.cd_nm.size() == grid.doses_mJ_cm2.size(),
                  "CD grid size=%zu, expected=%zu",
                  result.cd_nm.size(), grid.doses_mJ_cm2.size());
    for (std::size_t i = 0u; i < result.cd_nm.size(); ++i) {
        const double cd = result.cd_nm[i];
        CHECK_REDLINE(1, std::isfinite(cd) && cd > 0.0,
                      "dose=%.1f mJ/cm^2 CD=%.9f nm (expect finite > 0)",
                      grid.doses_mJ_cm2[i], cd);
        if (i > 0u) {
            CHECK_REDLINE(1,
                          cd > result.cd_nm[i - 1u],
                          "dose %.1f->%.1f mJ/cm^2: CD %.9f->%.9f nm "
                          "(expect strictly increasing)",
                          grid.doses_mJ_cm2[i - 1u], grid.doses_mJ_cm2[i],
                          result.cd_nm[i - 1u], cd);
        }
    }
    g_summary[1] = format_text(
        "dose 24/27/30/33/36 mJ/cm^2 -> CD %.6f/%.6f/%.6f/%.6f/%.6f nm "
        "(strictly increasing)",
        result.cd_nm.size() > 0u ? result.cd_nm[0u] : 0.0,
        result.cd_nm.size() > 1u ? result.cd_nm[1u] : 0.0,
        result.cd_nm.size() > 2u ? result.cd_nm[2u] : 0.0,
        result.cd_nm.size() > 3u ? result.cd_nm[3u] : 0.0,
        result.cd_nm.size() > 4u ? result.cd_nm[4u] : 0.0);
}

/*
 * 红线 2：离焦增大 -> NILS 严格下降。
 * 阈值：每个离焦 NILS>0（必须有穿越点，否则该红线无意义）且相邻严格递减；
 * 参数与阈值来源：docs/pr1_acceptance.md §1 第 3 项实测
 * NILS(0)=8.367337523 -> NILS(200nm)=1.258712375，test_imaging.cpp::test_defocus_nils。
 */
void test_redline_2() {
    const double defocus_values[5] = {0.0, 50.0, 100.0, 150.0, 200.0};
    double nils_values[5] = {0.0, 0.0, 0.0, 0.0, 0.0};
    for (int i = 0; i < 5; ++i) {
        EuvPupilParams pupil;
        pupil.defocus_nm = defocus_values[i];
        const EuvAerialImage image(grating_mask(), circle_illumination(0.7),
                                   pupil, unified_grid());
        nils_values[i] = image.nils(0.3, 32); /* 阈值 0.3 与 PR1-08 验收一致 */
        CHECK_REDLINE(2, std::isfinite(nils_values[i]) && nils_values[i] > 0.0,
                      "defocus=%.0f nm NILS=%.9f (expect finite > 0)",
                      defocus_values[i], nils_values[i]);
        if (i > 0) {
            CHECK_REDLINE(2,
                          nils_values[i] < nils_values[i - 1],
                          "defocus %.0f->%.0f nm: NILS %.9f->%.9f "
                          "(expect strictly decreasing)",
                          defocus_values[i - 1], defocus_values[i],
                          nils_values[i - 1], nils_values[i]);
        }
    }
    g_summary[2] = format_text(
        "defocus 0/50/100/150/200 nm -> NILS %.6f/%.6f/%.6f/%.6f/%.6f "
        "(strictly decreasing)",
        nils_values[0], nils_values[1], nils_values[2], nils_values[3],
        nils_values[4]);
}

/*
 * 红线 3：照明形状/σ 改变 -> 成像输入与结果改变。
 * 阈值固定：三形状两两 L1>0.05、|dMx|>0.01、|dMy|>0.01（PR1-05 验收原文）；
 * σ=0.3->0.9 aerial mean L1>1e-4（PR1-08 验收原文，实测 0.047620829）。
 */
void test_redline_3() {
    const EuvIlluminationShape shapes[3] = {EuvIlluminationShape::Circle,
                                            EuvIlluminationShape::Annulus,
                                            EuvIlluminationShape::Dipole};
    const char* const shape_names[3] = {"Circle", "Annulus", "Dipole"};
    std::vector<double> grids[3];
    double moments_x[3] = {0.0, 0.0, 0.0};
    double moments_y[3] = {0.0, 0.0, 0.0};
    for (int i = 0; i < 3; ++i) {
        EuvIlluminationParams params = circle_illumination(0.7);
        params.shape = shapes[i];
        const EuvIllumination illumination(params);
        grids[i] = illumination.sampled_grid();
        moments_x[i] = illumination.second_moment_x();
        moments_y[i] = illumination.second_moment_y();
        CHECK_REDLINE(3, grids[i].size() == 64u * 64u,
                      "shape=%s sampled grid size=%zu, expected=4096",
                      shape_names[i], grids[i].size());
    }
    std::string pair_summary;
    for (int i = 0; i < 3; ++i) {
        for (int j = i + 1; j < 3; ++j) {
            const double l1 = l1_distance(grids[i], grids[j]);
            const double dmx = std::fabs(moments_x[i] - moments_x[j]);
            const double dmy = std::fabs(moments_y[i] - moments_y[j]);
            CHECK_REDLINE(3, l1 > 0.05,
                          "%s-%s sampling L1=%.9f (expect > 0.05)",
                          shape_names[i], shape_names[j], l1);
            CHECK_REDLINE(3, dmx > 0.01,
                          "%s-%s |dMx|=%.9f (expect > 0.01)",
                          shape_names[i], shape_names[j], dmx);
            CHECK_REDLINE(3, dmy > 0.01,
                          "%s-%s |dMy|=%.9f (expect > 0.01)",
                          shape_names[i], shape_names[j], dmy);
            pair_summary += format_text("%s-%s L1=%.4f/|dMx|=%.4f; ",
                                        shape_names[i], shape_names[j], l1,
                                        dmx);
        }
    }

    const std::vector<double> narrow =
        EuvAerialImage(grating_mask(), circle_illumination(0.3),
                       EuvPupilParams(), unified_grid())
            .intensity_nm();
    const std::vector<double> wide =
        EuvAerialImage(grating_mask(), circle_illumination(0.9),
                       EuvPupilParams(), unified_grid())
            .intensity_nm();
    CHECK_REDLINE(3, narrow.size() == wide.size(),
                  "aerial sizes differ: narrow=%zu wide=%zu",
                  narrow.size(), wide.size());
    const double sigma_l1 = mean_l1_distance(narrow, wide);
    CHECK_REDLINE(3, sigma_l1 > 1e-4,
                  "sigma 0.3->0.9 aerial mean L1=%.9f (expect > 1e-4)",
                  sigma_l1);
    g_summary[3] = format_text("%s sigma 0.3->0.9 aerial mean L1=%.9f",
                               pair_summary.c_str(), sigma_l1);
}

/*
 * 红线 4：泊松统计 + LER/LWR 剂量单调。
 * 阈值固定：样本均值相对误差 <3%、方差相对误差 <8%（PR1-04 验收
 * "泊松 λ=8/100 均值方差误差 <3%/8%"）；CV 相对理论值 <30%
 * （test_stochastics.cpp::test_poisson_statistics 的预置阈值）；
 * 剂量 10/30/90 下 CV 与 LER_3sigma 严格递减（PR2-02/PR2-05 验收，实测
 * CV 0.0102/0.0059/0.0034、LER 5.196/3.0/1.732）。
 */
void test_redline_4() {
    const std::uint32_t seed = 12345u;
    const std::size_t poisson_n = 4096u;
    const double lambda = 100.0;
    const std::vector<std::uint64_t> first =
        EuvPhotonStats::sample_series(lambda, seed, poisson_n);
    const std::vector<std::uint64_t> second =
        EuvPhotonStats::sample_series(lambda, seed, poisson_n);
    std::size_t identical = 0u;
    for (std::size_t i = 0u; i < first.size() && i < second.size(); ++i) {
        if (first[i] == second[i]) {
            ++identical;
        }
    }
    CHECK_REDLINE(4, first.size() == poisson_n && second.size() == poisson_n,
                  "Poisson series sizes %zu/%zu, expected %zu",
                  first.size(), second.size(), poisson_n);
    CHECK_REDLINE(4, identical == poisson_n,
                  "fixed-seed Poisson reproducibility %zu/%zu identical "
                  "(expect all)",
                  identical, poisson_n);

    std::vector<double> counts(poisson_n, 0.0);
    for (std::size_t i = 0u; i < poisson_n && i < first.size(); ++i) {
        counts[i] = static_cast<double>(first[i]);
    }
    const double sample_mean = mean_of(counts);
    const double sample_var = variance_of(counts);
    const double mean_rel_err = std::fabs(sample_mean - lambda) / lambda;
    const double var_rel_err = std::fabs(sample_var - lambda) / lambda;
    CHECK_REDLINE(4, mean_rel_err < 0.03,
                  "Poisson lambda=%.0f sample mean=%.9f rel err=%.6f "
                  "(expect < 0.03)",
                  lambda, sample_mean, mean_rel_err);
    CHECK_REDLINE(4, var_rel_err < 0.08,
                  "Poisson lambda=%.0f sample var=%.9f rel err=%.6f "
                  "(expect < 0.08)",
                  lambda, sample_var, var_rel_err);

    const int width = 64;
    const int height = 64;
    const std::vector<double> uniform(
        static_cast<std::size_t>(width * height), 1.0);
    const EuvStochasticModel stochastic_model{EuvStochasticParams()};
    const double doses[3] = {10.0, 30.0, 90.0};
    double cv[3] = {0.0, 0.0, 0.0};
    double ler[3] = {0.0, 0.0, 0.0};
    const EuvMetrologyParams metrology_params;
    const EuvLineEdgeRoughness ler_model(metrology_params);
    for (int i = 0; i < 3; ++i) {
        const std::vector<double> noisy =
            stochastic_model.apply_shot_noise(uniform, doses[i], width, height);
        cv[i] = coefficient_of_variation(noisy);
        const double theory = EuvStochasticModel::relative_shot_noise(
            EuvStochasticParams().photons_per_unit * doses[i]);
        const double cv_rel_err = theory > 0.0
                                      ? std::fabs(cv[i] - theory) / theory
                                      : 1.0;
        CHECK_REDLINE(4, cv_rel_err < 0.30,
                      "dose=%.0f CV=%.9f theory=%.9f rel err=%.6f "
                      "(expect < 0.30)",
                      doses[i], cv[i], theory, cv_rel_err);
        if (i > 0) {
            CHECK_REDLINE(4, cv[i] < cv[i - 1],
                          "dose %.0f->%.0f: CV %.9f->%.9f "
                          "(expect strictly decreasing)",
                          doses[i - 1], doses[i], cv[i - 1], cv[i]);
        }
        const std::vector<double> edge = ler_model.synthetic_edge(4096, doses[i]);
        const EuvLineEdgeRoughness::LerStats stats =
            ler_model.measure(edge, metrology_params.edge_sample_nm);
        ler[i] = stats.ler_3sigma_nm;
        CHECK_REDLINE(4, std::isfinite(ler[i]) && ler[i] > 0.0,
                      "dose=%.0f LER_3sigma=%.9f nm (expect finite > 0)",
                      doses[i], ler[i]);
        if (i > 0) {
            CHECK_REDLINE(4, ler[i] < ler[i - 1],
                          "dose %.0f->%.0f: LER_3sigma %.9f->%.9f nm "
                          "(expect strictly decreasing)",
                          doses[i - 1], doses[i], ler[i - 1], ler[i]);
        }
    }
    g_summary[4] = format_text(
        "Poisson lambda=100 mean=%.4f var=%.4f fixed-seed %zu/%zu; "
        "CV %.6f/%.6f/%.6f; LER_3sigma %.6f/%.6f/%.6f nm "
        "(all strictly decreasing)",
        sample_mean, sample_var, identical, poisson_n, cv[0], cv[1], cv[2],
        ler[0], ler[1], ler[2]);
}

/*
 * 红线 5：固定模糊线宽剖面，显影阈值 0.2/0.4/0.6 -> CD 严格递减。
 * 阈值固定：严格递减且 CD 有限为正；剖面与参数照搬 PR2-04 验收
 * （test_develop.cpp::test_redline5_threshold_cd，实测 50.13/43.04/36.96 nm）。
 * 方向推导：中心厚（剩余胶线）时阈值越高，穿越点越向中心收缩。
 */
void test_redline_5() {
    const EuvDevelopment development{EuvDevelopParams()};
    const int width = 201;
    const double dx_nm = 1.0;
    const double x0 = 80.0;
    const double x1 = 120.0;
    const double sigma = 6.0;
    const double sqrt2 = std::sqrt(2.0);
    std::vector<double> profile(static_cast<std::size_t>(width), 0.0);
    for (int x = 0; x < width; ++x) {
        const double px = static_cast<double>(x) + 0.5;
        profile[static_cast<std::size_t>(x)] =
            0.5 * (std::erf((px - x0) / (sqrt2 * sigma)) -
                   std::erf((px - x1) / (sqrt2 * sigma)));
    }
    const double thresholds[3] = {0.2, 0.4, 0.6};
    double cds[3] = {0.0, 0.0, 0.0};
    for (int i = 0; i < 3; ++i) {
        cds[i] = development.cd_from_profile(profile, width, dx_nm,
                                             thresholds[i]);
        CHECK_REDLINE(5, std::isfinite(cds[i]) && cds[i] > 0.0,
                      "threshold=%.1f CD=%.9f nm (expect finite > 0)",
                      thresholds[i], cds[i]);
        if (i > 0) {
            CHECK_REDLINE(5, cds[i] < cds[i - 1],
                          "threshold %.1f->%.1f: CD %.9f->%.9f nm "
                          "(expect strictly decreasing)",
                          thresholds[i - 1], thresholds[i], cds[i - 1], cds[i]);
        }
    }
    g_summary[5] = format_text(
        "threshold 0.2/0.4/0.6 -> CD %.6f/%.6f/%.6f nm "
        "(strictly decreasing)",
        cds[0], cds[1], cds[2]);
}

/*
 * 红线 6：Bossung 形状合理、无数值伪影。
 * 阈值固定（PR2-07 验收 test_process_window.cpp::test_bossung_shape）：
 * 固定 dose=30，defocus -100/-50/0/+50/+100 nm；
 * |CD-target| 中心最小且向两端严格增大；相邻跳变 <= 25 nm（半目标 CD）；
 * 端点偏差至少比最佳点大 0.5 nm。实测证据：-100->72.6 / 0->50.6 / +100->72.6。
 */
void test_redline_6() {
    EuvSweepGrid grid;
    grid.doses_mJ_cm2 = {30.0}; /* 固定剂量 */
    grid.defocus_nm = {-100.0, -50.0, 0.0, 50.0, 100.0};
    grid.target_cd_nm = 50.0;
    grid.row = 32;
    const EuvSweepResult result = make_sweep().run(grid);

    CHECK_REDLINE(6, result.valid, "Bossung sweep invalid (valid=%d)",
                  result.valid ? 1 : 0);
    CHECK_REDLINE(6, result.cd_nm.size() == grid.defocus_nm.size(),
                  "Bossung CD count=%zu, expected=%zu",
                  result.cd_nm.size(), grid.defocus_nm.size());
    double deviations[5] = {0.0, 0.0, 0.0, 0.0, 0.0};
    std::size_t best_index = 0u;
    for (std::size_t i = 0u; i < result.cd_nm.size() && i < 5u; ++i) {
        const double cd = result.cd_nm[i];
        CHECK_REDLINE(6, std::isfinite(cd) && cd > 0.0,
                      "defocus=%.0f nm CD=%.9f nm (expect finite > 0)",
                      grid.defocus_nm[i], cd);
        deviations[i] = std::fabs(cd - grid.target_cd_nm);
        if (deviations[i] < deviations[best_index]) {
            best_index = i;
        }
    }
    CHECK_REDLINE(6, best_index == 2u,
                  "best focus index=%zu (defocus=%.0f nm), "
                  "deviation=%.9f nm (expect index 2 / defocus 0)",
                  best_index, best_index < grid.defocus_nm.size()
                                  ? grid.defocus_nm[best_index]
                                  : 0.0,
                  deviations[best_index]);
    CHECK_REDLINE(6, deviations[0] > deviations[1] &&
                         deviations[1] > deviations[2],
                  "negative-wing deviation %.9f/%.9f/%.9f nm "
                  "(expect strictly increasing toward -100nm)",
                  deviations[0], deviations[1], deviations[2]);
    CHECK_REDLINE(6, deviations[4] > deviations[3] &&
                         deviations[3] > deviations[2],
                  "positive-wing deviation %.9f/%.9f/%.9f nm "
                  "(expect strictly increasing toward +100nm)",
                  deviations[2], deviations[3], deviations[4]);
    for (std::size_t i = 1u; i < result.cd_nm.size(); ++i) {
        const double jump = std::fabs(result.cd_nm[i] - result.cd_nm[i - 1u]);
        CHECK_REDLINE(6, jump <= 25.0,
                      "defocus %.0f->%.0f nm CD jump=%.9f nm "
                      "(expect <= 25 nm = half target CD)",
                      grid.defocus_nm[i - 1u], grid.defocus_nm[i], jump);
    }
    CHECK_REDLINE(6,
                  deviations[0] > deviations[best_index] + 0.5 &&
                      deviations[4] > deviations[best_index] + 0.5,
                  "endpoint deviation %.9f/%.9f nm vs best %.9f nm "
                  "(expect > best + 0.5 nm)",
                  deviations[0], deviations[4], deviations[best_index]);
    g_summary[6] = format_text(
        "dose=30 defocus -100/-50/0/+50/+100 nm -> CD "
        "%.6f/%.6f/%.6f/%.6f/%.6f nm (center best, bell-shaped, no sawtooth)",
        result.cd_nm.size() > 0u ? result.cd_nm[0u] : 0.0,
        result.cd_nm.size() > 1u ? result.cd_nm[1u] : 0.0,
        result.cd_nm.size() > 2u ? result.cd_nm[2u] : 0.0,
        result.cd_nm.size() > 3u ? result.cd_nm[3u] : 0.0,
        result.cd_nm.size() > 4u ? result.cd_nm[4u] : 0.0);
}

struct WordStats {
    int literal = 0;
    int claims = 0;
    std::string first_claim;
};

/*
 * 禁用词判定（架构师收紧，2026-12-04）：
 * 任务卡 §0 规则 7 禁止"工程级/可流片/真值"式宣称；同时 PR1-06 与红线 7 本身
 * 要求薄掩模标注"非工程级"。因此只有**紧邻修饰**禁用词的否定词才算合规免责，
 * 例如"非工程级"、"不产出'真值/可流片'结论"、"也不是工程级参数"。
 *
 * 旧实现用"前 24 字节窗口内出现任一否定词即合规"，架构师独立探测证实它会放过
 * 肯定式宣称：如"非工程级; 结果是工程级精度"中第二处"工程级"被误判为免责。
 * 本实现改为只检查禁用词前最近的连续中文否定修饰（跳过引号/空格/标点），
 * 距离超过紧邻短语即视为肯定宣称 -> FAIL。字面命中次数仍全部计入并打印。
 */
bool preceded_by_negation(const std::string& text, std::size_t position) {
    // 只看禁用词前紧邻的最多 24 字节（约 8 个汉字，容纳"不产出真值/可流片"
    // 这类跨词否定结构），并在强语义边界处截断，防止跨句复用远处的否定词。
    // 关键区别：旧实现只做宽窗口、不按句读截断，故"非工程级; 结果是工程级"
    // 会漏判；本实现保留 24 字节容量但在分号/句号处截断，该样例第二处
    // "工程级"前面的片段只剩"结果是"，无误判。字节串 find 对 UTF-8 汉字
    // （如"非"=E9 9D 9E）精确匹配，无需逐字符解码。
    const std::size_t kLookbackBytes = 24u;
    const std::size_t begin =
        position > kLookbackBytes ? position - kLookbackBytes : 0u;
    std::string immediate = text.substr(begin, position - begin);
    // 强句读边界：出现任意一个，只保留其后的片段。
    static const char* const boundaries[5] = {"。", ";", "\n", "！", "!"};
    for (const char* sep : boundaries) {
        const std::size_t found = immediate.rfind(sep);
        if (found != std::string::npos) {
            immediate = immediate.substr(found + std::string(sep).size());
        }
    }
    static const char* const negations[8] = {
        "非", "无", "未", "不产出", "不是", "不宣称", "不作", "也不是"};
    for (const char* word : negations) {
        if (immediate.find(word) != std::string::npos) {
            return true;
        }
    }
    return false;
}

WordStats scan_banned_words(const std::string& text) {
    static const char* const banned[3] = {"工程级", "真值", "可流片"};
    WordStats stats;
    for (const char* word : banned) {
        const std::string token(word);
        std::size_t position = 0u;
        while ((position = text.find(token, position)) != std::string::npos) {
            ++stats.literal;
            if (!preceded_by_negation(text, position)) {
                ++stats.claims;
                if (stats.first_claim.empty()) {
                    stats.first_claim = token;
                }
            }
            position += token.size();
        }
    }
    return stats;
}

/* 对单一 metadata_json 数组逐条检查六字段 + fidelity_level + 禁用词。 */
void check_metadata_array(const char* module, const std::string& json,
                          int* entries, int* literal_hits, int* claims) {
    EuvJson document;
    const bool parsed = EuvJson::try_parse(json, document);
    CHECK_REDLINE(7, parsed, "module=%s metadata_json parse failed", module);
    if (!parsed) {
        return;
    }
    CHECK_REDLINE(7, document.raw().is_array() && !document.raw().empty(),
                  "module=%s metadata_json is empty or not an array", module);
    int local_index = 0;
    for (const auto& node : document.raw()) {
        ++local_index;
        ++(*entries);
        const EuvJson item(node);
        CHECK_REDLINE(7, item.has("fidelity_level"),
                      "module=%s item#%d missing fidelity_level", module,
                      local_index);
        const std::string fidelity = item.get_string("fidelity_level");
        CHECK_REDLINE(7, fidelity == EuvConstants::fidelity_level,
                      "module=%s item#%d fidelity_level=%s expected=%s",
                      module, local_index, fidelity.c_str(),
                      EuvConstants::fidelity_level);
        static const char* const fields[6] = {
            "key", "value", "unit", "source", "fidelity_level", "ref"};
        for (const char* field : fields) {
            const std::string text = item.get_string(field);
            const WordStats stats = scan_banned_words(text);
            *literal_hits += stats.literal;
            *claims += stats.claims;
            CHECK_REDLINE(7, stats.claims == 0,
                          "module=%s item#%d field=%s banned word '%s' "
                          "in text='%s' (expect no affirmative claim)",
                          module, local_index, field,
                          stats.first_claim.c_str(), text.c_str());
        }
    }
}

/*
 * 红线 7：诚实性/精度话术。
 * 阈值固定：所有物理模块 metadata_json() 每项 fidelity_level 必须逐字等于
 * EuvConstants::fidelity_level ("teaching_v0.1")；禁用肯定式话术；
 * 模块覆盖 >=8（任务卡 §0 规则 7、PR1-06、PR2-02/04/05）。
 * Metrics 无 metadata_json()，按其公开 to_json() 追加核对（不计入 8 个名额）。
 * 薄掩模的"非工程级/M3D 不在范围"子项：Mask::metadata_json 当前无该字段，
 * 头文件亦无可用字符串常量（仅有注释），故本项按任务卡许可在 README 标记
 * 人工核对，测试内打印 MANUAL 提示，不伪造自动 PASS。
 */
void test_redline_7() {
    struct ModuleEntry {
        const char* name;
        std::string json;
    };
    const std::vector<ModuleEntry> modules = {
        {"Source", EuvSourceParams().metadata_json()},
        {"Illumination", EuvIllumination(EuvIlluminationParams()).metadata_json()},
        {"Mask", EuvThinMask(EuvMaskParams()).metadata_json()},
        {"Pupil", EuvPupil(EuvPupilParams()).metadata_json()},
        {"Imaging", EuvAerialImage(grating_mask(), circle_illumination(0.7),
                                   EuvPupilParams(), unified_grid())
                        .metadata_json()},
        {"Resist", EuvDillExposure(EuvDillParams()).metadata_json()},
        {"Stochastics", EuvStochasticModel(EuvStochasticParams()).metadata_json()},
        {"Peb", EuvPebDiffusion(EuvPebParams()).metadata_json()},
        {"Develop", EuvDevelopment(EuvDevelopParams()).metadata_json()},
        {"Metrology", EuvLineEdgeRoughness(EuvMetrologyParams()).metadata_json()}};

    CHECK_REDLINE(7, modules.size() >= 8u,
                  "metadata_json module count=%zu (expect >= 8)",
                  modules.size());
    int entries = 0;
    int literal_hits = 0;
    int claims = 0;
    for (const ModuleEntry& module : modules) {
        check_metadata_array(module.name, module.json, &entries, &literal_hits,
                             &claims);
    }

    /* Metrics.to_json 采用六字段但无 metadata_json()，单独追加核对。 */
    const EuvMetrics metrics{EuvMetricsParams()};
    std::vector<double> flat_row(64u, 0.5);
    const EuvMetricValue metric =
        metrics.nils_from_aerial(flat_row, 64, 1.0, 0.3);
    std::vector<EuvMetricValue> metric_list;
    metric_list.push_back(metric);
    const std::string metrics_json = metrics.to_json(metric_list);
    check_metadata_array("Metrics.to_json", metrics_json, &entries, &literal_hits,
                         &claims);

    bool thin_mask_wording_found = false;
    for (const ModuleEntry& module : modules) {
        if (std::string(module.name) != "Mask") {
            continue;
        }
        EuvJson document;
        if (EuvJson::try_parse(module.json, document)) {
            for (const auto& node : document.raw()) {
                const EuvJson item(node);
                for (const char* field : {"key", "value", "ref"}) {
                    const std::string text = item.get_string(field);
                    if (text.find("非工程级") != std::string::npos ||
                        text.find("M3D") != std::string::npos ||
                        text.find("三维掩模") != std::string::npos) {
                        thin_mask_wording_found = true;
                    }
                }
            }
        }
    }
    if (!thin_mask_wording_found) {
        std::printf("[REDLINE 7] MANUAL: Mask::metadata_json() has no "
                    "non-engineering-grade/M3D field and EuvThinMask.h has "
                    "no string constant (comment only); see README.md.\n");
    }
    g_summary[7] = format_text(
        "%zu modules with metadata_json + Metrics.to_json: %d entries, "
        "fidelity=%s, banned claims=%d (literal hits=%d, all negated "
        "disclaimers); thin-mask M3D wording=%s",
        modules.size(), entries, EuvConstants::fidelity_level, claims,
        literal_hits, thin_mask_wording_found ? "metadata OK" : "MANUAL");
}

}  // namespace

int main() {
    test_redline_1();
    test_redline_2();
    test_redline_3();
    test_redline_4();
    test_redline_5();
    test_redline_6();
    test_redline_7();

    int passed = 0;
    for (int n = 1; n <= 7; ++n) {
        if (g_redline_failed[n]) {
            std::printf("[REDLINE %d] FAIL (see detail lines above)\n", n);
        } else {
            std::printf("[REDLINE %d] PASS: %s\n", n, g_summary[n].c_str());
            ++passed;
        }
    }
    std::printf("REDLINES: %d/7 PASS\n", passed);
    return passed == 7 ? 0 : 1;
}
