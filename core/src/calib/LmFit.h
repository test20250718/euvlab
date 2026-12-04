#pragma once

#include <functional>
#include <string>
#include <vector>

enum class EuvLmStatus {
    Ok,             // 收敛到稳定解
    MaxIterations,  // 达到迭代上限，已有有限最优候选但不是收敛退出
    Degenerate,     // 雅可比/法方程退化，无法求可信步长
    Diverged,       // 出现 NaN/inf 或步长为非有限
    InvalidInput    // 输入维度/边界/函数为空等非法
};

struct EuvLmOptions {
    int max_iterations = 200;
    double initial_lambda = 1e-3;
    double lambda_up = 10.0;
    double lambda_down = 0.1;
    double ftol = 1e-12;
    double xtol = 1e-12;
    double gtol = 1e-12;
};

struct EuvLmResult {
    EuvLmStatus status = EuvLmStatus::InvalidInput;
    std::vector<double> params;     // 始终返回当前最佳有限参数（若可得）
    double cost = 0.0;              // 0.5 * sum(residual_i^2)
    int iterations = 0;
    std::string message;
};

using EuvLmResidualFn =
    std::function<std::vector<double>(const std::vector<double>& params)>;
using EuvLmJacobianFn =
    std::function<std::vector<std::vector<double>>(const std::vector<double>& params)>;

EuvLmResult euv_lm_fit(const std::vector<double>& initial,
                       const EuvLmResidualFn& residual,
                       const EuvLmJacobianFn& jacobian,
                       const EuvLmOptions& options,
                       const std::vector<double>* lower,
                       const std::vector<double>* upper);

std::string euv_lm_status_name(EuvLmStatus status);  // "ok"/"max_iterations"/"degenerate"/"diverged"/"invalid_input"
