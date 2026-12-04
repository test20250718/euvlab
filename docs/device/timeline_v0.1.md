# PR6-05 · 液滴/脉冲时序与故障联动 v0.1

> 固定声明：**教学级 L0 / 非工程级**。本模块只在前视图 **XZ** 平面上，对 PR6-03 布局与 PR6-04 追迹结果做确定性的教学时序推进；**不接真实机台参数**，**不声明物理精度**，**不宣称工程级、可流片或绝对精度**。故障语义仅是教学联动，**不替代 PR5 的故障统计模型**（PR5 仍负责其自身的统计指标与配置校验）。

## 1. 单位、边界与依赖

- `du` 是纯教学长度单位，**不绑定 nm/m**；`tu` 是纯教学抽象时间单位，**不绑定物理秒**，不代表任何真实采样率或机台节拍。
- 平面固定 XZ：`x` 水平、`z` 竖直，观察方向沿 Y；不引入 Y 维运动。
- 实现：`core/src/device/DeviceTimeline.{h,cpp}`；测试：`core/tests/test_device_timeline.cpp`。
- 依赖：复用 PR6-03 的 `EuvDeviceLayout` / 10 个固定组件 id 与 PR6-04 的 `EuvDeviceTraceResult`；不重新追迹、不改变光线折线、不注册命令、不改 C ABI、不改 `EuvField`、不修改 `Session.cpp`。
- 不使用 `<random>`、时钟、全局可变状态；相同输入逐字段、逐字节可复现。

## 2. 接口

```cpp
struct EuvDeviceAnimation {
    double droplet_z_du = 0.0;       // 锡滴当前 Z（教学标记点），单位 du
    double laser_phase = 0.0;        // [0,1) 激光脉冲相位
    bool laser_pulse_on = false;     // 相位是否处于脉冲窗口
    double stage_offset_x_du = 0.0;  // 平台 X 偏移（时间基线 + 故障附加），du
    double intensity_factor = 1.0;   // 教学相对强度因子 [0,1]
    std::string fault = "none";      // 五个故障枚举之一
};

struct EuvDeviceTimelineConfig { /* 见第 5 节，全部系数有限非负 */ };

bool euv_device_apply_timeline(double time_tu,
                               std::uint32_t seed,
                               const std::string& fault,
                               EuvDeviceLayout* layout,
                               EuvDeviceTraceResult* trace,
                               EuvDeviceAnimation* animation,
                               std::string* error);

bool euv_device_apply_timeline_ex(double time_tu,
                                  std::uint32_t seed,
                                  const std::string& fault,
                                  const EuvDeviceTimelineConfig* config,
                                  EuvDeviceLayout* layout,
                                  EuvDeviceTraceResult* trace,
                                  EuvDeviceAnimation* animation,
                                  std::string* error);

std::string euv_device_animation_to_json(const EuvDeviceAnimation& animation);
```

- `time_tu` 必须有限且 `>= 0`；`fault` 必须恰为 `none`、`source_power_drop`、`stage_desync`、`contamination_spike`、`combined` 之一（大小写敏感）。非法输入返回 `false`、写可读中文 `error`，且**不写任何输出参数**（`layout`、`trace`、`animation` 保持调用前状态）；成功时清空 `error`。
- `layout`、`trace`、`animation` 三个输出指针都必须非空；`error` 可为空指针（表示不接收原因）。
- 所有校验完成后才一次性写回，失败路径不产生部分结果。
- `euv_device_apply_timeline` 等价于 `euv_device_apply_timeline_ex(..., nullptr, ...)`，即使用表 1 的默认系数；`_ex` 供显式验证零周期/零系数边界，不改变组件拓扑。
- 原地修改范围：`layout` 中**仅 `stage` 组件的折线 X 坐标**整体平移；`trace` 中**仅 `rays[].intensity` 与 `hits[].intensity`** 按因子缩放并钳到 `[0,1]`。`throughput` / `uniformity` 是基于命中计数的相对量，**不随强度缩放改变**。`none` 的因子恰为 `1.0`，实现完全跳过缩放，强度与输入**逐位相同**。
- 组件数量、id、kind、每个组件的折线点数在所有 fault 下都与 `none` 一致；故障只改变位置与相对亮度，不改拓扑。锡滴 Z 是动画标记量（`animation.droplet_z_du`），不写入 `droplet_stream` 折线；激光相位同理，`laser_beam` 折线不变。
- **一次性施加语义**：本函数按"对一份新构建的 layout/trace 施加一次"设计；重复对同一份已施加过的状态调用会再次平移 stage、再次缩放强度。调用方（PR6-06）每次请求都应重新构建布局与追迹结果后再调用。

## 3. 采样索引与自写混合

以默认锡滴周期 `P = 2.0 tu` 作为统一采样时钟：

```
raw          = time_tu / P                    // P=0 时 raw=0
sample_index = floor(raw) + 1                 // P=0 时固定为 1
frac         = raw - floor(raw)               // ∈ [0,1)，P=0 时为 0
```

超过 `4e18` 的 `floor(raw)` 被钳位到 `4e18`，避免 `uint64_t` 溢出；`time_tu` 极大时相位退化为 0，仍保证有限、可复现。

自写 64 位混合（FNV-1a + splitmix64 风格常量，代码自研，无第三方随机库）：

```
g        = 0x9e3779b97f4a7c15
mix64(x) : x += g
           x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9
           x = (x ^ (x >> 27)) * 0x94d049bb133111eb
           return x ^ (x >> 31)

H(seed, index, tag) = mix64( FNV1a(tag) ^ (seed * g) ^ mix64(index) )
unit(...)           = (H >> 11) / 2^53        // ∈ [0,1)
J(...)              = (1-frac)*unit(index) + frac*unit(index+1)
```

`J` 在相邻样本间线性插值，避免抖动在样本边界跳变。通道 tag 固定为 `droplet`、`laser`、`source_power_drop`、`contamination_spike`、`stage_desync_sign`、`stage_desync_magnitude`，通道之间互不相干；所有通道只依赖 `(seed, sample_index)`，换 `seed` 至少改变一个动画字段。

## 4. 动画公式（默认值）

| 量 | 公式 | 说明 |
| --- | --- | --- |
| 锡滴 Z | `z = clamp(70*(1-2*frac) + (J_droplet-0.5)*4, -70, 70)` du | 锯齿下降的教学标记；周期/抖动为 0 时位置固定 |
| 激光相位 | `phase = fract(time_tu/0.5 + (J_laser-0.5)*0.02)` | `fract(x)=x-floor(x) ∈ [0,1)` |
| 脉冲开关 | `laser_pulse_on = phase < 0.12` | 占空比 12%，仅教学示意 |
| 平台时间基线 | `B = 2*sin(2*pi*time_tu/4)` du | 所有 fault 下相同，与故障效应明确区分 |
| 平台总偏移 | `stage_offset_x_du = B + S` | `S` 为故障附加，见第 5 节 |

## 5. 五个 fault 的具体数值与语义

表 1：默认系数（全部为教学假设，不是机台真值）

| 字段 | 默认值 | 含义 |
| --- | --- | --- |
| `droplet_period_tu` | 2.0 | 锡滴 Z 循环周期（tu） |
| `droplet_span_du` | 70.0 | 锡滴 Z 半幅（du） |
| `droplet_jitter_du` | 4.0 | 按样本混合的 Z 抖动半幅（du） |
| `laser_period_tu` | 0.5 | 激光相位周期（tu） |
| `laser_phase_jitter` | 0.02 | 相位抖动半幅 |
| `laser_pulse_window` | 0.12 | 脉冲窗口占空比，上限 1 |
| `stage_period_tu` | 4.0 | 平台基线运动周期（tu） |
| `stage_baseline_amplitude_du` | 2.0 | 平台时间基线幅度（du） |
| `stage_desync_amplitude_du` | 2.25 | 失步附加偏移上限（du） |
| `source_drop_strength` | 0.45 | 光源功率下降强度，上限 1 |
| `contamination_strength` | 0.35 | 污染尖峰强度，上限 1 |

强度因子：

```
Fs = 1 - 0.45*(0.5 + 0.5*J_source)        // ∈ (0.55, 0.775]，仅 source_power_drop / combined
Fc = 1 - 0.35*(0.4 + 0.6*J_contamination)  // ∈ (0.65, 0.86] ，仅 contamination_spike / combined
factor = clamp01(Fs * Fc)                  // combined 时相乘，其余按启用项取乘积
```

失步附加偏移：

```
sign = (H(seed, sample_index, "stage_desync_sign") & 1) ? +1 : -1
S    = sign * 2.25 * (0.5 + 0.5*unit(seed, sample_index, "stage_desync_magnitude"))
                                                        // 幅值 ∈ [1.125, 2.25) du
```

| fault | 强度效应 | 平台效应 | 说明 |
| --- | --- | --- | --- |
| `none` | `factor = 1.0`，完全不缩放 | `S = 0`，仅时间基线 `B` | 无故障附加偏移与衰减；时间基线运动仍允许 |
| `source_power_drop` | `factor = Fs < 1` | `S = 0` | 命中/光线强度下降，平台与 `none` 一致 |
| `stage_desync` | `factor = 1.0` | `S ≠ 0`，幅值 `>= 1.125 du` | 平台 X 相对 `none` 偏移，强度不变 |
| `contamination_spike` | `factor = Fc < 1` | `S = 0` | 强度衰减，平台与 `none` 一致 |
| `combined` | `factor = Fs*Fc < min(Fs,Fc)` | `S ≠ 0` | 三种效应同时生效 |

所有 fault 下 `droplet_z_du`、`laser_phase`、`laser_pulse_on` 的时间基线规律完全相同；故障只影响强度因子与平台附加偏移。

## 6. 动画 JSON schema

`euv_device_animation_to_json()` 输出紧凑对象（键名由 `nlohmann::json` 排序，顺序固定，逐字节可复现）：

```json
{
  "fidelity_level": "teaching_v0.1",
  "droplet_z_du": 0.0,
  "fault": "none",
  "intensity_factor": 1.0,
  "laser_phase": 0.0,
  "laser_pulse_on": false,
  "stage_offset_x_du": 0.0
}
```

字段类型：`fidelity_level` / `fault` 为字符串；`droplet_z_du` / `laser_phase` / `stage_offset_x_du` / `intensity_factor` 为 JSON 数值；`laser_pulse_on` 为 JSON 布尔。约束：`laser_phase ∈ [0,1)`、`intensity_factor ∈ [0,1]`，其余数值有限。该 JSON 独立于 `euv_device_trace_to_json()`，供后续命令组装与 UI 播放使用；本卡不注册命令、不实现 UI。

## 7. 零周期 / 零系数边界

`_ex` 接受的 `EuvDeviceTimelineConfig` 所有字段必须是**有限非负数**；`laser_pulse_window`、`source_drop_strength`、`contamination_strength` 另有上限 1。周期或系数为 0 时对应效应**关闭**，即使故障开关打开也不得伪造故障：

- 任一周期为 0：不执行除法，`sample_index = 1`、`frac = 0`；该周期驱动的位置/相位固定，不除零、不回退到非零默认值。
- `source_drop_strength = 0` 或 `contamination_strength = 0`：对应因子保持 `1.0`，不产生强度衰减。
- `stage_desync_amplitude_du = 0`：故障附加偏移恰为 `0`，平台只剩时间基线。
- `droplet_span_du = 0`、`droplet_jitter_du = 0`、`stage_baseline_amplitude_du = 0`、`laser_phase_jitter = 0`：对应运动/抖动关闭。

## 8. 边界声明

- 仅前视图 XZ；`du` / `tu` 都是教学抽象单位，`tu` **不绑定物理秒**。
- 教学级 L0 / 非工程级；不接真实机台参数，不声明物理精度，不宣称工程级、可流片或绝对精度。
- 故障是教学联动，**不替代 PR5 的统计模型**；PR5 的确定性抖动通道与本模块独立，本模块不直接依赖 PR5 的类。
- 不注册命令、不实现 CLI/UI、不改 PR0–PR5 既有命令语义。
- 架构师对抗验证：`test_extreme_boundaries` 用 3 个极端 seed × 5 个时间量级（含 `1e30`）× 5 个 fault 验证字段有限、区间合法、拓扑不变；再用强度上限 1 的 `combined` 验证因子压到 0 时仍无 NaN/inf；并验证调用顺序独立性，以及五个 fault 下锡滴/激光时间基线一致。
