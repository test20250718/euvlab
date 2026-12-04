/*
 * PR4-05 unit tests: 自研 bootstrap 不确定带。
 * 独立 main + CHECK 风格；不依赖测试框架。
 * 教学级 L0 / 非工程级：验证固定种子逐位复现、样本数增加带宽收窄与失败路径。
 */

#include "Uncertainty.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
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

bool bitwise_equal(double left, double right) {
    return std::memcmp(&left, &right, sizeof(double)) == 0;
}

bool bitwise_equal_vector(const std::vector<double>& left,
                          const std::vector<double>& right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < left.size(); ++i) {
        if (!bitwise_equal(left[i], right[i])) {
            return false;
        }
    }
    return true;
}

bool bitwise_equal_interval(const EuvInterval& left,
                            const EuvInterval& right) {
    return bitwise_equal(left.low, right.low) &&
           bitwise_equal(left.high, right.high);
}

bool bitwise_equal_intervals(const std::vector<EuvInterval>& left,
                             const std::vector<EuvInterval>& right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < left.size(); ++i) {
        if (!bitwise_equal_interval(left[i], right[i])) {
            return false;
        }
    }
    return true;
}

bool same_uncertainty_result(const EuvUncertaintyResult& left,
                             const EuvUncertaintyResult& right) {
    return left.valid == right.valid &&
           left.successful_replicates == right.successful_replicates &&
           bitwise_equal_intervals(left.parameter_intervals,
                                   right.parameter_intervals) &&
           bitwise_equal_intervals(left.prediction_intervals,
                                   right.prediction_intervals) &&
           bitwise_equal_vector(left.parameter_stddev,
                                right.parameter_stddev) &&
           bitwise_equal_vector(left.prediction_point, right.prediction_point);
}

bool any_bitwise_difference(const EuvUncertaintyResult& left,
                            const EuvUncertaintyResult& right) {
    if (left.parameter_intervals.size() != right.parameter_intervals.size() ||
        left.prediction_intervals.size() != right.prediction_intervals.size() ||
        left.parameter_stddev.size() != right.parameter_stddev.size()) {
        return true;
    }
    for (std::size_t i = 0u; i < left.parameter_intervals.size(); ++i) {
        if (!bitwise_equal_interval(left.parameter_intervals[i],
                                    right.parameter_intervals[i])) {
            return true;
        }
    }
    for (std::size_t i = 0u; i < left.prediction_intervals.size(); ++i) {
        if (!bitwise_equal_interval(left.prediction_intervals[i],
                                    right.prediction_intervals[i])) {
            return true;
        }
    }
    for (std::size_t i = 0u; i < left.parameter_stddev.size(); ++i) {
        if (!bitwise_equal(left.parameter_stddev[i],
                           right.parameter_stddev[i])) {
            return true;
        }
    }
    return false;
}

bool intervals_finite(const std::vector<EuvInterval>& intervals) {
    for (const EuvInterval& interval : intervals) {
        if (!std::isfinite(interval.low) || !std::isfinite(interval.high) ||
            interval.low > interval.high) {
            return false;
        }
    }
    return true;
}

void check_invalid(const EuvUncertaintyResult& result) {
    CHECK(!result.valid);
    CHECK(!result.message.empty());
    CHECK(intervals_finite(result.parameter_intervals));
    CHECK(intervals_finite(result.prediction_intervals));
}

/* 测试数据自带的确定性噪声，只用 seed 与索引，不依赖系统随机源。 */
double unit_noise(std::uint32_t seed, std::size_t index) {
    std::uint32_t hash = seed ^ (static_cast<std::uint32_t>(index) * 2654435761u);
    hash ^= hash >> 16;
    hash *= 0x7feb352du;
    hash ^= hash >> 15;
    hash *= 0x846ca68bu;
    hash ^= hash >> 16;
    return static_cast<double>(hash >> 8) * (1.0 / 16777216.0);
}

EuvMeasurementPoint make_point(double dose, double cd) {
    EuvMeasurementPoint point;
    point.dose_mJ_cm2 = dose;
    point.defocus_nm = 0.0;
    point.cd_nm = cd;
    point.cd_sigma_nm = 0.2;
    point.sample_count = 64;
    point.source = "synthetic";
    return point;
}

/* 两组样本共用同一底层真值 a=2, b=1，只是密度不同。 */
std::vector<EuvMeasurementPoint> make_linear_points(std::size_t count,
                                                    std::uint32_t noise_seed) {
    std::vector<EuvMeasurementPoint> points;
    points.reserve(count);
    const double true_slope = 2.0;
    const double true_intercept = 1.0;
    const double noise_amplitude = 0.6;
    for (std::size_t i = 0u; i < count; ++i) {
        const double dose = static_cast<double>(i);
        const double noise =
            noise_amplitude *
            (2.0 * unit_noise(noise_seed, i) - 1.0);
        points.push_back(make_point(dose, true_slope * dose + true_intercept + noise));
    }
    return points;
}

/* 解析线性回归：返回 {slope, intercept}，退化时写 error 并返回空向量。 */
std::vector<double> fit_linear(const std::vector<EuvMeasurementPoint>& points,
                               std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    const double count = static_cast<double>(points.size());
    double sum_x = 0.0;
    double sum_y = 0.0;
    double sum_xx = 0.0;
    double sum_xy = 0.0;
    for (const EuvMeasurementPoint& point : points) {
        const double x = point.dose_mJ_cm2;
        const double y = point.cd_nm;
        sum_x += x;
        sum_y += y;
        sum_xx += x * x;
        sum_xy += x * y;
    }
    const double denominator = count * sum_xx - sum_x * sum_x;
    if (!(denominator > 0.0) || !std::isfinite(denominator)) {
        if (error != nullptr) {
            *error = "degenerate linear regression";
        }
        return std::vector<double>();
    }
    const double slope = (count * sum_xy - sum_x * sum_y) / denominator;
    const double intercept = (sum_y - slope * sum_x) / count;
    if (!std::isfinite(slope) || !std::isfinite(intercept)) {
        if (error != nullptr) {
            *error = "non-finite linear regression result";
        }
        return std::vector<double>();
    }
    return std::vector<double>{slope, intercept};
}

std::vector<double> prediction_grid() {
    return std::vector<double>{1.0, 5.0, 9.0};
}

std::vector<double> predict_linear(const std::vector<double>& params,
                                   std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    if (params.size() != 2u) {
        if (error != nullptr) {
            *error = "expected 2 parameters";
        }
        return std::vector<double>();
    }
    const std::vector<double> grid = prediction_grid();
    std::vector<double> output;
    output.reserve(grid.size());
    for (double dose : grid) {
        output.push_back(params[0] * dose + params[1]);
    }
    return output;
}

double interval_width(const EuvInterval& interval) {
    return interval.high - interval.low;
}

void test_fixed_seed_reproducible() {
    const std::vector<EuvMeasurementPoint> points =
        make_linear_points(12u, 101u);
    std::string fit_error;
    const std::vector<double> estimate = fit_linear(points, &fit_error);
    CHECK(fit_error.empty());
    CHECK(estimate.size() == 2u);

    EuvBootstrapOptions options;
    options.seed = 777u;
    options.replicates = 200;
    options.alpha = 0.05;
    const EuvFitOnceFn fit = &fit_linear;
    const EuvPredictFn predict = &predict_linear;

    const EuvUncertaintyResult first =
        euv_bootstrap_uncertainty(points, estimate, fit, predict, options);
    const EuvUncertaintyResult second =
        euv_bootstrap_uncertainty(points, estimate, fit, predict, options);
    CHECK(first.valid);
    CHECK(second.valid);
    CHECK(first.successful_replicates == options.replicates);
    CHECK(same_uncertainty_result(first, second));

    EuvBootstrapOptions changed_seed = options;
    changed_seed.seed = options.seed + 1u;
    const EuvUncertaintyResult third = euv_bootstrap_uncertainty(
        points, estimate, fit, predict, changed_seed);
    CHECK(third.valid);
    CHECK(any_bitwise_difference(first, third));
}

void test_width_shrinks_with_sample_size() {
    const std::uint32_t noise_seed = 20261204u;
    const std::vector<EuvMeasurementPoint> points20 =
        make_linear_points(20u, noise_seed);
    const std::vector<EuvMeasurementPoint> points200 =
        make_linear_points(200u, noise_seed);

    std::string error20;
    std::string error200;
    const std::vector<double> estimate20 = fit_linear(points20, &error20);
    const std::vector<double> estimate200 = fit_linear(points200, &error200);
    CHECK(error20.empty());
    CHECK(error200.empty());

    EuvBootstrapOptions options;
    options.seed = 4242u;
    options.replicates = 400;
    options.alpha = 0.05;
    const EuvFitOnceFn fit = &fit_linear;
    const EuvPredictFn predict = &predict_linear;

    const EuvUncertaintyResult narrow = euv_bootstrap_uncertainty(
        points200, estimate200, fit, predict, options);
    const EuvUncertaintyResult wide = euv_bootstrap_uncertainty(
        points20, estimate20, fit, predict, options);
    CHECK(narrow.valid);
    CHECK(wide.valid);
    CHECK(narrow.parameter_intervals.size() == 2u);
    CHECK(wide.parameter_intervals.size() == 2u);
    CHECK(narrow.prediction_intervals.size() == 3u);
    CHECK(wide.prediction_intervals.size() == 3u);
    if (narrow.parameter_intervals.size() != 2u ||
        wide.parameter_intervals.size() != 2u ||
        narrow.prediction_intervals.size() != 3u ||
        wide.prediction_intervals.size() != 3u) {
        return;
    }

    const double slope_wide = interval_width(wide.parameter_intervals[0]);
    const double slope_narrow = interval_width(narrow.parameter_intervals[0]);
    const double prediction_wide =
        interval_width(wide.prediction_intervals[1]);
    const double prediction_narrow =
        interval_width(narrow.prediction_intervals[1]);
    std::printf("  width: slope n=20=%.6f n=200=%.6f; "
                "prediction[1] n=20=%.6f n=200=%.6f\n",
                slope_wide, slope_narrow, prediction_wide, prediction_narrow);
    CHECK(slope_wide > 0.0);
    CHECK(prediction_wide > 0.0);
    CHECK(slope_narrow < slope_wide * 0.8);
    CHECK(prediction_narrow < prediction_wide * 0.8);
}

void test_invalid_paths() {
    const std::vector<EuvMeasurementPoint> points =
        make_linear_points(12u, 7u);
    const std::vector<double> estimate = fit_linear(points, nullptr);
    const EuvFitOnceFn fit = &fit_linear;
    const EuvPredictFn predict = &predict_linear;
    EuvBootstrapOptions options;
    options.replicates = 50;

    check_invalid(euv_bootstrap_uncertainty(
        std::vector<EuvMeasurementPoint>(), estimate, fit, predict, options));

    EuvBootstrapOptions one_replicate = options;
    one_replicate.replicates = 1;
    check_invalid(euv_bootstrap_uncertainty(
        points, estimate, fit, predict, one_replicate));

    EuvBootstrapOptions alpha_zero = options;
    alpha_zero.alpha = 0.0;
    check_invalid(euv_bootstrap_uncertainty(
        points, estimate, fit, predict, alpha_zero));
    EuvBootstrapOptions alpha_one = options;
    alpha_one.alpha = 1.0;
    check_invalid(euv_bootstrap_uncertainty(
        points, estimate, fit, predict, alpha_one));

    check_invalid(euv_bootstrap_uncertainty(
        points, estimate, EuvFitOnceFn(), predict, options));
    check_invalid(euv_bootstrap_uncertainty(
        points, estimate, fit, EuvPredictFn(), options));
    check_invalid(euv_bootstrap_uncertainty(
        points, std::vector<double>(), fit, predict, options));

    const std::vector<double> nan_estimate = {
        std::numeric_limits<double>::quiet_NaN(), 1.0};
    check_invalid(euv_bootstrap_uncertainty(
        points, nan_estimate, fit, predict, options));

    const EuvFitOnceFn nan_fit =
        [](const std::vector<EuvMeasurementPoint>& sample,
           std::string* error) -> std::vector<double> {
        (void)sample;
        if (error != nullptr) {
            error->clear();
        }
        return std::vector<double>{
            std::numeric_limits<double>::quiet_NaN(),
            std::numeric_limits<double>::quiet_NaN()};
    };
    const EuvUncertaintyResult nan_result = euv_bootstrap_uncertainty(
        points, estimate, nan_fit, predict, options);
    check_invalid(nan_result);
    CHECK(nan_result.parameter_intervals.empty());
    CHECK(nan_result.prediction_intervals.empty());

    const EuvFitOnceFn wrong_length_fit =
        [](const std::vector<EuvMeasurementPoint>& sample,
           std::string* error) -> std::vector<double> {
        (void)sample;
        if (error != nullptr) {
            error->clear();
        }
        return std::vector<double>{1.0};
    };
    check_invalid(euv_bootstrap_uncertainty(
        points, estimate, wrong_length_fit, predict, options));

    /* 首次调用是 point_estimate 预测（长度正确），后续 bootstrap 故意错长。 */
    int predict_calls = 0;
    const EuvPredictFn wrong_length_predict =
        [predict_calls](const std::vector<double>& params,
                        std::string* error) mutable -> std::vector<double> {
        ++predict_calls;
        if (error != nullptr) {
            error->clear();
        }
        if (predict_calls == 1) {
            return predict_linear(params, error);
        }
        return std::vector<double>{params[0]};
    };
    const EuvUncertaintyResult wrong_predict_result = euv_bootstrap_uncertainty(
        points, estimate, fit, wrong_length_predict, options);
    check_invalid(wrong_predict_result);
    CHECK(wrong_predict_result.message.find("insufficient") != std::string::npos);

    /* 只有一次 replicate 同时完成 fit 与 predict，也必须判为不足。 */
    int fit_calls = 0;
    const EuvFitOnceFn one_fit =
        [fit_calls](const std::vector<EuvMeasurementPoint>& sample,
                    std::string* error) mutable -> std::vector<double> {
        ++fit_calls;
        if (fit_calls > 1) {
            if (error != nullptr) {
                *error = "forced failure";
            }
            return std::vector<double>();
        }
        return fit_linear(sample, error);
    };
    const EuvUncertaintyResult insufficient = euv_bootstrap_uncertainty(
        points, estimate, one_fit, predict, options);
    check_invalid(insufficient);
    CHECK(insufficient.successful_replicates < 2);
    CHECK(insufficient.message.find("insufficient") != std::string::npos);

    /* 零散失败只跳过对应 replicate，不应毁掉整次分析。 */
    int flaky_fit_calls = 0;
    int flaky_predict_calls = 0;
    const EuvFitOnceFn flaky_fit =
        [flaky_fit_calls](const std::vector<EuvMeasurementPoint>& sample,
                          std::string* error) mutable -> std::vector<double> {
        ++flaky_fit_calls;
        if (flaky_fit_calls % 7 == 0) {
            if (error != nullptr) {
                *error = "flaky fit failure";
            }
            return std::vector<double>();
        }
        return fit_linear(sample, error);
    };
    const EuvPredictFn flaky_predict =
        [flaky_predict_calls](const std::vector<double>& params,
                              std::string* error) mutable -> std::vector<double> {
        ++flaky_predict_calls;
        if (flaky_predict_calls % 11 == 0) {
            if (error != nullptr) {
                *error = "flaky predict failure";
            }
            return std::vector<double>();
        }
        return predict_linear(params, error);
    };
    EuvBootstrapOptions flaky_options = options;
    flaky_options.replicates = 64;
    const EuvUncertaintyResult flaky = euv_bootstrap_uncertainty(
        points, estimate, flaky_fit, flaky_predict, flaky_options);
    CHECK(flaky.valid);
    CHECK(flaky.successful_replicates >= 2);
    CHECK(flaky.successful_replicates < flaky_options.replicates);
    CHECK(!flaky.message.empty());
    CHECK(flaky.message.find("skip") != std::string::npos);
    CHECK(flaky.parameter_intervals.size() == estimate.size());
    CHECK(flaky.prediction_intervals.size() == flaky.prediction_point.size());
    CHECK(intervals_finite(flaky.parameter_intervals));
    CHECK(intervals_finite(flaky.prediction_intervals));
}

}  // namespace

int main() {
    test_fixed_seed_reproducible();
    test_width_shrinks_with_sample_size();
    test_invalid_paths();

    if (g_failures != 0) {
        std::printf("test_uncertainty: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_uncertainty: all checks passed (teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
