/*
 * PR4-04 自研小规模 Levenberg-Marquardt 拟合器。
 *
 * 完全按数学原理自行实现：中心差分、阻尼法方程、部分主元高斯消元。
 * 不 fork / 移植 / 逐行翻译任何开源优化库，也不复制项目内其他模块的代码。
 * 教学级 L0 / 非工程级；仅用于小规模已知解拟合验证。
 */

#include "LmFit.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr double kLambdaCap = 1.0e12;
constexpr double kDiagFloor = 1.0e-12;
constexpr double kPivotRelTol = 1.0e-15;

bool all_finite(const std::vector<double>& values) {
    for (double value : values) {
        if (!std::isfinite(value)) {
            return false;
        }
    }
    return true;
}

double norm_inf(const std::vector<double>& values) {
    double result = 0.0;
    for (double value : values) {
        result = std::max(result, std::fabs(value));
    }
    return result;
}

std::string format_double(double value) {
    std::ostringstream stream;
    stream.precision(17);
    stream << value;
    return stream.str();
}

bool validate_options(const EuvLmOptions& options, std::string& error) {
    if (options.max_iterations <= 0) {
        error = "max_iterations must be positive";
        return false;
    }
    if (!std::isfinite(options.initial_lambda) || options.initial_lambda <= 0.0) {
        error = "initial_lambda must be finite and positive";
        return false;
    }
    if (!std::isfinite(options.lambda_up) || options.lambda_up <= 1.0) {
        error = "lambda_up must be finite and greater than 1";
        return false;
    }
    if (!std::isfinite(options.lambda_down) || options.lambda_down <= 0.0 ||
        options.lambda_down >= 1.0) {
        error = "lambda_down must be finite and lie in (0, 1)";
        return false;
    }
    if (!std::isfinite(options.ftol) || options.ftol < 0.0 ||
        !std::isfinite(options.xtol) || options.xtol < 0.0 ||
        !std::isfinite(options.gtol) || options.gtol < 0.0) {
        error = "ftol, xtol and gtol must be finite and non-negative";
        return false;
    }
    return true;
}

void clamp_to_bounds(std::vector<double>& x,
                     const std::vector<double>* lower,
                     const std::vector<double>* upper) {
    for (std::size_t i = 0u; i < x.size(); ++i) {
        if (lower != nullptr) {
            x[i] = std::max((*lower)[i], x[i]);
        }
        if (upper != nullptr) {
            x[i] = std::min((*upper)[i], x[i]);
        }
    }
}

bool eval_residual_safe(const EuvLmResidualFn& residual,
                        const std::vector<double>& x,
                        std::size_t expected_size,
                        std::vector<double>& out,
                        std::string& error) {
    try {
        out = residual(x);
    } catch (...) {
        error = "residual evaluation threw an exception";
        return false;
    }
    if (out.empty()) {
        error = "residual vector is empty";
        return false;
    }
    if (expected_size != 0u && out.size() != expected_size) {
        error = "residual vector length changed from " +
                std::to_string(expected_size) + " to " +
                std::to_string(out.size());
        return false;
    }
    if (!all_finite(out)) {
        error = "residual vector contains a non-finite value";
        return false;
    }
    return true;
}

bool compute_cost(const std::vector<double>& residual,
                  double& cost,
                  std::string& error) {
    double sum = 0.0;
    for (double value : residual) {
        sum += value * value;
        if (!std::isfinite(sum)) {
            error = "cost accumulation is non-finite";
            return false;
        }
    }
    cost = 0.5 * sum;
    if (!std::isfinite(cost)) {
        error = "cost is non-finite";
        return false;
    }
    return true;
}

bool eval_jacobian_safe(const EuvLmResidualFn& residual,
                        const EuvLmJacobianFn& jacobian,
                        const std::vector<double>& x,
                        const std::vector<double>& r,
                        const std::vector<double>* lower,
                        const std::vector<double>* upper,
                        std::vector<std::vector<double>>& out,
                        std::string& error) {
    const std::size_t m = r.size();
    const std::size_t n = x.size();

    if (jacobian) {
        try {
            out = jacobian(x);
        } catch (...) {
            error = "jacobian evaluation threw an exception";
            return false;
        }
        if (out.size() != m) {
            error = "jacobian row count " + std::to_string(out.size()) +
                    " does not match residual count " + std::to_string(m);
            return false;
        }
        for (std::size_t i = 0u; i < m; ++i) {
            if (out[i].size() != n) {
                error = "jacobian column count does not match parameter count";
                return false;
            }
            for (std::size_t j = 0u; j < n; ++j) {
                if (!std::isfinite(out[i][j])) {
                    error = "jacobian contains a non-finite value";
                    return false;
                }
            }
        }
        return true;
    }

    // 自研中心差分：step = sqrt(eps) * max(1, |x_i|)，扰动后夹回边界。
    out.assign(m, std::vector<double>(n, 0.0));
    const double sqrt_eps = std::sqrt(std::numeric_limits<double>::epsilon());
    std::vector<double> plus_point;
    std::vector<double> minus_point;
    std::vector<double> plus_residual;
    std::vector<double> minus_residual;

    for (std::size_t j = 0u; j < n; ++j) {
        plus_point = x;
        minus_point = x;
        const double step = sqrt_eps * std::max(1.0, std::fabs(x[j]));
        plus_point[j] += step;
        minus_point[j] -= step;
        clamp_to_bounds(plus_point, lower, upper);
        clamp_to_bounds(minus_point, lower, upper);
        if (!all_finite(plus_point) || !all_finite(minus_point)) {
            error = "central-difference perturbation produced a non-finite parameter";
            return false;
        }

        const double denominator = plus_point[j] - minus_point[j];
        if (!(denominator > 0.0) || !std::isfinite(denominator)) {
            // 边界处无法形成双侧扰动时该列置零；若残差非零会报退化。
            continue;
        }
        if (!eval_residual_safe(residual, plus_point, m, plus_residual, error) ||
            !eval_residual_safe(residual, minus_point, m, minus_residual, error)) {
            return false;
        }
        for (std::size_t i = 0u; i < m; ++i) {
            const double value = (plus_residual[i] - minus_residual[i]) / denominator;
            if (!std::isfinite(value)) {
                error = "central-difference jacobian contains a non-finite value";
                return false;
            }
            out[i][j] = value;
        }
    }
    return true;
}

bool build_normal_equations(const std::vector<double>& r,
                            const std::vector<std::vector<double>>& jac,
                            std::vector<std::vector<double>>& ata,
                            std::vector<double>& atr,
                            double& grad_inf,
                            bool& jac_zero,
                            std::string& error) {
    const std::size_t m = r.size();
    const std::size_t n = atr.size();
    ata.assign(n, std::vector<double>(n, 0.0));
    atr.assign(n, 0.0);
    jac_zero = true;

    for (std::size_t i = 0u; i < m; ++i) {
        for (std::size_t j = 0u; j < n; ++j) {
            const double value = jac[i][j];
            if (value != 0.0) {
                jac_zero = false;
            }
            atr[j] += value * r[i];
            for (std::size_t k = j; k < n; ++k) {
                ata[j][k] += value * jac[i][k];
            }
        }
    }
    for (std::size_t j = 0u; j < n; ++j) {
        for (std::size_t k = j + 1u; k < n; ++k) {
            ata[k][j] = ata[j][k];
        }
    }
    for (std::size_t j = 0u; j < n; ++j) {
        if (!std::isfinite(atr[j])) {
            error = "J^T r contains a non-finite value";
            return false;
        }
        for (std::size_t k = 0u; k < n; ++k) {
            if (!std::isfinite(ata[j][k])) {
                error = "J^T J contains a non-finite value";
                return false;
            }
        }
    }
    grad_inf = norm_inf(atr);
    return true;
}

// 自写稠密高斯消元 + 部分主元；不依赖 Eigen 或任何其他优化库。
bool solve_damped_system(const std::vector<std::vector<double>>& ata,
                         const std::vector<double>& atr,
                         double lambda,
                         std::vector<double>& delta,
                         std::string& error) {
    const std::size_t n = atr.size();
    std::vector<std::vector<double>> a(n, std::vector<double>(n, 0.0));
    std::vector<double> rhs(n, 0.0);
    double scale = 0.0;

    for (std::size_t j = 0u; j < n; ++j) {
        const double damping =
            lambda * std::max(ata[j][j], kDiagFloor);
        for (std::size_t k = 0u; k < n; ++k) {
            a[j][k] = ata[j][k] + ((j == k) ? damping : 0.0);
            if (!std::isfinite(a[j][k])) {
                error = "damped normal matrix contains a non-finite value";
                return false;
            }
            scale = std::max(scale, std::fabs(a[j][k]));
        }
        rhs[j] = -atr[j];
        if (!std::isfinite(rhs[j])) {
            error = "damped right-hand side contains a non-finite value";
            return false;
        }
    }
    if (!(scale > 0.0) || !std::isfinite(scale)) {
        error = "damped normal matrix has no finite scale";
        return false;
    }
    const double pivot_tolerance = scale * kPivotRelTol;

    for (std::size_t col = 0u; col < n; ++col) {
        std::size_t pivot = col;
        double best = std::fabs(a[col][col]);
        for (std::size_t row = col + 1u; row < n; ++row) {
            const double candidate = std::fabs(a[row][col]);
            if (candidate > best) {
                best = candidate;
                pivot = row;
            }
        }
        if (!(best > pivot_tolerance)) {
            error = "damped normal matrix is singular or near-singular";
            return false;
        }
        if (pivot != col) {
            std::swap(a[pivot], a[col]);
            std::swap(rhs[pivot], rhs[col]);
        }
        for (std::size_t row = col + 1u; row < n; ++row) {
            const double factor = a[row][col] / a[col][col];
            a[row][col] = 0.0;
            for (std::size_t k = col + 1u; k < n; ++k) {
                a[row][k] -= factor * a[col][k];
                if (!std::isfinite(a[row][k])) {
                    error = "Gaussian elimination produced a non-finite entry";
                    return false;
                }
            }
            rhs[row] -= factor * rhs[col];
            if (!std::isfinite(rhs[row])) {
                error = "Gaussian elimination produced a non-finite right-hand side";
                return false;
            }
        }
    }

    delta.assign(n, 0.0);
    for (std::size_t i = n; i-- > 0u;) {
        double sum = rhs[i];
        for (std::size_t k = i + 1u; k < n; ++k) {
            sum -= a[i][k] * delta[k];
        }
        if (!std::isfinite(sum)) {
            error = "back substitution produced a non-finite value";
            return false;
        }
        delta[i] = sum / a[i][i];
        if (!std::isfinite(delta[i])) {
            error = "LM step is non-finite";
            return false;
        }
    }
    return true;
}

}  // namespace

EuvLmResult euv_lm_fit(const std::vector<double>& initial,
                       const EuvLmResidualFn& residual,
                       const EuvLmJacobianFn& jacobian,
                       const EuvLmOptions& options,
                       const std::vector<double>* lower,
                       const std::vector<double>* upper) {
    EuvLmResult result;
    result.status = EuvLmStatus::InvalidInput;
    result.message = "invalid input";

    if (!residual) {
        result.message = "residual function is empty";
        return result;
    }
    if (initial.empty()) {
        result.message = "initial parameter vector is empty";
        return result;
    }
    if (!all_finite(initial)) {
        // 没有可用的有限候选参数，params 保持为空。
        result.message = "initial parameter vector contains a non-finite value";
        return result;
    }
    std::string error;
    if (!validate_options(options, error)) {
        result.message = error;
        return result;
    }
    const std::size_t n = initial.size();
    if ((lower != nullptr && lower->size() != n) ||
        (upper != nullptr && upper->size() != n)) {
        result.message = "bounds length does not match parameter count";
        return result;
    }
    if (lower != nullptr && !all_finite(*lower)) {
        result.message = "lower bounds contain a non-finite value";
        return result;
    }
    if (upper != nullptr && !all_finite(*upper)) {
        result.message = "upper bounds contain a non-finite value";
        return result;
    }
    if (lower != nullptr && upper != nullptr) {
        for (std::size_t i = 0u; i < n; ++i) {
            if (!((*lower)[i] < (*upper)[i])) {
                result.message = "each lower bound must be strictly below its upper bound";
                return result;
            }
        }
    }

    std::vector<double> x = initial;
    clamp_to_bounds(x, lower, upper);
    result.params = x;

    std::vector<double> r;
    if (!eval_residual_safe(residual, x, 0u, r, error)) {
        result.status = EuvLmStatus::Diverged;
        result.message = error;
        return result;
    }
    double cost = 0.0;
    if (!compute_cost(r, cost, error)) {
        result.status = EuvLmStatus::Diverged;
        result.message = error;
        return result;
    }
    result.cost = cost;
    result.iterations = 0;

    std::vector<std::vector<double>> jac;
    std::vector<std::vector<double>> ata;
    std::vector<double> atr(n, 0.0);  // build_normal_equations 以 atr.size() 推断 n。
    std::vector<double> delta;
    std::vector<double> trial_x;
    std::vector<double> applied_step;
    std::vector<double> trial_r;
    double lambda = options.initial_lambda;
    double grad_inf = 0.0;
    bool jac_zero = false;

    for (int iter = 0; iter < options.max_iterations; ++iter) {
        error.clear();
        if (!eval_jacobian_safe(residual, jacobian, x, r, lower, upper, jac, error)) {
            result.status = EuvLmStatus::Diverged;
            result.iterations = iter;
            result.message = error;
            return result;
        }
        if (!build_normal_equations(r, jac, ata, atr, grad_inf, jac_zero, error)) {
            result.status = EuvLmStatus::Diverged;
            result.iterations = iter;
            result.message = error;
            return result;
        }
        if (jac_zero && cost > 0.0) {
            result.status = EuvLmStatus::Degenerate;
            result.iterations = iter;
            result.message =
                "jacobian is zero while residual is nonzero; cannot improve (no descent direction)";
            return result;
        }
        if (grad_inf <= options.gtol) {
            result.status = EuvLmStatus::Ok;
            result.iterations = iter;
            result.message = "converged: gradient infinity norm <= gtol";
            return result;
        }

        error.clear();
        if (!solve_damped_system(ata, atr, lambda, delta, error)) {
            result.status = EuvLmStatus::Degenerate;
            result.iterations = iter;
            result.message = error;
            return result;
        }
        if (!all_finite(delta)) {
            result.status = EuvLmStatus::Diverged;
            result.iterations = iter;
            result.message = "LM step is non-finite";
            return result;
        }

        trial_x = x;
        for (std::size_t i = 0u; i < n; ++i) {
            trial_x[i] += delta[i];
        }
        clamp_to_bounds(trial_x, lower, upper);
        if (!all_finite(trial_x)) {
            result.status = EuvLmStatus::Diverged;
            result.iterations = iter + 1;
            result.message = "trial parameter vector is non-finite";
            return result;
        }
        applied_step.assign(n, 0.0);
        for (std::size_t i = 0u; i < n; ++i) {
            applied_step[i] = trial_x[i] - x[i];
        }
        if (!all_finite(applied_step)) {
            result.status = EuvLmStatus::Diverged;
            result.iterations = iter + 1;
            result.message = "applied step is non-finite";
            return result;
        }

        error.clear();
        if (!eval_residual_safe(residual, trial_x, r.size(), trial_r, error)) {
            result.status = EuvLmStatus::Diverged;
            result.iterations = iter + 1;
            result.message = error;
            return result;
        }
        double trial_cost = 0.0;
        if (!compute_cost(trial_r, trial_cost, error)) {
            result.status = EuvLmStatus::Diverged;
            result.iterations = iter + 1;
            result.message = error;
            return result;
        }

        if (trial_cost < cost) {
            const double previous_cost = cost;
            x = trial_x;
            r = trial_r;
            cost = trial_cost;
            result.params = x;
            result.cost = cost;
            const double improvement = previous_cost - cost;
            const double step_norm = norm_inf(applied_step);
            const double x_norm = norm_inf(x);
            const bool step_small =
                !(step_norm > options.xtol * (1.0 + x_norm));
            const bool cost_small =
                !(improvement > options.ftol * (1.0 + previous_cost));

            lambda *= options.lambda_down;
            if (!std::isfinite(lambda) ||
                lambda < std::numeric_limits<double>::min()) {
                lambda = std::numeric_limits<double>::min();
            }
            result.iterations = iter + 1;
            if (step_small && cost_small) {
                result.status = EuvLmStatus::Ok;
                result.message =
                    "converged: applied step and cost improvement are below tolerance";
                return result;
            }
        } else {
            result.iterations = iter + 1;
            if (norm_inf(applied_step) == 0.0 && trial_cost == cost) {
                result.status = EuvLmStatus::Ok;
                result.message =
                    "converged at bound or numerical stall: clamped trial equals current point; no feasible cost decrease";
                return result;
            }
            lambda *= options.lambda_up;
            if (!std::isfinite(lambda) || lambda > kLambdaCap) {
                result.status = EuvLmStatus::Degenerate;
                result.message =
                    "lambda exceeded 1e12 after rejected steps; cannot find a trusted step";
                return result;
            }
        }
    }

    result.status = EuvLmStatus::MaxIterations;
    result.iterations = options.max_iterations;
    result.message = "reached max_iterations=" +
                     std::to_string(options.max_iterations) +
                     "; best finite cost=" + format_double(cost);
    return result;
}

std::string euv_lm_status_name(EuvLmStatus status) {
    switch (status) {
        case EuvLmStatus::Ok:
            return "ok";
        case EuvLmStatus::MaxIterations:
            return "max_iterations";
        case EuvLmStatus::Degenerate:
            return "degenerate";
        case EuvLmStatus::Diverged:
            return "diverged";
        case EuvLmStatus::InvalidInput:
            return "invalid_input";
    }
    return "invalid_input";
}
