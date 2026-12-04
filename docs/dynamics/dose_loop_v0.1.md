# DoseLoop v0.1 —— 教学级 L0 / 非工程级剂量闭环统计

## 0. 范围与声明

- 交付文件：`core/src/dynamics/DoseLoop.h`、`core/src/dynamics/DoseLoop.cpp`；验证文件：`core/tests/test_dose_loop.cpp`。
- 本卡只实现脉冲剂量积分、确定性相对扰动与反馈调整，并在确定性扰动下比较剂量误差。不修改 PR5-01 时间轴与 PR5-02 双台同步，不含源功率波动、污染、热漂移、故障注入与回放 UI。
- **教学级 L0 / 非工程级声明**：剂量单位、扰动幅度与反馈增益都是教学假设（`source="assumption"`），**不是机台真值**。本模块不声明物理精度等级，不声明实测地位，不承诺数值精度等级，不可用于工程判断或流片决策。JSON 固定写入 `fidelity_level="teaching_v0.1"`、`teaching_scale=true`、`non_engineering_grade=true` 以表明这一点。测试中“闭环误差小于开环基线”只证明**选定教学场景下反馈方向正确**，不是工程精度承诺。
- **客户数据不上传声明**：模块只在调用方进程内处理传入的配置；不做网络通信、不写外部存储、不读系统时钟、不使用随机数库；客户数据不上传。
- 自研实现，不引入第三方库，不复制或移植任何外部项目代码；无全局可变状态，同一配置与种子可复现。

## 1. 剂量单位与符号约定

- 剂量使用**教学抽象剂量单位**，不绑定任何真实物理剂量或曝光量；时间单位 `tu`（timeline unit）与 PR5-01 时间轴对齐，为教学抽象时间单位，不绑定真实物理秒。调用方自行解释它们与业务量的映射。
- `target_dose` 是**整段脉冲序列的总目标剂量**，`nominal_pulse_dose = target_dose / pulse_count` 是单脉冲名义剂量。
- **符号约定（务必注意）**：`dose_error = target_dose - accumulated_dose`。**正值表示欠剂量**（累积不足），反馈应增加下一脉冲命令；**负值表示过剂量**（累积超出），反馈应减小下一脉冲命令。这个符号在本模块中始终一致，`sample.dose_error` 与最终误差都按此定义。
- `feedback_correction = commanded_pulse_dose - nominal_pulse_dose`，正值表示相对名义剂量的加码，负值表示减码；`i=0` 时恒为 0。

## 2. 扰动与反馈公式

第 `i` 个脉冲（`i` 从 0 开始）严格按以下顺序计算：

```
nominal              = target_dose / pulse_count
time(i)              = i * pulse_period_tu
disturbance(i)       = disturbance_factor(seed, i) * disturbance_amplitude
actual(i)            = commanded(i) * (1 + disturbance(i))
accumulated(i)       = accumulated(i-1) + actual(i)
dose_error(i)        = target_dose - accumulated(i)
```

指令剂量分两段：

```
i == 0 :  commanded = nominal,  feedback_correction = 0
i >  0 :  remaining = pulse_count - i
          schedule_error = nominal * i - accumulated(i-1)
          commanded = nominal + feedback_gain * schedule_error / remaining
          commanded = max(commanded, 0)            // clamp 到 >= 0
          feedback_correction = commanded - nominal
```

- `disturbance_factor(seed, i) ∈ [-1, 1)`，故 `disturbance(i) ∈ [-disturbance_amplitude, +disturbance_amplitude)`；因 `disturbance_amplitude < 1`，恒有 `1 + disturbance(i) > 0`，配合 `commanded >= 0` 可得 `actual(i) >= 0`，累积剂量因此单调不减。
- `feedback_gain = 0` 为开环基线：反馈项为零，每个脉冲都按名义剂量（或仅受扰动缩放）执行。
- **反馈源为何不是 `dose_error`**：`dose_error = target - accumulated` 在序列未打完时天然包含“剩余脉冲的名义剂量”，若直接反馈会让 `feedback_gain > 0` 在无扰动时系统性过剂量。因此反馈使用 `schedule_error = nominal * i - accumulated(i-1)`：它只衡量“截至当前相对名义进度表落后/超前多少”，正值表示落后进度，应增大下一脉冲命令。`sample.dose_error` 仍保留 `target - accumulated` 的展示语义，不参与反馈递推。
- 这是教学闭环控制律的修正版：无扰动时误差恒为 0、命令恒为名义剂量；有扰动时反馈只分摊已发生的进度误差。它仍不声明工程精度，也不代表真实机台的控制律。

## 3. 收敛判据

```
final_dose      = accumulated(pulse_count - 1)
final_abs_error = |target_dose - final_dose|
final_rel_error = final_abs_error / target_dose
converged       = final_rel_error <= convergence_tolerance
```

`convergence_tolerance` 是相对剂量误差阈值（`> 0`），默认 `0.01`。`converged` 只表示教学模型在该阈值下的判定结果，不代表任何工程或实测意义上的“达标”。

## 4. 固定种子约定与可复现

扰动仅由 `(seed, pulse_index)` 决定，与调用顺序、时钟和其他调用无关：

1. `mixed_index = mix64(index + 0x9e3779b97f4a7c15ULL)`；
2. `hash = mix64(mixed_index ^ seed)`；
3. `mix64` 是自写 64 位 avalanche 混合：`x += 0x9e3779b97f4a7c15`；`x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9`；`x = (x ^ (x >> 27)) * 0x94d049bb133111eb`；返回 `x ^ (x >> 31)`（全部为无符号 64 位模运算）；
4. `unit = (hash >> 11) / 2^53`，取高 53 位作尾数，得到 `unit ∈ [0, 1)`；
5. `disturbance_factor = 2 * unit - 1 ∈ [-1, 1)`。

不使用 `<random>` / `random_device`，没有全局可变状态。同一配置与同一个 `seed` 产生逐字段相同的 `EuvDoseLoopResult`（测试用 `==` 逐字段比对）；改变 `seed` 会使混合输出位大范围改变，从而让实际脉冲剂量变化。函数之间没有共享状态，中途以其他 `seed` 调用不会污染后续同种子调用。

## 5. 错误状态

| 情形 | 返回状态 | 输出影响 |
| --- | --- | --- |
| `target_dose` 非有限或 `<= 0` | `InvalidArgument` | 输出不变 |
| `pulse_count < 2` | `InvalidArgument` | 输出不变 |
| `pulse_period_tu` 非有限或 `< 0` | `InvalidArgument` | 输出不变 |
| `disturbance_amplitude` 非有限或不在 `[0, 1)` | `InvalidArgument` | 输出不变 |
| `feedback_gain` 非有限或不在 `[0, 1]` | `InvalidArgument` | 输出不变 |
| `convergence_tolerance` 非有限或 `<= 0` | `InvalidArgument` | 输出不变 |
| 运行期 `time` / `commanded` / `actual` / `accumulated` / `dose_error` 出现非有限（如 `pulse_period_tu=DBL_MAX, pulse_count=3` 时 `time = 2 * DBL_MAX` 溢出） | `Diverged` | 输出不变 |
| `out` 或 `error` 为空指针 | `InvalidOutput` | 输出不变 |

全部校验都在写入前完成；任何失败路径都写人类可读的 `error` 字符串，不崩溃、不抛异常，且 `*out` 完全不变。成功时覆盖 `*out` 并清空 `*error`。`euv_dose_loop_status_name` 给出稳定字符串名：`ok` / `invalid_argument` / `invalid_output` / `diverged`。

## 6. JSON 序列化

`euv_dose_loop_result_json` 生成单行对象，含：`fidelity_level="teaching_v0.1"`、`source="assumption"`、`teaching_scale=true`、`non_engineering_grade=true`、`pulse_count`、`final_dose`、`final_abs_error`、`final_rel_error`、`converged`。数值以 17 位有效数字输出；不含“真值”“可流片”“绝对精度”等肯定式宣称。

## 7. 测试覆盖与教学场景说明

`core/tests/test_dose_loop.cpp` 为独立 main + CHECK 风格，末行输出：

```
test_dose_loop: all checks passed (teaching-scale L0 / non-engineering-grade)
```

覆盖内容：

- **无扰动精确性**：`disturbance_amplitude=0, feedback_gain=0.8` 时 `final_dose` 与目标在 `1e-12` 内，`converged=true`（进度误差恒为 0，逐脉冲名义剂量使累积精确达到目标），验证修正后的反馈不会系统性过剂量。
- **收敛趋势方向**：同一 `seed`、同一扰动序列下，比较 `feedback_gain=0.8` 与开环基线 `feedback_gain=0` 的 `final_abs_error`。测试采用 `disturbance_amplitude=0.05, seed=1, pulse_count=30` 的教学场景，闭环误差小于开环；这只证明反馈方向正确，不承诺工程精度。
- **固定种子复现**：同 seed 两次运行逐字段相同；中间插入不同 seed 调用不影响后续结果；换 seed 至少一个 `actual_pulse_dose` 不同。
- **样本不变量**：所有字段有限、剂量单调累积、`commanded >= 0`、`time = i * pulse_period_tu`、`dose_error` 与 `feedback_correction` 的定义一致。
- **JSON 契约**：必需字段齐全、单行、无禁用肯定式话术（按 UTF-8 字节比对）。
- **失败语义**：各非法输入路径状态正确且哨兵输出不变；`pulse_period_tu=DBL_MAX, pulse_count=3` 触发 `Diverged` 且输出不变。

## 8. 教学级 L0 / 非工程级声明（重复确认）

本模块及其测试均为教学级 L0 / 非工程级实现。它验证的是教学假设下的剂量积分、反馈符号、确定性与错误契约，不验证物理模型、不提供工程精度、不声明实测地位。任何结果只用于教学演示与接口契约检查。

## 9. 客户数据不上传声明（重复确认）

模块不采集、不缓存到外部、不发送客户数据；传入的配置只在当前进程内参与计算。任何导出、持久化或网络行为都应由上层显式实现，本卡不做这些事。

## 10. 架构师修正记录

执行者如实报告：按最初派发的字面公式直接以 `dose_error = target - accumulated` 反馈，会在 `feedback_gain > 0` 且无扰动时系统性过剂量（该误差在未打完时包含剩余脉冲名义剂量）。架构师独立审计确认这是机理错误，不能作为教学 demo 的闭环控制律接受。

修正：反馈源改为 `schedule_error = nominal * i - accumulated(i-1)`，即相对名义进度表的累计误差；`sample.dose_error` 仍保持展示语义 `target - accumulated`，但不参与反馈。修正后：

- 无扰动且 `gain=0.8` 时，最终剂量精确等于目标，反馈修正恒为 0；
- 有扰动时，闭环最终误差小于同种子开环基线，趋势方向正确；
- 固定种子仍逐字段复现，所有失败路径仍保证输出不变。

这不是放宽验收阈值，而是改正反馈源的物理/控制含义；文档与测试已同步更新。
