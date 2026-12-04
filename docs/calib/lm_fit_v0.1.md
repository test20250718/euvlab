# PR4-04 自研 LM 拟合器 v0.1

> 教学级 L0 / 非工程级。本文描述 `core/src/calib/LmFit.{h,cpp}` 的数学形式、状态约定与能力边界。

## 1. 问题形式

给定参数向量 `x`（长度 `n`）、残差函数 `r(x)`（长度 `m > 0`），最小化

```
f(x) = 0.5 * sum_i r_i(x)^2
```

雅可比 `J` 必须是 `m x n` 矩阵，`J[i][j] = dr_i / dx_j`。残差长度在每次求值中必须一致；任何非有限残差、雅可比、代价或参数都视为失败。

本卡只处理小规模稠密问题（`n` 通常个位数，`m` 为小样本数），用于已知解析解的合成数据回归与状态语义验证。

## 2. 阻尼法方程

每次迭代在当前点计算：

```
A = J^T J
b = J^T r
M = A + lambda * diag(A)
delta = solve(M, -b)
x_trial = clamp(x + delta, lower, upper)
```

`diag(A)_i = max(A_ii, 1e-12)`，用于在某列雅可比为零时仍保持阻尼项正定。`lambda` 初始取 `options.initial_lambda`：

- trial 的 cost 严格下降：接受，`lambda *= lambda_down`；
- 否则拒绝，`lambda *= lambda_up`；
- `lambda > 1e12` 仍无法找到可信下降步：返回 `Degenerate`。

求解后仍会检查 `delta` 与 trial 参数有限性，不把矩阵"形式上可解"当作步长可信。

## 3. 自写高斯消元与中心差分

- 线性求解器是自写的稠密高斯消元 + 部分主元 + 回代。主元阈值取矩阵最大绝对元素的 `1e-15` 倍；低于该阈值即认为法方程退化。未引入 Eigen、Ceres、GSL 或任何外部优化库。
- 当调用方传入空 `jacobian` 时，使用自研中心差分：
  `step_i = sqrt(eps) * max(1, |x_i|)`，
  `J[i][j] = (r_j(x + step_i e_i) - r_j(x - step_i e_i)) / (x_plus_i - x_minus_i)`。
- 有 bounds 时，两个扰动点都会先夹回闭区间；若夹回后分母为零，则该列置零。若此时残差非零且雅可比全零，返回 `Degenerate` 并写明 `cannot improve`，绝不误判为收敛。

## 4. 状态约定

`euv_lm_status_name()` 覆盖全部五种状态，返回值如下：

| 状态 | 名称 | 含义 |
| --- | --- | --- |
| `EuvLmStatus::Ok` | `ok` | 收敛到稳定解；含梯度判据、步长/cost 双判据，或边界处无可行改进 |
| `EuvLmStatus::MaxIterations` | `max_iterations` | 达到迭代上限；已有有限最优候选但不是收敛退出，message 写明上限与最佳有限 cost |
| `EuvLmStatus::Degenerate` | `degenerate` | 雅可比全零且残差非零，或阻尼法方程奇异/近奇异，或 lambda 超过上限；无法求可信步长 |
| `EuvLmStatus::Diverged` | `diverged` | 出现 NaN/inf、残差长度变化、非有限步长或非有限参数；返回当前最佳有限参数 |
| `EuvLmStatus::InvalidInput` | `invalid_input` | 参数为空、初值非有限、options 非法、残差函数为空、bounds 长度/顺序非法 |

非 `Ok` 状态均写非空 `message`，不做静默失败。`EuvLmResult::params` 始终尽量返回当前最佳有限参数；`cost` 为 `0.5 * sum(r_i^2)`，`iterations` 为已完成的迭代/尝试次数。

收敛判据为二者之一：

1. `||J^T r||_inf <= gtol`；
2. 同时满足 `||applied_step||_inf <= xtol * (1 + ||x||_inf)` 且 `cost` 改善量 `<= ftol * (1 + previous_cost)`。

其中 `applied_step` 是夹回 bounds 后实际生效的步长，不是原始 `delta`。

## 5. bounds 约定

- `lower` / `upper` 可为 `nullptr`；若提供，长度必须等于参数数，元素必须有限，且逐维满足 `lower[i] < upper[i]`（严格小于）。
- `initial` 中的非有限值直接 `InvalidInput`；越界值夹到边界后继续。
- 每次 trial 点夹到同一个闭区间；拟合结果不会越界。
- 在边界上若 trial 被夹回当前点且 cost 不下降，返回 `Ok`，message 写明 `converged at bound or numerical stall`。这是教学实现的可行下降停止，不是完整 KKT 证明。

## 6. 为什么只做小规模教学拟合

本实现使用稠密 `O(m n^2 + n^3)` 法方程与朴素高斯消元，没有稀疏结构、尺度自适应、信赖域半径、KKT 主动集分析、全局搜索或工业级收敛诊断。它面向合成数据与已知解还原，目的是让 PR4 后续参数拟合链路有一个自研、可审计、状态明确的 L0 拟合器，而不是替代生产级最小二乘引擎。

## 7. 诚实性声明

- 算法按数学原理从零实现：中心差分、阻尼法方程、部分主元高斯消元均为本卡自写；没有 fork、移植或逐行翻译任何开源优化库，也没有复制 latticeKernel 或其他项目的代码、文件与数据结构。
- 不宣称工业级收敛保证、机台真值或可流片结论；测试只覆盖教学规模已知解与明确失败状态。
- 本卡不改 C ABI、不改 CLI/UI、不提交、不推送；架构师负责把新 `.cpp` 与新测试纳入双轨构建。
- 若将来接入客户量测数据，数据仅在本机使用，不据此声称真实机台能力；报告需继续标注数据来源与不确定性。
