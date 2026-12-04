# Drift v0.1 —— 教学级 L0 / 非工程级源功率、污染与热漂移统计模型

## 0. 范围与声明

- 交付文件：`core/src/dynamics/Drift.h`、`core/src/dynamics/Drift.cpp`；验证文件：`core/tests/test_drift.cpp`。
- 本卡只实现三类简化统计场景（源功率波动、污染衰减、热漂移）与场景开关、确定性种子、元数据导出和错误契约。不修改 PR5-01 时间轴、PR5-02 双台同步、PR5-03 剂量闭环；不含故障注入与回放 UI。
- **教学级 L0 / 非工程级声明**：所有公式与参数都是教学假设（`source="assumption"`），**不是机台真值**。本模块不声明物理精度等级，不声明实测地位，不承诺数值精度等级；热漂移采用渐近饱和形式，**不承诺真实机台热模型**。结果只用于教学演示与接口契约检查，不可用于工程判断或流片决策。JSON 固定写入 `fidelity_level="teaching_v0.1"`、`teaching_scale=true`、`non_engineering_grade=true` 以表明这一点；不使用“真值”“可流片”“绝对精度”等肯定式话术。
- **客户数据不上传声明**：模块只在调用方进程内处理传入配置；无网络通信、无外部存储写入、无系统时钟读取、无随机数库；客户数据不上传。
- 自研实现，不引入第三方库，不复制或移植任何外部项目代码；无全局可变状态，同一配置与种子可复现。

## 1. 时间单位与采样

- 时间单位为 `tu`（timeline unit），与 PR5-01 时间轴对齐的教学抽象时间单位，不绑定真实物理秒；由调用方自行解释业务映射。
- 第 `i` 个样本（`i` 从 0 开始）：`time(i) = i * sample_period_tu`。`sample_count >= 2`，`sample_period_tu >= 0` 且有限。
- `effective_dose_factor = source_power_factor * transmission_factor`，它与后续剂量模块如何组合由调用方决定；本模块不做剂量积分。

## 2. 三类教学公式

```
source_factor(seed, i)    = 2 * unit(seed, i) - 1        // ∈ [-1, 1)
source_power_factor(i)    = 1 + source_power_amplitude * source_factor(seed, i)
transmission_factor(i)    = exp(-contamination_rate * time(i))
focus_drift(i)            = thermal_drift_rate * (1 - exp(-time(i) / thermal_time_constant))
effective_dose_factor(i)  = source_power_factor(i) * transmission_factor(i)
```

- `source_power_factor` 落在 `[1-A, 1+A)`（`A = source_power_amplitude < 1`）。浮点舍入可能把最靠近上界的值抬到 `1+A`，实现用 `nextafter` 保证严格上界。
- `transmission_factor` 从 1 起单调不增；`contamination_rate = 0` 时恒为 1。
- `focus_drift` 从 0 起单调不减，渐近趋于但小于 `thermal_drift_rate`；这是教学统计上的渐近饱和漂移，不是热物理仿真。

## 3. 固定种子约定与可复现

扰动仅由 `(seed, i)` 决定，与调用顺序、时钟和其他调用无关：

1. `mixed_index = mix64(i + 0x9e3779b97f4a7c15ULL)`；
2. `hash = mix64(mixed_index ^ seed)`（`seed` 为 `uint32_t`，零扩展到 64 位）；
3. `mix64` 是自写 64 位 avalanche 混合：`x += 0x9e3779b97f4a7c15`；`x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9`；`x = (x ^ (x >> 27)) * 0x94d049bb133111eb`；返回 `x ^ (x >> 31)`（全部为无符号 64 位模运算）；
4. `unit = (hash >> 11) / 2^53`，取高 53 位作尾数，`unit ∈ [0, 1)`；
5. 得到 `source_factor ∈ [-1, 1)`。

不使用 `<random>` / `random_device`，没有全局可变状态。相同配置与相同 `seed` 产生逐字段相同的 `EuvDriftResult`；换 `seed` 会改变源功率序列。参数默认值中的 `seed=1` 只是教学假设默认值。

## 4. 场景开关真值表

| 场景枚举 | source_power_factor | transmission_factor | focus_drift | effective_dose_factor |
| --- | --- | --- | --- | --- |
| `None` | 恒 1 | 恒 1 | 恒 0 | 恒 1 |
| `SourcePowerFluctuation` | 启用（波动） | 恒 1 | 恒 0 | = source_power_factor |
| `ContaminationDecay` | 恒 1 | 启用（衰减） | 恒 0 | = transmission_factor |
| `ThermalDrift` | 恒 1 | 恒 1 | 启用（渐近饱和） | 恒 1 |
| `All` | 启用 | 启用 | 启用 | = source × transmission |

每个开关都真实改变输出：未启用项保持默认值，测试逐项验证四个非 `None` 场景与 `None` 两两可区分。未知场景枚举返回 `InvalidArgument`。

## 5. 参数来源等级

所有配置字段的来源等级均为 `assumption`：`sample_count`、`sample_period_tu`、`source_power_amplitude`、`contamination_rate`、`thermal_drift_rate`、`thermal_time_constant`、`seed`。元数据 `parameters` 数组逐项写入 `"source":"assumption"`，顶层也写入 `"source":"assumption"`；不存在任何实测/机台标定来源宣称。默认值（32、1.0、0.04、0.002、0.05、10.0、1u）都是教学演示取值，不对应任何真实设备或工艺条件。

## 6. 错误状态

| 情形 | 返回状态 | 输出影响 |
| --- | --- | --- |
| `sample_count < 2` | `InvalidArgument` | 输出不变 |
| `sample_period_tu` 非有限或 `< 0` | `InvalidArgument` | 输出不变 |
| `source_power_amplitude` 非有限或不在 `[0, 1)` | `InvalidArgument` | 输出不变 |
| `contamination_rate` 非有限或 `< 0` | `InvalidArgument` | 输出不变 |
| `thermal_drift_rate` 非有限或 `< 0` | `InvalidArgument` | 输出不变 |
| `thermal_time_constant` 非有限或 `<= 0` | `InvalidArgument` | 输出不变 |
| 未知场景枚举 | `InvalidArgument` | 输出不变 |
| 运行期 `i * sample_period_tu` 非有限（如周期取 `DBL_MAX`） | `InvalidArgument` | 输出不变 |
| `out` 或 `error` 为空指针 | `InvalidOutput` | 输出不变 |

全部入口校验在写入前完成，运行期先构造局部结果再赋给 `*out`；失败路径写人类可读 `error`（`error` 非空时），不崩溃、不抛异常，且 `*out` 完全不变。`euv_drift_status_name` 的稳定字符串名为 `ok` / `invalid_argument` / `invalid_output`；`euv_drift_scenario_name` 为 `none` / `source_power_fluctuation` / `contamination_decay` / `thermal_drift` / `all`。

## 7. 元数据 JSON

`euv_drift_metadata_json(config, scenario)` 生成单行对象，含 `fidelity_level="teaching_v0.1"`、`source="assumption"`、`scenario="<name>"`、`parameters` 数组（每项 `name` / `value` / `source="assumption"`）、`teaching_scale=true`、`non_engineering_grade=true`。数值以 17 位有效数字输出；不含禁用肯定式话术。

## 8. 测试与声明复述

`core/tests/test_drift.cpp` 为独立 main + CHECK 风格，末行输出：

```
test_drift: all checks passed (teaching-scale L0 / non-engineering-grade)
```

覆盖 `None` 恒定、四个非 `None` 场景逐项生效且未启用项保持默认、`All` 同时生效、固定种子复现与换种子差异、幅值区间/单调性/渐近上界、JSON 契约与禁用话术、全部非法路径与哨兵输出不变。

本模块及测试均为教学级 L0 / 非工程级实现：验证的是教学假设下的公式、开关、确定性与错误契约，不验证物理模型，不提供工程精度，不声明实测地位。模块不采集、不缓存到外部、不发送客户数据；任何持久化或网络行为都应由上层显式实现。

## 10. 架构师补充对抗验证

架构师独立复验追加零系数与零周期边界样例：

- `contamination_rate=0` 且 `thermal_drift_rate=0` 时，即使场景设为 `ContaminationDecay` / `ThermalDrift` / `All`，污染透过率必须恒为 1、热漂移必须恒为 0；场景开关只启用项，不伪造非零效应。
- `sample_period_tu=0` 时所有样本时间为 0，因此污染与热项仍为默认 1 / 0；但源功率波动由 `(seed, i)` 决定，仍必须按样本序号产生确定性差异。

该样例写入 `core/tests/test_drift.cpp`，与执行者原有测试共同构成本卡的场景开关与边界语义证据。
