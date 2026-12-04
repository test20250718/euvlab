# Timeline UI v0.1 —— PR5-06 时间轴回放（教学级 L0 / 非工程级）

## 0. 固定声明

- **教学级 L0 / 非工程级**：故障注入与时间轴回放均为教学假设
  （`source="assumption"`）模型；不声明物理精度等级，不声明实测地位，
  不承诺数值精度等级，不可用于工程判断或流片决策。
- 时间单位 `tu` 是教学抽象单位，**不绑定物理秒**；回放步长要求 `> 0`。
- **客户数据不上传**：内核与 UI 只在当前进程内处理请求/结果；无网络上传。
- 自研实现；参考项目 latticeKernel 仅用于通用架构思路，未复制代码、文件、
  着色器或数据结构。冻结 C ABI 与 `EuvField` 未改；`scenario` 不取场快照。

## 1. 命令与 schema

CLI：

```
euvcli scenario --fault <none|source_power_drop|stage_desync|contamination_spike|combined>
                [--script <path>] [--seed <uint32>] [--sample-count <n>] [--period <tu>]
```

- `--script <path>` 读取一个 JSON 对象，原样作为 `scenario.config`；
  `--seed` / `--sample-count` / `--period` 覆盖同名字段。
- 退出码：0 成功，2 用法错误，3 输入文件错误，4 内核错误。
- `config` 可省略；字段严格类型校验，非有限数/越界/类型错均返回
  `EUV_ERR_INVALID_ARG`，不静默回退。`sample_count` 限定在 `[2, 4096]`，
  这是 UI 回放的结果体积与内存保护边界，不改变 PR5-05 `Faults` 模块契约。

内核请求/响应完整 schema 见仓库根目录 `ADR-11-scenario-command-变更说明.md`。
结果核心字段：`events`（与 `EuvFaultResult.events` 同序）、`samples`（按采样时间）、
`timeline.processed_events`（由 `EuvTimeline::replay_to` 按 `(time, sequence)` 稳定排序）、
`script`（`euv_fault_script_json` 返回的字符串）、`notes`（固定教学级提示）。

## 2. UI 控件语义

- 故障类型 ComboBox：五个稳定字符串，默认 `combined`。
- `seed` / `sample_count` / `period (tu)`：请求参数；`period` 必须为正。
- “加载回放”：按 `JobKind::Scenario` 提交 `JobRequest`，走既有 `TaskQueue`
  的 `Completed/Failed/Cancelled` 终态，不新增 `WorkerEvent` 变体。
- “播放/暂停”与 `advance(dt)`：到 `end_time` 自动暂停；重新播放从 0 开始。
- “上一步/下一步”：按 `timeline.step_tu` 定位并夹到 `[0, end_time]`。
- 时间 Slider：手动 seek，拖动时暂停播放并清除上一次事件定位，避免显示与
  当前时间不符的故障标记；当前 sample 显示源功率因子、失步误差、透过率与
  三个 active 标志。
- 事件列表：点击任一行调用 `select_event(index)`，把 `current_time` 设为
  `event.time`，并显示该事件 `id / time / magnitude / duration`；这是故障点
  定位方法。`timeline.processed_events` 的 `sequence` 单独展示，顺序由内核 trace 决定。
- 界面固定展示“教学级 L0 / 非工程级”声明。

## 3. 回放一致性验收

1. 构建后运行 `euvcli scenario --fault combined`，stdout 原样归档到
   `data/examples/cli_outputs/scenario_combined.json`；`--fault none` 归档到
   `scenario_none.json`。两个归档均必须是真实 CLI 输出且 JSON 可解析。
2. 设置 `EUV_DLL_PATH` 指向真实 DLL 后运行 `cargo test`：
   `timeline_replay_matches_cli_fixture` 用 `EuvKernel::load` + `session()` +
   `exec({"cmd":"scenario","fault":"combined"})` 取得内核结果，与归档逐字段比较
   `events` / `samples` / `timeline` / `script`。
3. UI 侧 `parse_scenario_json` 解析内核结果，断言 events 数量为 3、id 集合为
   `source_drop` / `stage_desync` / `contamination_spike`，并验证
   `TimelineView::select_event(0)` 后 `current_time` 等于第一个事件时间。
4. 未设置 `EUV_DLL_PATH` 时该 fixture 测试打印跳过并返回；纯逻辑单测仍全部运行。

## 4. 边界与错误约定

- `fault` 必填且必须是五个稳定字符串之一；`config` 非对象、字段类型错、
  非有限值、越界、`sample_count` 不在 `[2, 4096]`、`sample_period_tu <= 0`
  均返回 `EUV_ERR_INVALID_ARG`。
- 事件时间非负：若故障抖动导致事件 `time < 0`，命令拒绝回放并给出可读错误；
  PR5-01 的 `EuvTimeline` 契约未改。
- 失败响应只有 `ok=false` 与 `error`，不产生 `result` 对象；UI 保留旧回放数据
  并在面板显示错误。
