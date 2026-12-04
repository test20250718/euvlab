# Faults v0.1 —— 教学级 L0 / 非工程级故障注入与种子复现

## 0. 范围与声明

- 交付文件：`core/src/dynamics/Faults.h`、`core/src/dynamics/Faults.cpp`；验证文件：`core/tests/test_faults.cpp`。
- 本卡实现三类故障注入（源功率跌落、失步、污染突变）、按种子的确定性起始抖动与失步符号、激活窗口、事件排序、故障脚本 JSON 导出和错误契约。**不修改** PR5-01 时间轴、PR5-02 双台同步、PR5-03 剂量闭环与 PR5-04 漂移模型；不含回放 UI。
- **教学级 L0 / 非工程级声明**：全部时间、幅值与抖动都是教学假设（`source="assumption"`），**不是机台真值**。本模块不声明物理精度等级，不声明实测地位，不承诺数值精度等级；起始抖动只用于演示“同种子可逐字段复现”，不代表真实机台事件的时间分布。结果只用于教学演示与接口契约检查，不可用于工程判断或流片决策。脚本固定写入 `fidelity_level="teaching_v0.1"`、`teaching_scale=true`、`non_engineering_grade=true`；不使用“真值”“可流片”“绝对精度”等肯定式话术。
- **客户数据不上传声明**：模块只在调用方进程内处理传入配置与结果；无网络通信、无外部存储写入、无系统时钟读取、无随机数库；客户数据不上传。
- 自研实现，不引入第三方库，不复制或移植任何外部项目代码；无 `<random>` / `random_device` / 时钟 / 全局可变状态，无文件与网络 I/O。

## 1. 时间单位与采样

- 时间单位为 `tu`（timeline unit），与 PR5-01 时间轴对齐的教学抽象时间单位，不绑定真实物理秒；由调用方自行解释业务映射。
- 第 `i` 个样本（`i` 从 0 开始）：`time(i) = i * sample_period_tu`。`sample_count >= 2`，`sample_period_tu >= 0` 且有限。
- 事件实际时间 `event.time = 配置 start + 起始抖动`，抖动可能为负，因此事件时间可略早于配置 `start`；样本时间不变。

## 2. 三类故障公式与场景开关

```
event.time = start + jitter(seed, tag)
active(t)  = (t >= event.time && t <= event.time + duration)   // 含两端

SourcePowerDrop:   active 时 source_power_factor = source_drop_factor，否则 1
StageDesync:       active 时 sync_error = sign(seed) * desync_offset，否则 0
ContaminationSpike:active 时 transmission_factor = contamination_spike_factor，否则 1
```

- 事件 `magnitude` 取配置幅值本身（分别为 `source_drop_factor`、`desync_offset`、`contamination_spike_factor`），不含抖动。
- 未启用项严格保持默认值：`source_power_factor=1`、`sync_error=0`、`transmission_factor=1`，三个 active 标志均为 `false`。`desync_offset=0` 时失步位移为 0，不伪造效应。

| 场景枚举 | 生成事件 | 生效字段 |
| --- | --- | --- |
| `None` | 无 | 全部保持默认 |
| `SourcePowerDrop` | `source_drop` | `source_power_factor` + `source_drop_active` |
| `StageDesync` | `stage_desync` | `sync_error` + `desync_active` |
| `ContaminationSpike` | `contamination_spike` | `transmission_factor` + `contamination_spike_active` |
| `Combined` | 三类全部 | 三者可同时生效 |

固定事件 tag 为 `"source_drop"`、`"stage_desync"`、`"contamination_spike"`，同时作为事件 `id`。

## 3. 起始抖动混合与种子复现

扰动只由 `(seed, tag)` 决定，与调用顺序、时钟和其他事件无关：

1. `tag_basis(tag)`：以 `0xcbf29ce484222325` 为基值，逐字节 `hash ^= byte; hash *= 0x100000001b3`（64 位无符号模运算，FNV 风格自写字节折叠）；
2. `event_hash = mix64(tag_basis(tag) ^ (seed * 0x9e3779b97f4a7c15))`，`seed` 为零扩展到 64 位；
3. `mix64(x)`：自写 64 位 avalanche 混合：`x += 0x9e3779b97f4a7c15`；`x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9`；`x = (x ^ (x >> 27)) * 0x94d049bb133111eb`；返回 `x ^ (x >> 31)`；
4. `unit = (event_hash >> 11) / 2^53`，取高 53 位作尾数，`unit ∈ [0, 1)`；
5. `jitter = (2 * unit - 1) * 0.25 * sample_period_tu`，落在 `[-0.25*period, +0.25*period)`；`period=0` 时恒为 0；
6. 失步符号由独立混合通道决定：`mix64(event_hash(seed, "stage_desync") ^ 0xa0761d6478bd642f) & 1`，为 1 取正、为 0 取负；同一 `seed` 下所有失步样本符号一致。

不使用 `<random>` / `random_device`，没有全局可变状态。相同配置与相同 `seed` 产生逐字段相同的 `EuvFaultResult`；换 `seed` 会改变事件时间或失步符号。默认值 `seed=1` 只是教学演示取值。

## 4. 激活窗口与事件排序

- 激活窗口为闭区间 `[event.time, event.time + duration]`，`time == event.time` 与 `time == event.time + duration` 的样本都激活；`duration > 0` 且有限。
- `EuvFaultEvent` 按 `(time, id)` 升序排列：先比较 `time`，相同则按固定 tag 字典序（`contamination_spike` < `source_drop` < `stage_desync`）。事件排序与样本激活判定相互独立。
- `euv_fault_run` 先校验再构造局部结果，最后整体赋值给 `*out`；任何失败路径 `*out` 完全不变。

## 5. 参数来源等级

所有配置字段来源等级均为 `assumption`：`sample_count`、`sample_period_tu`、`source_drop_start`、`source_drop_duration`、`source_drop_factor`、`desync_start`、`desync_duration`、`desync_offset`、`contamination_spike_start`、`contamination_spike_duration`、`contamination_spike_factor`、`seed`。默认值（32、1.0、10.0、5.0、0.60、15.0、5.0、0.50、20.0、4.0、0.60、1u）均为教学演示取值，不对应任何真实设备或工艺条件；不存在实测/机台标定来源宣称。

## 6. 故障脚本 JSON schema

`euv_fault_script_json(config, kind, result)` 生成单行对象，不校验配置合法性，只做描述性导出：

```
{
  "fidelity_level": "teaching_v0.1",
  "source": "assumption",
  "teaching_scale": true,
  "non_engineering_grade": true,
  "scenario": "<kind_name>",
  "seed": <uint32>,
  "sample_count": <size_t>,
  "config": { <上述 12 个配置字段逐项列出> },
  "events": [
    {"id": "<tag>", "time": <double>, "magnitude": <double>, "duration": <double>}
  ]
}
```

- `scenario` 取 `euv_fault_kind_name` 的稳定字符串：`none` / `source_power_drop` / `stage_desync` / `contamination_spike` / `combined`；
- `events` 顺序与 `result.events` 一致，数量与场景一致（`None` 为 0，`Combined` 为 3）；数值以 17 位有效数字输出，非有限值写 `null`；
- 单行无换行，不含任何肯定式精度话术；脚本只描述教学场景，不作为机台输入或回放真值。

## 7. 错误状态

| 情形 | 返回状态 | 输出影响 |
| --- | --- | --- |
| `sample_count < 2` | `InvalidArgument` | 输出不变 |
| `sample_period_tu` 非有限或 `< 0` | `InvalidArgument` | 输出不变 |
| 任一 `start` 非有限或 `< 0` | `InvalidArgument` | 输出不变 |
| 任一 `duration` 非有限或 `<= 0` | `InvalidArgument` | 输出不变 |
| `source_drop_factor` 非有限或不在 `[0, 1]` | `InvalidArgument` | 输出不变 |
| `desync_offset` 非有限或 `< 0` | `InvalidArgument` | 输出不变 |
| `contamination_spike_factor` 非有限或不在 `(0, 1]` | `InvalidArgument` | 输出不变 |
| 未知 `EuvFaultKind` | `InvalidArgument` | 输出不变 |
| 运行期样本时间或事件窗口末端非有限 | `InvalidArgument` | 输出不变 |
| `out` 或 `error` 为空指针 | `InvalidOutput` | 输出不变 |

失败时若 `error` 非空则写人类可读信息，成功时清空 `*error`；不崩溃、不抛异常。`euv_fault_status_name` 的稳定字符串名为 `ok` / `invalid_argument` / `invalid_output`。

## 8. 测试与声明复述

`core/tests/test_faults.cpp` 为独立 main + CHECK 风格，末行输出：

```
test_faults: all checks passed (teaching-scale L0 / non-engineering-grade)
```

覆盖 `None` 全默认、三类单独场景的 active 标志与数值、三类事件 id、`Combined` 三事件排序与同时激活、同 time 按 tag 字典序、同种子逐字段复现与换种子差异、字段有限性与幅值范围、窗口两端包含、脚本 JSON 单行/字段齐全/事件数量/禁用话术、全部非法输入与哨兵输出不变。

本模块及测试均为教学级 L0 / 非工程级实现：验证的是教学假设下的故障开关、确定性、窗口与错误契约，不验证物理模型，不提供工程精度，不声明实测地位。模块不采集、不缓存到外部、不发送客户数据；任何持久化或网络行为都应由上层显式实现。

## 10. 架构师补充对抗验证

架构师独立复验追加脚本级复现样例：同一 `config + seed + kind` 连续运行两次，导出脚本必须**逐字节相同**；仅改变 seed 时脚本必须不同。该样例验证“故障场景可导出脚本”不仅字段齐全，而且脚本本身承载了种子确定性的可复现证据，而不是只检查 JSON 字符串里出现了事件 id。
