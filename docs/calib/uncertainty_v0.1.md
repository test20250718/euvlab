# PR4-05 自研不确定带 v0.1

> 教学级 L0 / 非工程级。本文描述 `core/src/calib/Uncertainty.{h,cpp}` 的 bootstrap 流程、分位数与标准差定义、状态/错误约定和能力边界。

## 1. 输入与输出

调用方给出：

- `points`：量测点集合，长度记为 `N`，不得为空；
- `point_estimate`：点估计参数向量，长度记为 `n`，不得为空且元素有限；
- `fit_once(points, &error)`：对给定点集拟合一次，返回长度 `n` 的有限参数向量；
- `predict(params, &error)`：给定长度 `n` 的参数向量，返回长度 `m` 的有限预测向量；
- `EuvBootstrapOptions`：`seed`（uint32）、`replicates`（至少 2）、`alpha`（严格位于 `(0,1)`）。

输出 `EuvUncertaintyResult`：

- `parameter_intervals`：长度 `n`，逐参数的 central `1-alpha` 区间；
- `prediction_intervals`：长度 `m`，逐预测格点的 central `1-alpha` 区间；
- `parameter_stddev`：长度 `n`，逐参数 bootstrap 样本标准差；
- `prediction_point`：`predict(point_estimate)` 的结果，长度 `m`；
- `successful_replicates`：同时完成 fit 与 predict 的 replicate 数；
- `valid` / `message`：状态与可读原因；`valid=false` 时各向量均为空。

点估计只用于 `prediction_point` 与参数长度基准，**不参与** bootstrap 分位数样本，避免把点估计误当作一次抽样。

## 2. Bootstrap 流程

对每个 replicate `r = 0 ... replicates-1`：

1. 用 `seed` 与 `r` 经自写 64 位 avalanche 混合初始化一个局部 xorshift32 状态；不使用 `random_device`、时钟、全局状态或外部统计库。
2. 从 `points` 中有放回等概率抽取 `N` 个点，组成 `resampled`；每个采样序号来自该 replicate 的确定性整数流。
3. 调用 `fit_once(resampled, &error)`。若 `error` 非空、返回长度不是 `n`、或含 NaN/inf，则跳过该 replicate。
4. 对 fit 成功的参数向量调用 `predict(params, &error)`。若 `error` 非空、返回长度不是 `m`、或含 NaN/inf，则跳过该 replicate 的预测传播。
5. 同时完成 fit 与 predict 的 replicate 计入 `successful_replicates`；其参数向量进入参数分布，其预测向量进入预测分布。

回调抛出 `std::exception` 或未知异常时按同样语义跳过该 replicate，异常文本拼进 `message`，不让单次失败毁掉整次分析。

## 3. 分位数与样本标准差

对每一维，把成功 replicate 的样本按升序排序，记长度为 `K`。对概率 `p`：

```
position = p * (K - 1)
lower    = floor(position)
upper    = min(lower + 1, K - 1)
quantile = sorted[lower] + (sorted[upper] - sorted[lower]) * (position - lower)
```

`p` 先夹到 `[0,1]`，结果再夹到 `[sorted[0], sorted[K-1]]`，保证不越界且 `low <= high`。`alpha` 的 central 区间取 `p_low = alpha/2`、`p_high = 1 - alpha/2`，例如 `alpha=0.05` 对应 95% 中心区间。

参数样本标准差用 Welford 递推：

```
mean_k = mean_{k-1} + (x_k - mean_{k-1}) / k
M2_k   = M2_{k-1} + (x_k - mean_{k-1}) * (x_k - mean_k)
s      = sqrt(M2_K / (K - 1))
```

`K < 2` 或数值退化时返回 `0`，不返回 NaN。参数区间、参数标准差与预测区间都基于同一批同时完成 fit 与 predict 的 replicate，保证同一份报告中三组统计描述的是同一个 bootstrap 分布。

## 4. 为什么预测区间用 bootstrap 分布而不是只取参数上下界端点

逐参数端点只是各维 marginal 的边界；把它们任意组合会忽略参数之间的相关与抵消，也可能落在从未被任何一次拟合产生的参数组合上。预测是参数的非线性/耦合函数，`g(E[theta])` 一般不等于 `E[g(theta)]`。

本实现把每个成功 replicate 的完整参数向量送进 `predict`，直接收集预测格点上的 bootstrap 分布再取分位数。这样传播的是“拟合成对/成组变化”后的预测散布，而不是人为拼出的最坏角点；当 `predict` 单调且参数无相关时，两者可能接近，但本方法不依赖这个特例。

## 5. 固定种子约定与失败语义

- 随机数只由 `options.seed`、replicate 序号与采样序号决定；相同 seed + 相同输入得到逐位相同的结果。
- 不同 seed 预期产生不同重采样序列；测试同时验证“同种子逐位相同”与“不同种子结果不全相同”。
- 输入非法（空 points、`replicates<2`、alpha 越界、回调为空、点估计为空/非有限）立即返回 `valid=false` 与明确 message，所有向量为空。
- `predict(point_estimate)` 本身失败或非有限时同样视为无法建立预测基线，返回 `valid=false`。
- fit 或 predict 的单次失败只跳过该 replicate；失败原因（最多记录前 8 条并截断长文本）与跳过计数写进 `message`。成功路径的 message 也非空，写明完成数与跳过数。
- `successful_replicates < 2` 时返回 `valid=false`、message 写明 `insufficient successful replicates`，并清空全部区间/统计向量。

## 6. 限制

- bootstrap 分位数是经验分布近似，**不证明**任何置信覆盖率或频率学保证；`alpha` 只控制报告宽度，不是工程置信承诺。
- 对强相关、多模态、边界饱和或样本量很小的分布，边缘区间可能严重低估不确定性；本实现不做 BCA、bootstrap-t、块 bootstrap 或诊断校正。
- `fit_once` / `predict` 的数值质量与模型正确性由调用方负责；本模块只检查长度、有限性与回调错误字符串，不验证物理意义。
- 复杂度约为 `replicates * N * fit_cost + replicates * predict_cost`，只面向教学规模；未做并行、向量化或大规模流式采样。

## 7. 诚实性声明

- 算法为本卡自研：整数混合、xorshift32、有放回重采样、线性插值分位数与 Welford 标准差均为本仓库内新写实现；没有 fork、移植或逐行翻译任何开源统计库，也没有复制其他项目的代码、文件或数据结构。
- 区间是教学级 bootstrap 散布示意，**不是**工程公差、机台能力声明、真值边界或可流片依据。
- 若将来接入客户实测数据，数据仅在本机/本地工作区使用，未经许可不上传；报告须继续标注数据来源与不确定性等级。
- 本卡不改 C ABI、不改 CLI/UI、不 commit/push；新源文件与测试的构建集成由架构师负责。
