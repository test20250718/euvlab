/*
 * PR2-07 unit tests: Bossung dose/defocus sweep + DoF/EL extraction.
 * No test framework: CHECK prints the source line and increments a failure
 * counter; main() returns 1 if anything failed. Thresholds are fixed in
 * advance and are not relaxed to make tests pass.
 *
 * 精度话术：教学级 L0 全链扫描与工艺窗口提取，非工程级。
 */

#include "Commands/ProcessWindow.h"
#include "Commands/Sweep.h"

#include "Constants.h"
#include "Illumination.h"
#include "Imaging.h"
#include "Mask.h"
#include "Pupil.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <sstream>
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

/* 与 PR2-06 同构的 1:1 光栅，目标 CD=50 nm。 */
EuvMaskParams grating_mask() {
    EuvMaskParams params;
    params.pitch_nm = 100.0;
    params.cd_nm = 50.0;
    params.grid_width = 64;
    params.grid_height = 64;
    params.absorber_transmission = 0.0;
    return params;
}

EuvIlluminationParams circle_illumination() {
    EuvIlluminationParams params;
    params.shape = EuvIlluminationShape::Circle;
    params.sigma = 0.7;
    params.grid_width = 64;
    params.grid_height = 64;
    return params;
}

EuvImagingParams unified_grid() {
    EuvImagingParams params;
    params.grid_width = 64;
    params.grid_height = 64;
    params.dose_scale = 1.0;
    return params;
}

EuvProcessSweep make_sweep() {
    return EuvProcessSweep(grating_mask(), circle_illumination(),
                           EuvPupilParams(), unified_grid());
}

/* 3x3 教学扫描：3 个剂量 x 3 个离焦，用于尺寸/复现/CSV 测试。 */
EuvSweepGrid small_grid() {
    EuvSweepGrid grid;
    grid.doses_mJ_cm2 = {28.0, 30.0, 32.0};
    grid.defocus_nm = {-50.0, 0.0, 50.0};
    grid.target_cd_nm = 50.0;
    grid.row = 32;
    return grid;
}

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        lines.push_back(line);
    }
    return lines;
}

std::vector<std::string> split_csv(const std::string& line) {
    std::vector<std::string> cells;
    std::istringstream stream(line);
    std::string cell;
    while (std::getline(stream, cell, ',')) {
        cells.push_back(cell);
    }
    return cells;
}

void test_sweep_basics() {
    const EuvProcessSweep sweep = make_sweep();
    const EuvSweepGrid grid = small_grid();
    const EuvSweepResult result = sweep.run(grid);
    const EuvSweepResult repeated = sweep.run(grid);

    CHECK(result.valid);
    CHECK(result.dose_count == 3);
    CHECK(result.defocus_count == 3);
    CHECK(result.cd_nm.size() == static_cast<std::size_t>(3 * 3));
    for (std::size_t i = 0u; i < result.cd_nm.size(); ++i) {
        CHECK(std::isfinite(result.cd_nm[i]));
        CHECK(result.cd_nm[i] >= 0.0);
        CHECK(result.cd_nm[i] == repeated.cd_nm[i]); /* 逐点可复现 */
    }

    std::printf("CD grid (rows=focus -50/0/50, cols=dose 28/30/32):\n");
    for (int fi = 0; fi < result.defocus_count; ++fi) {
        std::printf("  focus %+6.1f nm:", grid.defocus_nm[static_cast<std::size_t>(fi)]);
        for (int di = 0; di < result.dose_count; ++di) {
            std::printf(" %9.4f",
                        result.cd_nm[static_cast<std::size_t>(fi) *
                                         static_cast<std::size_t>(result.dose_count) +
                                     static_cast<std::size_t>(di)]);
        }
        std::printf("\n");
    }
}

/*
 * 红线第 6 条：Bossung 形状合理、无数值伪影。
 * 固定 dose=30，扫描 5 个离焦点；以 |CD-target| 为准，最佳离焦附近最小、
 * 两端增大；相邻离焦点的 CD 变化不得出现大跳变（锯齿/数值伪影）。
 * 阈值固定：相邻离焦点（步长 50 nm）CD 跳变上限 25 nm（半目标 CD），
 * 端点偏差至少为最佳点偏差 + 0.5 nm。
 */
void test_bossung_shape() {
    const EuvProcessSweep sweep = make_sweep();
    EuvSweepGrid grid = small_grid();
    grid.doses_mJ_cm2 = {30.0};
    grid.defocus_nm = {-100.0, -50.0, 0.0, 50.0, 100.0};
    const EuvSweepResult result = sweep.run(grid);

    CHECK(result.valid);
    CHECK(result.cd_nm.size() == grid.defocus_nm.size());
    double best_dev = std::numeric_limits<double>::infinity();
    std::size_t best_index = 0u;
    for (std::size_t i = 0u; i < result.cd_nm.size(); ++i) {
        CHECK(std::isfinite(result.cd_nm[i]));
        CHECK(result.cd_nm[i] > 0.0);
        const double deviation = std::fabs(result.cd_nm[i] - grid.target_cd_nm);
        if (deviation < best_dev) {
            best_dev = deviation;
            best_index = i;
        }
    }
    for (std::size_t i = 1u; i + 1u < result.cd_nm.size(); ++i) {
        const double jump = std::fabs(result.cd_nm[i] - result.cd_nm[i - 1u]);
        CHECK(jump <= 25.0); /* 相邻离焦点不得出现锯齿状突变 */
    }
    CHECK(std::fabs(result.cd_nm.front() - grid.target_cd_nm) >
          best_dev + 0.5);
    CHECK(std::fabs(result.cd_nm.back() - grid.target_cd_nm) >
          best_dev + 0.5);

    std::printf("Bossung (dose=30):");
    for (std::size_t i = 0u; i < result.cd_nm.size(); ++i) {
        std::printf(" %+.0fnm=>%.3f", grid.defocus_nm[i], result.cd_nm[i]);
    }
    std::printf(" | best=%zu dev=%.3f nm\n", best_index, best_dev);
}

/*
 * 合成理想 CD 网格：5x5，中心 3x3 恰为目标 CD，外圈偏差 2*tolerance。
 * 解析预期（外圈 dev=2*tol=10，内圈 dev=0，边界线性插值）：
 *   focus 步长 50 nm -> 左边界 -75、右边界 +75 -> DoF = 150 nm；
 *   dose 步长 3 mJ/cm^2 -> 左边界 25.5、右边界 34.5 -> 中心 30、
 *   宽度 9 -> EL = 9/30*100 = 30%。
 */
void test_process_window_synthetic() {
    EuvSweepGrid grid = small_grid();
    grid.doses_mJ_cm2 = {24.0, 27.0, 30.0, 33.0, 36.0};
    grid.defocus_nm = {-100.0, -50.0, 0.0, 50.0, 100.0};
    const double tolerance = 5.0;

    EuvSweepResult sweep;
    sweep.valid = true;
    sweep.dose_count = 5;
    sweep.defocus_count = 5;
    sweep.cd_nm.assign(25u, 0.0);
    for (int fi = 0; fi < 5; ++fi) {
        for (int di = 0; di < 5; ++di) {
            const bool inside = (fi >= 1 && fi <= 3 && di >= 1 && di <= 3);
            sweep.cd_nm[static_cast<std::size_t>(fi) * 5u +
                        static_cast<std::size_t>(di)] =
                grid.target_cd_nm + (inside ? 0.0 : 2.0 * tolerance);
        }
    }

    const EuvProcessWindowExtractor extractor(grid, tolerance);
    const EuvProcessWindowResult result = extractor.extract(sweep);
    CHECK(result.valid);
    CHECK(near(result.dof_nm, 150.0, 1e-9));
    CHECK(near(result.el_percent, 30.0, 1e-9));
    CHECK(near(result.best_dose, 30.0, 1e-9));
    CHECK(near(result.best_focus, 0.0, 1e-9));
    std::printf("synthetic window: DoF=%.6f nm (analytic 150), "
                "EL=%.6f%% (analytic 30), best=(%.6f,%.6f)\n",
                result.dof_nm, result.el_percent, result.best_dose,
                result.best_focus);
}

void test_process_window_from_sweep() {
    const EuvSweepGrid grid = small_grid();
    const EuvSweepResult sweep = make_sweep().run(grid);
    const EuvProcessWindowExtractor extractor(grid);
    const EuvProcessWindowResult result = extractor.extract(sweep);

    CHECK(std::isfinite(result.dof_nm));
    CHECK(std::isfinite(result.el_percent));
    CHECK(std::isfinite(result.best_dose));
    CHECK(std::isfinite(result.best_focus));
    CHECK(result.dof_nm >= 0.0);
    CHECK(result.el_percent >= 0.0);
    CHECK(result.best_dose >= grid.doses_mJ_cm2.front());
    CHECK(result.best_dose <= grid.doses_mJ_cm2.back());
    CHECK(result.best_focus >= grid.defocus_nm.front());
    CHECK(result.best_focus <= grid.defocus_nm.back());
    std::printf("sweep window: valid=%d DoF=%.4f nm EL=%.4f%% "
                "best_dose=%.4f best_focus=%.4f\n",
                result.valid ? 1 : 0, result.dof_nm, result.el_percent,
                result.best_dose, result.best_focus);
}

void test_csv() {
    const EuvSweepGrid grid = small_grid();
    const EuvSweepResult sweep = make_sweep().run(grid);
    const EuvProcessWindowExtractor extractor(grid);
    const std::string text = extractor.to_csv(sweep);
    const std::vector<std::string> lines = split_lines(text);

    CHECK(lines.size() == 6u); /* 2 注释 + 1 表头 + 3 离焦数据行 */
    CHECK(lines.size() >= 2u && lines[0u].rfind("#", 0u) == 0u);
    CHECK(lines.size() >= 3u && lines[1u].rfind("#", 0u) == 0u);
    CHECK(lines[0u].find(EuvConstants::fidelity_level) != std::string::npos);
    CHECK(lines[1u].find("target_cd_nm=50") != std::string::npos);
    const std::vector<std::string> header = split_csv(lines[2u]);
    CHECK(header.size() == 4u);
    CHECK(header[0u] == "defocus_nm");
    CHECK(header[1u] == "dose_1");
    CHECK(header[3u] == "dose_3");
    for (std::size_t row = 0u; row < 3u; ++row) {
        const std::vector<std::string> cells = split_csv(lines[3u + row]);
        CHECK(cells.size() == 4u);
        for (const std::string& cell : cells) {
            CHECK(std::isfinite(std::stod(cell)));
        }
        CHECK(near(std::stod(cells[0u]),
                   grid.defocus_nm[row], 1e-9));
    }
    const std::size_t preview = text.find("\n-50");
    std::printf("CSV first lines:\n%s\n",
                text.substr(0u, preview == std::string::npos ? 300u
                                                             : preview + 4u)
                    .c_str());
}

void test_invalid_inputs() {
    const EuvProcessSweep sweep = make_sweep();
    EuvSweepGrid empty = small_grid();
    empty.doses_mJ_cm2.clear();
    const EuvSweepResult empty_dose = sweep.run(empty);
    CHECK(!empty_dose.valid);
    CHECK(empty_dose.cd_nm.empty());

    empty.doses_mJ_cm2 = {30.0};
    empty.defocus_nm.clear();
    CHECK(!sweep.run(empty).valid);

    EuvSweepGrid nonfinite = small_grid();
    nonfinite.defocus_nm[0u] = std::numeric_limits<double>::quiet_NaN();
    CHECK(!sweep.run(nonfinite).valid);

    /* 无合格格点：extract valid=false，所有数值字段为 0。 */
    EuvSweepGrid grid = small_grid();
    grid.defocus_nm = {-10.0, 0.0, 10.0};
    EuvSweepResult no_window;
    no_window.valid = true;
    no_window.dose_count = 3;
    no_window.defocus_count = 3;
    no_window.cd_nm.assign(9u, 150.0); /* 全部远超容差 */
    const EuvProcessWindowExtractor extractor(grid, 5.0);
    const EuvProcessWindowResult rejected = extractor.extract(no_window);
    CHECK(!rejected.valid);
    CHECK(rejected.dof_nm == 0.0);
    CHECK(rejected.el_percent == 0.0);
    CHECK(rejected.best_dose == 0.0);
    CHECK(rejected.best_focus == 0.0);

    /* 尺寸不匹配 / 非有限 CD / 非法容差不崩溃。 */
    EuvSweepResult mismatched = no_window;
    mismatched.cd_nm.assign(3u, 50.0);
    CHECK(!extractor.extract(mismatched).valid);
    EuvSweepResult with_nan = no_window;
    with_nan.cd_nm[4u] = std::numeric_limits<double>::quiet_NaN();
    CHECK(!extractor.extract(with_nan).valid);
    const EuvProcessWindowExtractor bad_tolerance(grid, -1.0);
    CHECK(std::isfinite(bad_tolerance.extract(no_window).dof_nm));

    /* 非法参数钳制：空网格的 CSV 仅输出注释与表头，不崩溃。 */
    const std::string csv = extractor.to_csv(empty_dose);
    CHECK(!csv.empty());
    CHECK(csv.find("defocus_nm") != std::string::npos);
    std::printf("invalid inputs: empty/nonfinite grid, no-window, mismatch, "
                "NaN CD all handled\n");
}

}  // namespace

int main() {
    test_sweep_basics();
    test_bossung_shape();
    test_process_window_synthetic();
    test_process_window_from_sweep();
    test_csv();
    test_invalid_inputs();

    if (g_failures != 0) {
        std::printf("test_process_window: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_process_window: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
