/*
 * PR4-04 unit tests: 自研小规模 Levenberg-Marquardt 拟合器。
 * 独立 main + CHECK 风格；不依赖测试框架。
 * 教学级 L0 / 非工程级：只验证已知解析解与明确失败状态。
 */

#include "LmFit.h"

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

bool close_to(double left, double right, double tolerance) {
    return std::fabs(left - right) <= tolerance;
}

bool finite_vector(const std::vector<double>& values) {
    for (double value : values) {
        if (!std::isfinite(value)) {
            return false;
        }
    }
    return true;
}

std::vector<double> sample_x() {
    return {0.0, 1.0, 2.0, 3.0, 4.0};
}

std::vector<double> exact_linear_y(const std::vector<double>& x) {
    std::vector<double> y;
    y.reserve(x.size());
    for (double value : x) {
        y.push_back(2.0 * value + 1.0);
    }
    return y;
}

EuvLmResidualFn make_linear_residual(const std::vector<double>& x,
                                     const std::vector<double>& y) {
    return [&x, &y](const std::vector<double>& params) {
        std::vector<double> residual;
        residual.reserve(x.size());
        for (std::size_t i = 0u; i < x.size(); ++i) {
            residual.push_back(params[0] * x[i] + params[1] - y[i]);
        }
        return residual;
    };
}

EuvLmJacobianFn make_linear_jacobian(const std::vector<double>& x) {
    return [&x](const std::vector<double>& params) {
        (void)params;
        std::vector<std::vector<double>> jacobian;
        jacobian.reserve(x.size());
        for (double value : x) {
            jacobian.push_back({value, 1.0});
        }
        return jacobian;
    };
}

std::vector<double> exact_nonlinear_y(const std::vector<double>& x) {
    std::vector<double> y;
    y.reserve(x.size());
    for (double value : x) {
        y.push_back(3.0 * std::exp(0.5 * value));
    }
    return y;
}

EuvLmResidualFn make_nonlinear_residual(const std::vector<double>& x,
                                        const std::vector<double>& y) {
    return [&x, &y](const std::vector<double>& params) {
        std::vector<double> residual;
        residual.reserve(x.size());
        for (std::size_t i = 0u; i < x.size(); ++i) {
            residual.push_back(params[0] * std::exp(params[1] * x[i]) - y[i]);
        }
        return residual;
    };
}

EuvLmJacobianFn make_nonlinear_jacobian(const std::vector<double>& x) {
    return [&x](const std::vector<double>& params) {
        std::vector<std::vector<double>> jacobian;
        jacobian.reserve(x.size());
        for (double value : x) {
            const double exponential = std::exp(params[1] * value);
            jacobian.push_back({exponential, params[0] * value * exponential});
        }
        return jacobian;
    };
}

void test_linear_known_solution() {
    const std::vector<double> x = sample_x();
    const std::vector<double> y = exact_linear_y(x);
    const EuvLmResult result = euv_lm_fit(
        {0.0, 0.0}, make_linear_residual(x, y), make_linear_jacobian(x),
        EuvLmOptions{}, nullptr, nullptr);

    CHECK(result.status == EuvLmStatus::Ok);
    CHECK(result.params.size() == 2u);
    if (result.params.size() != 2u) {
        return;
    }
    CHECK(close_to(result.params[0], 2.0, 1e-8));
    CHECK(close_to(result.params[1], 1.0, 1e-8));
    CHECK(result.cost < 1e-16);
    CHECK(!result.message.empty());
    CHECK(euv_lm_status_name(result.status) == "ok");
}

// use_analytic=false 走自研中心差分路径；其余与解析雅可比路径共用同一问题。
void test_nonlinear_known_solution(bool use_analytic, double tolerance) {
    const std::vector<double> x = sample_x();
    const std::vector<double> y = exact_nonlinear_y(x);
    const EuvLmJacobianFn jacobian =
        use_analytic ? make_nonlinear_jacobian(x) : EuvLmJacobianFn{};
    const EuvLmResult result = euv_lm_fit(
        {2.0, 0.2}, make_nonlinear_residual(x, y), jacobian,
        EuvLmOptions{}, nullptr, nullptr);

    CHECK(result.status == EuvLmStatus::Ok);
    CHECK(result.params.size() == 2u);
    if (result.params.size() != 2u) {
        return;
    }
    CHECK(close_to(result.params[0], 3.0, tolerance));
    CHECK(close_to(result.params[1], 0.5, tolerance));
    CHECK(result.cost < tolerance);
    CHECK(!result.message.empty());
}

void test_overdetermined_least_squares() {
    const std::vector<double> x = sample_x();
    const std::vector<double> y = {1.0, 2.5, 3.8, 5.1, 6.0};
    double sum_x = 0.0;
    double sum_x2 = 0.0;
    double sum_y = 0.0;
    double sum_xy = 0.0;
    for (std::size_t i = 0u; i < x.size(); ++i) {
        sum_x += x[i];
        sum_x2 += x[i] * x[i];
        sum_y += y[i];
        sum_xy += x[i] * y[i];
    }
    const double count = static_cast<double>(x.size());
    const double denominator = count * sum_x2 - sum_x * sum_x;
    const double expected_a =
        (count * sum_xy - sum_x * sum_y) / denominator;
    const double expected_b = (sum_y - expected_a * sum_x) / count;

    double minimum_cost = 0.0;
    for (std::size_t i = 0u; i < x.size(); ++i) {
        const double residual = expected_a * x[i] + expected_b - y[i];
        minimum_cost += residual * residual;
    }
    minimum_cost *= 0.5;

    const EuvLmResult result = euv_lm_fit(
        {0.0, 0.0}, make_linear_residual(x, y), make_linear_jacobian(x),
        EuvLmOptions{}, nullptr, nullptr);

    CHECK(result.status == EuvLmStatus::Ok);
    CHECK(result.params.size() == 2u);
    if (result.params.size() != 2u) {
        return;
    }
    CHECK(close_to(result.params[0], expected_a, 1e-8));
    CHECK(close_to(result.params[1], expected_b, 1e-8));
    CHECK(close_to(result.cost, minimum_cost, 1e-8));
    CHECK(result.cost <= minimum_cost + 1e-10);
}

void test_bounds() {
    const std::vector<double> x = sample_x();
    std::vector<double> y;
    y.reserve(x.size());
    for (double value : x) {
        y.push_back(5.0 * value + 3.0);  // 真解 (5, 3) 在给定闭区间之外。
    }
    const std::vector<double> lower = {0.0, 0.0};
    const std::vector<double> upper = {1.0, 2.0};
    const EuvLmResult result = euv_lm_fit(
        {0.3, 0.5}, make_linear_residual(x, y), make_linear_jacobian(x),
        EuvLmOptions{}, &lower, &upper);

    CHECK(result.status == EuvLmStatus::Ok ||
          result.status == EuvLmStatus::MaxIterations);
    CHECK(!result.message.empty());
    CHECK(result.params.size() == 2u);
    if (result.params.size() != 2u) {
        return;
    }
    CHECK(finite_vector(result.params));
    for (std::size_t i = 0u; i < result.params.size(); ++i) {
        CHECK(result.params[i] >= lower[i] - 1e-12);
        CHECK(result.params[i] <= upper[i] + 1e-12);
    }
    CHECK(result.params[0] > 0.9);
    CHECK(result.params[1] > 1.9);
}

void test_max_iterations_status() {
    const std::vector<double> x = sample_x();
    const std::vector<double> y = exact_nonlinear_y(x);
    EuvLmOptions options;
    options.max_iterations = 1;
    const EuvLmResult result = euv_lm_fit(
        {2.0, 0.2}, make_nonlinear_residual(x, y), make_nonlinear_jacobian(x),
        options, nullptr, nullptr);

    CHECK(result.status == EuvLmStatus::MaxIterations);
    CHECK(result.iterations == 1);
    CHECK(!result.message.empty());
    CHECK(finite_vector(result.params));
    CHECK(euv_lm_status_name(result.status) == "max_iterations");
}

void test_diverged_and_degenerate() {
    const EuvLmOptions options;

    const EuvLmResidualFn nan_residual =
        [](const std::vector<double>& params) {
            (void)params;
            return std::vector<double>{
                std::numeric_limits<double>::quiet_NaN()};
        };
    const EuvLmJacobianFn one_jacobian =
        [](const std::vector<double>& params) {
            (void)params;
            return std::vector<std::vector<double>>{{1.0}};
        };
    const EuvLmResult diverged = euv_lm_fit(
        {0.0}, nan_residual, one_jacobian, options, nullptr, nullptr);
    CHECK(diverged.status == EuvLmStatus::Diverged);
    CHECK(diverged.message.find("non-finite") != std::string::npos);
    CHECK(finite_vector(diverged.params));
    CHECK(euv_lm_status_name(diverged.status) == "diverged");

    const EuvLmResidualFn constant_residual =
        [](const std::vector<double>& params) {
            (void)params;
            return std::vector<double>{1.0, -2.0};
        };
    const EuvLmJacobianFn zero_jacobian =
        [](const std::vector<double>& params) {
            (void)params;
            return std::vector<std::vector<double>>{{0.0}, {0.0}};
        };
    const EuvLmResult degenerate = euv_lm_fit(
        {0.0}, constant_residual, zero_jacobian, options, nullptr, nullptr);
    CHECK(degenerate.status == EuvLmStatus::Degenerate ||
          degenerate.status == EuvLmStatus::MaxIterations);
    CHECK(degenerate.message.find("cannot improve") != std::string::npos);
    CHECK(finite_vector(degenerate.params));
    CHECK(euv_lm_status_name(degenerate.status) == "degenerate" ||
          euv_lm_status_name(degenerate.status) == "max_iterations");
}

void test_invalid_input_and_status_names() {
    const EuvLmOptions options;
    const EuvLmResidualFn valid_residual =
        [](const std::vector<double>& params) {
            (void)params;
            return std::vector<double>{1.0};
        };
    const EuvLmJacobianFn valid_jacobian =
        [](const std::vector<double>& params) {
            (void)params;
            return std::vector<std::vector<double>>{{1.0}};
        };

    const EuvLmResult empty_residual_fn = euv_lm_fit(
        {0.0}, EuvLmResidualFn{}, EuvLmJacobianFn{}, options, nullptr, nullptr);
    CHECK(empty_residual_fn.status == EuvLmStatus::InvalidInput);
    CHECK(!empty_residual_fn.message.empty());

    const std::vector<double> bad_lower = {0.0, 0.0};
    const EuvLmResult bad_bounds = euv_lm_fit(
        {0.0}, valid_residual, valid_jacobian, options, &bad_lower, nullptr);
    CHECK(bad_bounds.status == EuvLmStatus::InvalidInput);
    CHECK(!bad_bounds.message.empty());

    const std::vector<double> bad_initial = {
        std::numeric_limits<double>::quiet_NaN()};
    const EuvLmResult bad_start = euv_lm_fit(
        bad_initial, valid_residual, valid_jacobian, options, nullptr, nullptr);
    CHECK(bad_start.status == EuvLmStatus::InvalidInput);
    CHECK(!bad_start.message.empty());

    CHECK(euv_lm_status_name(EuvLmStatus::Ok) == "ok");
    CHECK(euv_lm_status_name(EuvLmStatus::MaxIterations) == "max_iterations");
    CHECK(euv_lm_status_name(EuvLmStatus::Degenerate) == "degenerate");
    CHECK(euv_lm_status_name(EuvLmStatus::Diverged) == "diverged");
    CHECK(euv_lm_status_name(EuvLmStatus::InvalidInput) == "invalid_input");
}

}  // namespace

int main() {
    test_linear_known_solution();
    test_nonlinear_known_solution(true, 1e-6);
    test_nonlinear_known_solution(false, 1e-5);
    test_overdetermined_least_squares();
    test_bounds();
    test_max_iterations_status();
    test_diverged_and_degenerate();
    test_invalid_input_and_status_names();

    if (g_failures != 0) {
        std::printf("test_lm_fit: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_lm_fit: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
