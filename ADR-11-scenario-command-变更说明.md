# ADR-11：`scenario` 命令变更说明（PR5-06 时间轴回放 UI）

## 1. 变更来源与范围

- `scenario` 命令不是新增命令：`实现规划-v0.1.md` §3.3 命令协议表已列出
  `{"cmd":"scenario","fault":"source_power_drop"}`（故障注入，PR5）。本卡只把该行协议的
  JSON schema 激活为可执行实现，供 PR5-06 时间轴回放 UI 使用。
- 只做本一张卡：不改 PR5-07，不改 PR5-01 的 `EuvTimeline` 契约，不改 PR5-02~05 的
  双台同步 / 剂量闭环 / 漂移 / 故障注入模块。
- **冻结契约不变**：不修改 `core/include/euv/api.h` 中任何 C ABI 函数签名，不修改
  `EuvField` 结构，不新增/修改 `euv_exec` 等函数签名。变更只增加命令名 `"scenario"`
  与 `euv_exec` 的 JSON 请求/响应协议。
- 核心实现全部自研；参考项目 latticeKernel 只用于通用架构思路，不复制任何代码、
  文件、着色器或数据结构。
- **教学级 L0 / 非工程级声明**：`scenario` 的故障与时间轴结果均为教学假设
  （`source="assumption"`）模型的演示输出；不声明物理精度等级，不声明实测地位，
  不承诺数值精度等级，不可用于工程判断或流片决策。时间单位 `tu` 是教学抽象单位，
  不绑定物理秒。客户数据不上传。

## 2. 请求 schema

```json
{
  "cmd": "scenario",
  "fault": "none|source_power_drop|stage_desync|contamination_spike|combined",
  "config": {
    "sample_count": 32,
    "sample_period_tu": 1.0,
    "source_drop_start": 10.0,
    "source_drop_duration": 5.0,
    "source_drop_factor": 0.60,
    "desync_start": 15.0,
    "desync_duration": 5.0,
    "desync_offset": 0.50,
    "contamination_spike_start": 20.0,
    "contamination_spike_duration": 4.0,
    "contamination_spike_factor": 0.60,
    "seed": 1
  }
}
```

- `fault` 必填，且必须是五个稳定字符串之一；其他字符串（包括 `unknown`、大小写变体）拒绝。
- `config` 可省略；省略的字段使用 `EuvFaultConfig` 的默认值。提供 `config` 时必须是 JSON 对象。
- 严格类型校验：整数字段必须是 JSON 整数，浮点字段必须是 JSON 数字且有限；
  类型不符、非有限值、越界、`sample_count` 不在 `[2, 4096]`、
  `sample_period_tu <= 0` 一律返回 `EUV_ERR_INVALID_ARG` 并写入可读
  `last_error`，不静默回退。`sample_period_tu` 要求正步长，因为回放时间轴要求
  `step > 0`；`sample_count` 上限是 UI 回放的结果体积与内存保护边界，
  不改变 PR5-05 `Faults` 模块自身契约。
- 任一故障事件的 `time < 0` 时返回 `EUV_ERR_INVALID_ARG`，错误文本明确说明
  “回放时间轴要求事件时间非负”；`EuvTimeline` 不接受负时间。

## 3. 响应 schema（envelope `result` 对象）

```json
{
  "status": "ok",
  "fidelity_level": "teaching_v0.1",
  "teaching_scale": true,
  "non_engineering_grade": true,
  "scenario": "combined",
  "seed": 1,
  "sample_count": 32,
  "sample_period_tu": 1.0,
  "end_time": 31.0,
  "events": [{"id":"source_drop","time":0.0,"magnitude":0.6,"duration":5.0}],
  "samples": [{"time":0.0,"source_power_factor":1.0,"sync_error":0.0,
                "transmission_factor":1.0,"source_drop_active":false,
                "desync_active":false,"contamination_spike_active":false}],
  "timeline": {"step_tu":1.0,"end_time":31.0,
               "processed_events":[{"id":"source_drop","time":0.0,
                                    "sequence":0,"payload":"source_drop"}],
               "pending_count":0},
  "script": "<euv_fault_script_json 的返回值，作为已转义的 JSON 字符串>",
  "notes": ["教学级 L0 / 非工程级：..."]
}
```

- 数值用 17 位有效数字序列化；布尔用 `true` / `false`。
- `events` 顺序与 `EuvFaultResult.events` 完全一致；`timeline.processed_events`
  顺序由 `EuvTimeline::replay_to` 决定（按 `time, sequence` 稳定排序）。
- `notes` 为固定教学级提示，不含肯定式精度话术；envelope 的 `notes` 同样携带该提示。
- `scenario` 不调用 `euv_field`，不改变 `euv_field` 语义，不导出场快照。

## 4. 错误约定

| 情形 | 返回 | 输出 |
| --- | --- | --- |
| JSON 无法解析 / `cmd` 缺失 | `EUV_ERR_INVALID_ARG` | `ok=false`，无 `result` 对象 |
| `fault` 缺失、非字符串或未知值 | `EUV_ERR_INVALID_ARG` | 同上，`last_error` 可读 |
| `config` 非对象、字段类型错、非有限数、越界 | `EUV_ERR_INVALID_ARG` | 同上，不静默回退 |
| `sample_count` 不在 `[2, 4096]` / `sample_period_tu <= 0` | `EUV_ERR_INVALID_ARG` | 同上 |
| 故障事件时间为负 | `EUV_ERR_INVALID_ARG` | 同上，说明回放时间轴要求事件时间非负 |
| 内部异常 | `EUV_ERR_INTERNAL` | 同上 |

## 5. 影响范围

- **CLI**：新增 `euvcli scenario --fault <...> [--script <path>] [--seed <uint32>]
  [--sample-count <n>] [--period <tu>]`；`--script` 的 JSON 对象作为 `config` 原样嵌入，
  顶层覆盖字段优先；退出码 0/2/3/4 语义不变。已有命令行为不变。
- **UI**：新增 `ui/src/panels/timeline.rs` 与可折叠面板“时间轴回放（PR5-06）”；
  `JobKind::Scenario` 走既有 `TaskQueue` 的 `Completed/Failed/Cancelled` 事件，
  不新增 `WorkerEvent` 变体，不取场快照。
- **测试**：新增 `core/tests/test_scenario_command.cpp`（C++，已纳入 CMake `EUVLAB_TESTS`
  与 `scripts/build_msvc.ps1` 的 `$testNames`）；新增 UI 纯逻辑单测和真实 CLI 归档
  fixture 一致性测试。
- **文档**：本 ADR、`docs/dynamics/timeline_ui_v0.1.md`，并在
  `docs/dynamics/timeline_v0.1.md` 末尾追加“与 PR5-06 UI 回放的接线”一节。
