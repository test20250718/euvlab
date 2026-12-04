# Timeline v0.1 —— 教学级 L0 / 非工程级时间轴与事件调度

## 0. 范围与声明

- 交付文件：`core/src/dynamics/Timeline.h`、`core/src/dynamics/Timeline.cpp`；验证文件：`core/tests/test_timeline.cpp`。
- 本卡只实现 PR5-01 的固定步长推进、事件队列、稳定排序与确定性重放；不含 PR5-02 及后续卡内容（双台同步、剂量闭环、漂移、故障注入、回放 UI）。
- **教学级 L0 / 非工程级声明**：本模块是教学假设（assumption）模型，仅用于演示时间轴与事件调度的确定性。不声明物理精度等级，不声明实测地位，不承诺数值精度等级，不可用于工程判断。
- **客户数据不上传声明**：本模块只在当前进程内保存调用方传入的 `id` / `payload`，不做网络通信、不写外部存储、不读取系统时钟、不生成随机数；客户数据不上传。
- 自研实现，不引入第三方库，不复制或移植任何外部项目代码。参考只来自本项目已公开代码风格。

## 1. 时间单位与有限性约定

- 时间单位记作 `tu`（timeline unit），是教学抽象时间单位，不绑定真实物理秒；调用方自行解释 `tu` 与业务时间的映射。
- `step`、`current_time`、`event.time`、`end_time` 必须是有限值（`std::isfinite`）。
- `step > 0`；`event.time >= 0`；`end_time >= current_time`。
- 初始 `current_time = 0.0`；默认 `step = 1.0 tu`（教学假设默认值）。显式设置步长必须用 `set_step` 取得错误状态。
- 合法数值范围只受 `double` 有限性限制；不承诺超出教学量级的数值行为。

## 2. 事件结构与稳定排序规则

- `EuvTimelineEvent` 含 `time`、`sequence`、`id`、`payload` 四个字段。
  - `time`：事件计划时间，单位 `tu`，有限且非负。
  - `sequence`：由 `Timeline::enqueue` 在入队成功时单调分配，调用方不得手写。
  - `id`：非空稳定标识；空串是非法输入。
  - `payload`：可选载荷；空串表示无载荷，模块不解析其内容。
- 排序规则：先按 `time` 升序；同一 `time` 按 `sequence`（即插入序）升序。
- 实现使用 `std::upper_bound` 将新事件插入到所有同时间事件之后，不调用 `std::sort`，因此不存在不稳定排序导致的重放差异。
- 源事件集 `source_events_` 与当前待触发队列 `pending_` 都保持同一稳定顺序；`reset()` 直接用 `source_events_` 恢复 `pending_`。

## 3. 触发规则

1. `advance_to(end)` 先校验：`end` 必须有限且 `end >= current_time`；非法则返回 `InvalidEndTime`，不推进、不触发、不改状态。
2. 校验通过后，先处理当前时刻已到期事件，即所有 `time <= current_time` 的 `pending` 事件。这样 `time = 0` 的事件在 `advance_to(0)` 时也会触发。
3. 当 `current_time < end` 时循环推进：令 `remaining = end - current_time`；若 `step < remaining`，则 `current_time += step`；否则令 `current_time = end`。最后一步允许截短，以保证终点精确一致。
4. 每个新边界时刻立即执行 flush：从 `pending` 头部依次取出所有 `time <= current_time` 的事件，按 `(time, sequence)` 顺序追加到 `processed`。
5. 事件写入 `processed` 后仍保留其原始 `time`（计划时间）。实际在哪一个步边界被处理属于 step 相关的运行细节，不写入逻辑 trace。
6. `step_once()` 只走一个未截短的固定步长并 flush，用于逐步推进；它不改变 `step`。
7. 运行中允许再次 `enqueue`：若新事件 `time <= 当前时间`，它会在下一次 `advance_to` / `step_once` 的 flush 阶段被触发，并追加到当前 trace 末尾。步长独立性保证针对“推进开始前一次性入队”的事件集；运行中动态插入由调用方时序决定，不属于该保证范围。

## 4. 步长独立性证明思路

- 定义逻辑 trace `T = [(time, sequence, id, payload), ...]`，即 `processed_events()` 的顺序内容。
- 初始 `pending` 顺序只由 `(time, sequence)` 决定，与 `step` 无关。
- flush 条件 `time <= t_boundary` 随边界单调推进。对任一已入队事件 `e`，只要 `e.time <= end`，无论 `step = 0.1` 还是 `step = 0.25`，都必然存在第一个边界 `b >= e.time` 使其被取出。
- 取出顺序始终等于 `pending` 头部顺序，即 `(time, sequence)` 顺序；截短最后一步只改变边界集合，不改变“第一个 `b >= e.time`”的存在性，也不改变事件相对顺序。
- 因此 `T(step=0.1) == T(step=0.25)`，逐字段相等。测试 `test_step_independence` 用同一事件集分别以 `0.1` 与 `0.25` 推进到 `1.0`，逐项比较 `time` / `sequence` / `id` / `payload`。
- 注意：逻辑结果不包含“实际触发边界时刻”；该值随 step 变化，属于实现细节，不作为验收结果。

## 5. 重放语义

- `source_events_` 保存入队全集（稳定排序后的副本）；`reset()` 保留 `step` 与 `source_events_`，令 `current_time = 0.0`、`pending = source_events_`、`processed` 清空，`next_sequence_` 不回退。
- `replay_to(end)` 等价于 `reset()` + `advance_to(end)`。对同一事件集、同一 `step`、同一 `end`，重放 trace 与首轮逐字段一致。
- 若需换步长重放，先调用 `set_step`，再调用 `replay_to`。测试同时覆盖“同步长 reset 重放”与“`0.1 -> 0.25` 换步长重放”。
- `processed_events()` 表示当前这一轮运行的 trace；`reset()` 会清空它，而不是跨轮累积。

## 6. 错误约定

| 情形 | 返回状态 | 状态影响 |
| --- | --- | --- |
| `set_step` 传入非有限值或 `<= 0` | `InvalidStep` | `step` 保持不变 |
| `enqueue` 传入空 `id` | `EmptyId` | 不入队，不分配 sequence |
| `enqueue` 传入非有限或 `< 0` 的 `time` | `InvalidTime` | 不入队，不分配 sequence |
| `advance_to` 传入非有限或 `< current_time` 的 `end_time` | `InvalidEndTime` | 不推进、不触发 |
| `step_once` 加法溢出（`next` 非有限或不前进） | `InvalidTime` | `current_time` 不变 |
| `replay_to` 传入非有限或 `< 0` 的 `end_time` | `InvalidEndTime` | 不执行 reset |

- 所有失败路径都不崩溃、不抛异常、不产生伪事件；`euv_timeline_status_name` 提供稳定字符串名。

## 7. 状态与可复现

- 全部状态都在 `EuvTimeline` 实例内：`step_`、`current_time_`、`next_sequence_`、`source_events_`、`pending_`、`processed_`。
- 无全局状态、无随机数、无时钟读取、无文件/网络 I/O。
- 同一事件集、同一 `step`、同一 `end`，trace 逐位可复现；`reset()` 后可重放同一事件集。

## 8. 教学级 L0 / 非工程级声明（重复确认）

本模块及其测试均为教学级 L0 / 非工程级实现。它验证的是调度规则的确定性，不验证物理模型、不提供工程精度、不声明实测地位。任何结果都应仅作为教学演示与接口契约检查使用。

## 9. 客户数据不上传声明（重复确认）

模块不采集、不缓存到外部、不发送客户数据；`id` 与 `payload` 只在调用方进程内参与排序与比较。任何导出、持久化或网络行为都应由上层显式实现，本卡不做这些事。

## 10. 架构师补充对抗验证

架构师独立复验时追加三类对抗样例，均只验证既有契约，不放宽任何语义：

1. **浮点边界步长独立性**：事件时间为 `0.60 / 0.90 / 1.20 / 1.50`，先以 `step=0.3` 推进到 `2.0`，再换 `step=0.7` 重放到同一终点。`0.3` 累加会出现 `0.899999...`，使 `0.90` 事件延后一个边界触发，但逻辑 trace 仍必须逐字段一致。该样例验证“步长变化只改变实际触发边界，不改变 trace”。
2. **非法入队不消耗 sequence**：合法事件 `first`、`second` 之间插入空 `id` 与 `NaN` 时间两次失败入队，`second` 的 `sequence` 必须仍为 `1`，不得因失败分配变成 `3`。该样例验证失败路径无副作用。
3. **`step_once` 溢出保持时间**：`step=DBL_MAX` 时首次 `step_once` 成功，第二次因 `next` 非有限返回 `InvalidTime`，`current_time` 必须仍为 `DBL_MAX`，`processed` 不得新增事件。该样例验证运行时边界失败不伪造推进。

三类补充样例均写入 `core/tests/test_timeline.cpp`，与执行者原有测试共同构成 PR5-01 的步长独立性、稳定排序与失败语义证据。

## 11. 与 PR5-06 UI 回放的接线

PR5-06 的 `scenario` 命令复用 PR5-01 的 `EuvTimeline`，不修改本卡任何契约：
`set_step` 取 `sample_period_tu`，每个故障事件用 `enqueue(id, time, id)` 入队，
`replay_to((sample_count - 1) * sample_period_tu)` 产生 `processed_events` 与
`pending_count`。事件仍按 `(time, sequence)` 稳定排序，负时间事件仍在入队前被拒绝。
UI 只消费结果 JSON，不重新实现调度；回放一致性以真实 CLI 归档
`data/examples/cli_outputs/scenario_combined.json` 为基准。详见
`docs/dynamics/timeline_ui_v0.1.md` 与 `ADR-11-scenario-command-变更说明.md`。
本接线仍是教学级 L0 / 非工程级；`tu` 不绑定物理秒；客户数据不上传。
