# StageSync v0.1 —— 教学级 L0 / 非工程级双台同步 4:1

## 0. 范围与声明

- 交付文件：`core/src/dynamics/StageSync.h`、`core/src/dynamics/StageSync.cpp`；验证文件：`core/tests/test_stage_sync.cpp`。
- 本卡只实现固定 4:1 主/从台运动学、确定性位置抖动、反馈延迟与同步误差预算；不修改 PR5-01 时间轴底座，不含剂量闭环、漂移、故障注入与回放 UI。
- **教学级 L0 / 非工程级声明**：4:1 比例、抖动模型和延迟模型都是教学假设（`source="assumption"`），**不是机台真值**。本模块不声明物理精度等级，不声明实测地位，不承诺数值精度等级，不可用于工程判断或流片决策。JSON 中固定写入 `fidelity_level="teaching_v0.1"`、`teaching_scale=true`、`non_engineering_grade=true` 以表明这一点。
- **客户数据不上传声明**：模块只在调用方进程内处理传入的 `times` 与配置；不做网络通信、不写外部存储、不读系统时钟、不使用随机数库；客户数据不上传。
- 自研实现，不引入第三方库，不复制或移植任何外部项目代码。

## 1. 时间单位与输入约定

- 时间单位记作 `tu`（timeline unit），是教学抽象时间单位，不绑定真实物理秒；位移单位同为教学抽象位移单位。调用方自行解释它们与业务量的映射。
- `master_speed`、`master_start`、`position_jitter`、`latency_tu` 必须是有限值；`position_jitter >= 0`、`latency_tu >= 0`。额外地，`master_start` 也要求有限，以避免产生非有限位置。
- `times` 不能为空，且每个元素必须有限。样本顺序就是 `times` 的原顺序，`sample_index` 为该向量下标（从 0 开始）；模块不排序、不去重。
- `out` 与 `error` 指针都必须非空。所有校验都在写入前完成：失败时输出对象保持原样，可能出现的运行期非有限结果也不会部分写入；成功时覆盖输出并清空 `error`。

## 2. 4:1 运动学（教学假设）

固定比例常量 `kEuvStageSyncMasterToSlaveRatio = 4.0`：

- `master_position(t) = master_start + master_speed * t`
- `ideal_slave_position(t) = master_start / 4 + master_speed * t / 4`

实现严格按上述分组计算，因此零抖动、零延迟时 `sync_error = 0`，且对 `master_start=8, master_speed=4` 有 `master_position = 4 * ideal_slave_position` 逐位成立。这个 4:1 是教学抽象的运动学约定，**不是机台真值**，也不代表任何实际设备的传动比或测量值。

## 3. 确定性位置抖动

抖动仅由 `(seed, sample_index)` 决定，与调用顺序、时钟和其他调用无关：

1. `mixed_index = mix64(index + 0x9e3779b97f4a7c15ULL)`；
2. `hash = mix64(mixed_index ^ seed)`；
3. `mix64` 是自写 64 位 avalanche 混合：`x += 0x9e3779b97f4a7c15`；`x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9`；`x = (x ^ (x >> 27)) * 0x94d049bb133111eb`；返回 `x ^ (x >> 31)`（全部为无符号 64 位模运算）；
4. `unit = (hash >> 11) / 2^53`，取高 53 位作尾数，得到 `unit ∈ [0, 1)`；
5. `factor = 2 * unit - 1 ∈ [-1, 1)`；`jitter = factor * position_jitter ∈ [-position_jitter, +position_jitter]`。

不使用 `<random>` / `random_device`，没有全局可变状态。同一 `times` 向量与同一 `seed` 产生逐位相同的抖动序列；改变 `seed` 会使混合输出位大范围改变，从而让大部分样本的抖动值变化。抖动只依赖下标，任意两次调用之间互不干扰。

## 4. 反馈延迟

教学模型把从台反馈延迟写成对理想位置的时间平移：

- `actual_slave_position(t) = ideal_slave_position(t - latency_tu) + jitter(seed, index)`
- `sync_error(t) = actual_slave_position(t) - ideal_slave_position(t)`

`latency_tu >= 0`；当 `t - latency_tu < 0` 时仍按同一公式外推，不做截断（教学假设的线性外推）。在 `master_speed > 0` 时延迟产生确定性**负偏置** `-master_speed * latency_tu / 4`；`master_speed < 0` 时偏置为正；其大小只取决于绝对值。示例：`master_speed=4, latency_tu=0.5` 时偏置为 `-0.5`，零抖动下每个样本的 `sync_error` 都精确等于 `-0.5`。

## 5. 误差预算推导

把同步误差拆成两部分：

```
sync_error = [ideal(t - Δ) - ideal(t)] + jitter
           = -(master_speed * Δ) / 4 + jitter,   Δ = latency_tu
```

两部分各自有绝对界：

- 抖动：由第 3 节映射可知 `|jitter| <= position_jitter`，故 `jitter_bound = position_jitter`。
- 延迟：`|ideal(t-Δ) - ideal(t)| = |master_speed| * Δ / 4`，故 `latency_bound = |master_speed| * latency_tu / 4`。

由三角不等式 `|a + b| <= |a| + |b|`，得到

```
total_bound = jitter_bound + latency_bound
            = position_jitter + |master_speed| * latency_tu / 4
```

总界取两项**绝对界之和**是因为两者最坏情况下同号叠加：抖动本身可能落在任一符号，延迟偏置符号由速度符号决定，若不取绝对值之和则无法覆盖最坏组合。这是保守的教学上界，不是统计置信区间，更不是机台精度指标。

`observed_max_abs_error = max |sync_error|`；`within_budget = observed_max_abs_error <= total_bound + 1e-12`。`1e-12` 只吸收教学量级下的浮点舍入（例如多次加减造成的末位差异），不是工程容差。

JSON 序列化为单行对象，包含：`fidelity_level="teaching_v0.1"`、`source="assumption"`、`teaching_scale=true`、`non_engineering_grade=true`、`master_to_slave_ratio=4` 以及五个预算字段 `jitter_bound`、`latency_bound`、`total_bound`、`observed_max_abs_error`、`within_budget`。不含“真值”“可流片”“绝对精度”等肯定式宣称。

## 6. 错误状态

| 情形 | 返回状态 | 输出影响 |
| --- | --- | --- |
| `master_speed` / `master_start` 非有限 | `InvalidArgument` | 输出不变 |
| `position_jitter < 0` 或非有限 | `InvalidArgument` | 输出不变 |
| `latency_tu < 0` 或非有限 | `InvalidArgument` | 输出不变 |
| `times` 为空（budget 中 `samples` 为空） | `InvalidArgument` | 输出不变 |
| `times` 含非有限值（budget 中样本字段非有限） | `InvalidTime` | 输出不变 |
| 延迟时间或计算出的位置非有限 | `InvalidTime` | 输出不变 |
| 预算上界溢出为非有限 | `InvalidArgument` | 输出不变 |
| `out` 或 `error` 为空指针 | `InvalidOutput` | 输出不变 |

所有失败路径都写入人类可读的 `error` 字符串，不崩溃、不抛异常；`euv_stage_sync_status_name` 给出稳定字符串名（`ok` / `invalid_argument` / `invalid_time` / `invalid_output`）。

## 7. 固定种子约定与可复现

- `seed` 为 `std::uint32_t`；抖动下标为样本在 `times` 中的序号。给定同一个 `times` 向量与同一个 `seed`，所有 `EuvStageSyncSample` 字段逐位复现。
- 函数之间没有共享状态：中途用其他 `seed` 调用不会污染后续同种子调用的结果。
- 无系统时钟、无随机数库、无文件/网络 I/O；可复现性只依赖输入本身。

## 8. 教学级 L0 / 非工程级声明（重复确认）

本模块及其测试均为教学级 L0 / 非工程级实现。它验证的是教学假设下的运动学关系、有界性、确定性与错误契约，不验证物理模型、不提供工程精度、不声明实测地位。任何结果只用于教学演示与接口契约检查。

## 9. 客户数据不上传声明（重复确认）

模块不采集、不缓存到外部、不发送客户数据；传入的时间序列与配置只在当前进程内参与计算。任何导出、持久化或网络行为都应由上层显式实现，本卡不做这些事。

## 10. 架构师补充对抗验证

架构师独立复验追加两类样例，均只验证既有契约：

1. **反向运动的延迟偏置**：`master_speed=-2, latency_tu=0.5` 时，每个样本的 `sync_error` 必须为 `+0.25`，`latency_bound` 必须用绝对值算得 `0.25`。该样例防止把“延迟总是负偏置”写成隐含假设。
2. **运行期溢出不改输出**：`master_speed=DBL_MAX, times={2.0}` 时 `master_position` 溢出为非有限，`euv_stage_sync_run` 必须返回 `InvalidTime`，且已哨兵化的 `*out` 完全不变。该样例验证局部构造 + 一次性提交确实覆盖了运行期失败路径，而不仅覆盖入口校验。

两类样例写入 `core/tests/test_stage_sync.cpp`，与执行者原有测试共同构成 PR5-02 的 4:1 运动学、有界性、确定性与失败语义证据。
