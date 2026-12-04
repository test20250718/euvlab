/*
 * PR4-08 合成数据回归：自研前向模型生成数据 -> 自研 LM 拟合还原四个参数。
 *
 * 教学级 L0 / 非工程级。四个参数与 PR4-03 注册表一致：
 *   [0] source.dose            剂量轴比例因子的基准值（见下方说明）
 *   [1] resist.dill.c          Dill C 酸生成效率教学占位
 *   [2] resist.peb.diffusion_nm PEB 扩散长度
 *   [3] resist.develop.threshold 归一化显影阈值
 *
 * 为什么 source.dose 是比例因子：fit_compare 的剂量轴来自量测 CSV，配置里的
 * source.dose 在 dose/defocus sweep 中被每个格点的实际剂量覆盖，因此它本身
 * 对扫描输出没有灵敏度。本测试把它显式解释为“剂量轴比例因子”，即
 * effective_dose = measurement.dose * (source.dose / kReferenceDose)。
 * 这只是本回归测试的前向模型约定，不修改 simulate 的语义，也不声称工程级标定。
 *
 * 其余三个参数走真实 EuvProcessSweep 曝光/PEB/显影/CD 链；不使用随机数库，
 * 噪声由固定 LCG 生成，固定种子逐位可复现。
 */

#include "LmFit.h"
#include "MeasurementCsv.h"
#include "Commands/Sweep.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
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

constexpr double kReferenceDose = 30.0;

double kTruth[] = {30.0, 0.5, 5.0, 0.7};
double kInitial[] = {28.0, 0.45, 7.0, 0.68};
double kLower[] = {1.0, 0.01, 0.0, 0.1};
double kUpper[] = {100.0, 2.0, 30.0, 0.95};

struct EuvSyntheticForward {
    EuvMaskParams mask;
    EuvIlluminationParams illumination;
    EuvPupilParams pupil;
    EuvImagingParams imaging;
    EuvSweepPhysicsParams physics;
    int row = 16;
    double target_cd_nm = 50.0;

    EuvSyntheticForward() {
        // 32x32 是教学回归的采样网格；生成与拟合使用同一网格，避免离散差异。
        mask.pitch_nm = 100.0;
        mask.cd_nm = 50.0;
        mask.grid_width = 32;
        mask.grid_height = 32;
        illumination.shape = EuvIlluminationShape::Circle;
        illumination.sigma = 0.3;
        illumination.grid_width = 32;
        illumination.grid_height = 32;
        pupil.na = 0.33;
        pupil.defocus_nm = 0.0;
        pupil.grid_width = 32;
        pupil.grid_height = 32;
        imaging.grid_width = 32;
        imaging.grid_height = 32;
        imaging.dose_scale = 1.0;
        physics.dill.A = 0.001;
        physics.dill.B = 0.05;
        physics.dill.C = kTruth[1];
        physics.dill.thickness_nm = 30.0;
        physics.peb.diffusion_nm = kTruth[2];
        physics.peb.reaction_rate = 0.02;
        physics.peb.dt = 1.0;
        physics.develop.threshold = kTruth[3];
        physics.develop.mack_n = 4.0;
        physics.develop.mack_m = 0.0;
        physics.develop.develop_time = 30.0;
        physics.resist_threshold = kTruth[3];
        physics.exposure_depth_nm = 0.0;
    }

    double predict_one(const std::vector<double>& params, double dose,
                       double defocus_nm) const {
        if (params.size() != 4u || !std::isfinite(params[0]) ||
            !(params[0] > 0.0) || !std::isfinite(dose) || !(dose > 0.0) ||
            !std::isfinite(defocus_nm)) {
            return std::numeric_limits<double>::quiet_NaN();
        }

        EuvSweepPhysicsParams local = physics;
        local.dill.C = params[1];
        local.peb.diffusion_nm = params[2];
        local.develop.threshold = params[3];
        local.resist_threshold = params[3];

        EuvPupilParams local_pupil = pupil;
        local_pupil.defocus_nm = defocus_nm;

        EuvSweepGrid grid;
        grid.doses_mJ_cm2.assign(1, dose * (params[0] / kReferenceDose));
        grid.defocus_nm.assign(1, defocus_nm);
        grid.target_cd_nm = target_cd_nm;
        grid.row = row;

        const EuvProcessSweep sweep(mask, illumination, local_pupil, imaging,
                                    local);
        const EuvSweepResult result = sweep.run(grid);
        if (!result.valid || result.cd_nm.size() != 1u) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        return result.cd_nm[0];
    }
};

struct EuvLcg {
    std::uint32_t state = 12345u;

    double next() {
        state = state * 1664525u + 1013904223u;
        return static_cast<double>(state) /
               static_cast<double>(std::numeric_limits<std::uint32_t>::max());
    }
};

std::vector<EuvMeasurementPoint> make_measurements(
    const EuvSyntheticForward& forward, const std::vector<double>& truth) {
    const double defocus_groups[] = {-40.0, 40.0};
    // 低剂量近似线性、高剂量趋于饱和：宽剂量覆盖用于拆开剂量比例与 Dill C 的相关性。
    const double doses[] = {12.0, 20.0, 30.0, 42.0, 58.0};
    const double kNoiseNm = 0.12;
    EuvLcg rng;

    std::vector<EuvMeasurementPoint> points;
    for (double defocus : defocus_groups) {
        for (double dose : doses) {
            const double cd = forward.predict_one(truth, dose, defocus);
            CHECK(std::isfinite(cd));
            CHECK(cd > 0.0);

            EuvMeasurementPoint point;
            point.dose_mJ_cm2 = dose;
            point.defocus_nm = defocus;
            point.cd_nm = cd + (rng.next() - 0.5) * 2.0 * kNoiseNm;
            point.cd_sigma_nm = 0.25;
            point.sample_count = 10;
            point.source = "synthetic_regression";
            points.push_back(point);
        }
    }
    return points;
}

EuvLmResidualFn make_residual(
    const EuvSyntheticForward& forward,
    const std::vector<EuvMeasurementPoint>& points) {
    return [&forward, &points](const std::vector<double>& params) {
        std::vector<double> residual;
        residual.reserve(points.size());
        for (const EuvMeasurementPoint& point : points) {
            const double predicted =
                forward.predict_one(params, point.dose_mJ_cm2,
                                    point.defocus_nm);
            if (!std::isfinite(predicted) || !(point.cd_sigma_nm > 0.0)) {
                residual.push_back(1e6);
                continue;
            }
            residual.push_back((predicted - point.cd_nm) /
                               point.cd_sigma_nm);
        }
        return residual;
    };
}

std::vector<double> to_physical(const std::vector<double>& unit,
                                const std::vector<double>& lower,
                                const std::vector<double>& upper) {
    std::vector<double> out(unit.size());
    for (std::size_t i = 0u; i < unit.size(); ++i) {
        out[i] = lower[i] + unit[i] * (upper[i] - lower[i]);
    }
    return out;
}

std::vector<double> to_unit(const std::vector<double>& physical,
                            const std::vector<double>& lower,
                            const std::vector<double>& upper) {
    std::vector<double> out(physical.size());
    for (std::size_t i = 0u; i < physical.size(); ++i) {
        out[i] = (physical[i] - lower[i]) / (upper[i] - lower[i]);
    }
    return out;
}

/*
 * 在 [0,1] 归一化坐标里求导：原始坐标下剂量范围 99、阈值范围 0.85，
 * 法方程条件数很差；归一化后四个参数同尺度。步长 1e-3 也大于物理模型
 * 的离散噪声，避免 1e-6 级差分被亚像素 CD 提取的量化台阶主导。
 */
EuvLmJacobianFn make_unit_jacobian(
    const EuvLmResidualFn& residual_unit) {
    return [residual_unit](const std::vector<double>& unit) {
        constexpr double kStep = 1e-3;
        const std::size_t n = unit.size();
        const std::vector<double> base = residual_unit(unit);
        std::vector<std::vector<double>> jacobian(
            base.size(), std::vector<double>(n, 0.0));
        for (std::size_t j = 0u; j < n; ++j) {
            std::vector<double> up = unit;
            std::vector<double> down = unit;
            up[j] = std::min(1.0, up[j] + kStep);
            down[j] = std::max(0.0, down[j] - kStep);
            const double denominator = up[j] - down[j];
            if (!(denominator > 0.0)) {
                continue;
            }
            const std::vector<double> ru = residual_unit(up);
            const std::vector<double> rd = residual_unit(down);
            if (ru.size() != base.size() || rd.size() != base.size()) {
                continue;
            }
            for (std::size_t i = 0u; i < base.size(); ++i) {
                jacobian[i][j] = (ru[i] - rd[i]) / denominator;
            }
        }
        return jacobian;
    };
}

bool close_enough(const std::vector<double>& actual,
                  const std::vector<double>& expected,
                  const std::vector<double>& tolerance) {
    if (actual.size() != expected.size() ||
        actual.size() != tolerance.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < actual.size(); ++i) {
        if (!std::isfinite(actual[i]) ||
            std::fabs(actual[i] - expected[i]) > tolerance[i]) {
            return false;
        }
    }
    return true;
}

void test_full_four_parameter_recovery() {
    const EuvSyntheticForward forward;
    const std::vector<double> truth(kTruth, kTruth + 4);
    const std::vector<double> initial(kInitial, kInitial + 4);
    const std::vector<double> lower(kLower, kLower + 4);
    const std::vector<double> upper(kUpper, kUpper + 4);

    const std::vector<EuvMeasurementPoint> points =
        make_measurements(forward, truth);
    CHECK(points.size() == 10u);

    EuvLmOptions options;
    options.max_iterations = 80;

    const EuvLmResidualFn residual_physical =
        make_residual(forward, points);
    const EuvLmResidualFn residual_unit =
        [&residual_physical, &lower, &upper](const std::vector<double>& unit) {
            return residual_physical(to_physical(unit, lower, upper));
        };
    const std::vector<double> unit_lower(4u, 0.0);
    const std::vector<double> unit_upper(4u, 1.0);

    const auto cost_of = [](const std::vector<double>& residual) {
        double sum = 0.0;
        for (double value : residual) {
            sum += value * value;
        }
        return 0.5 * sum;
    };
    std::printf("  cost at truth=%.6e initial=%.6e\n",
                cost_of(residual_physical(truth)),
                cost_of(residual_physical(initial)));

    const EuvLmResult unit_fit = euv_lm_fit(
        to_unit(initial, lower, upper), residual_unit,
        make_unit_jacobian(residual_unit), options, &unit_lower, &unit_upper);

    std::printf("synthetic fit status=%s iterations=%d cost=%.6e\n",
                euv_lm_status_name(unit_fit.status).c_str(),
                unit_fit.iterations, unit_fit.cost);
    std::printf("  truth      = %.6f %.6f %.6f %.6f\n", truth[0], truth[1],
                truth[2], truth[3]);

    CHECK(unit_fit.status == EuvLmStatus::Ok ||
          unit_fit.status == EuvLmStatus::MaxIterations);
    CHECK(unit_fit.params.size() == 4u);
    if (unit_fit.params.size() != 4u) {
        return;
    }

    const std::vector<double> recovered =
        to_physical(unit_fit.params, lower, upper);
    std::printf("  recovered  = %.6f %.6f %.6f %.6f\n", recovered[0],
                recovered[1], recovered[2], recovered[3]);

    // 容差为预先设定的教学量级，不按拟合结果反推放宽。
    const std::vector<double> tolerance = {0.6, 0.05, 0.8, 0.02};
    CHECK(close_enough(recovered, truth, tolerance));
    CHECK(unit_fit.cost < 1.0);
}

void test_fixed_seed_is_reproducible() {
    const EuvSyntheticForward forward;
    const std::vector<double> truth(kTruth, kTruth + 4);
    const std::vector<EuvMeasurementPoint> first =
        make_measurements(forward, truth);
    const std::vector<EuvMeasurementPoint> second =
        make_measurements(forward, truth);
    CHECK(first.size() == second.size());
    for (std::size_t i = 0u; i < first.size(); ++i) {
        CHECK(first[i].cd_nm == second[i].cd_nm);
    }
}

}  // namespace

int main() {
    test_full_four_parameter_recovery();
    test_fixed_seed_is_reproducible();

    if (g_failures != 0) {
        std::printf("test_synthetic_regression: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_synthetic_regression: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
