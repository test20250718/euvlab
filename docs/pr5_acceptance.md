# PR5 集成验收报告

> 教学级 L0 / 非工程级。本报告记录 PR5「动态行为与时间轴」的阶段验收结果、证据与诚实边界。所有结果来自本机真实构建与运行，参数与时间为教学假设（source=assumption），tu 不绑定物理秒；不把演示结果解释为工程级能力。

验收脚本：`scripts/acceptance_pr5.ps1`（ASCII-only，PowerShell 5.1，五项显式 PASS/FAIL，全部通过才输出 `PR5 ACCEPTANCE: PASS` 并 exit 0）。脚本源码只写系统临时目录，不改 core/ui/CMake/Cargo/任务卡；非 ASCII 文件名由 Unicode code points 在运行时构造。

本机复跑结果：

```text
PASS 1. C++ full build 37/37 + redlines staged last line 7/7 PASS
PASS 2. Six PR5 dynamic unit tests all green (teaching-scale L0)
PASS 3. Fault scenario byte-reproducible, seed-sensitive, fixture identical
PASS 4. UI replay matches CLI fixture and eight timeline locator tests pass
PASS 5. DoD inventory: code + tests + docs + demonstrable outputs
PR5 ACCEPTANCE: PASS
```

## 1. C++ 全量构建与红线

实际命令：

```text
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/acceptance_pr5.ps1
```

脚本内部第 1 项：

```text
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_msvc.ps1 -SkipUi
```

- 手工轨实测日志含 `All 36 C++ tests + test_redlines passed.`，说明 36 个 C++ 测试全部执行完毕且无失败；再加 `test_redlines` 共 37 个测试可执行文件，与 CMake 轨 37 个 ctest 条目一致。37 个测试包含 PR5 的 6 个动态测试与 `test_cli_fullchain`。
- 验收脚本从日志正则提取该计数，断言“C++ 测试数 + 1 = 37”，并断言日志中恰好出现 37 行 `==> run`；没有删测试或降低阈值。
- 同一日志含 `REDLINES: 7/7 PASS`。
- stage 到系统临时目录的 `test_redlines.exe` 独立重跑，exit 0，stdout 最后一行严格等于 `REDLINES: 7/7 PASS`；第 7 条中的薄掩模 M3D 措辞仍为 `MANUAL` 人工核对项，未伪称自动 PASS。
- 另有 CMake 轨独立复跑：`powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_cmake.ps1`，ctest 结果为 `100% tests passed out of 37`（37/37），无回归。

## 2. PR5 动态单元全绿

六个测试均 stage 到系统临时目录后逐个运行，exit 0，stdout 末行同时含 `all checks passed` 与 `teaching-scale L0 / non-engineering-grade`：

| 测试 | 末行结论 |
| --- | --- |
| `test_timeline` | all checks passed (teaching-scale L0 / non-engineering-grade) |
| `test_stage_sync` | all checks passed (teaching-scale L0 / non-engineering-grade) |
| `test_dose_loop` | all checks passed (teaching-scale L0 / non-engineering-grade) |
| `test_drift` | all checks passed (teaching-scale L0 / non-engineering-grade) |
| `test_faults` | all checks passed (teaching-scale L0 / non-engineering-grade) |
| `test_scenario_command` | all checks passed (teaching-scale L0 / non-engineering-grade) |

失败数为 0。断言覆盖时间轴推进、阶段同步、剂量回路、漂移、故障注入与 scenario 命令；均为教学假设模型，不构成物理精度证据。

## 3. 故障场景可复现

stage 后的真实 `euvcli` 执行：

```text
euvcli scenario --fault combined
euvcli scenario --fault combined
euvcli scenario --fault combined --seed 2
```

- 同一请求两次 stdout 逐字节相同（脚本按重定向后原始字节的 Base64 比较，非按数值容差）。
- 换 `--seed 2` 后 stdout 与第一次不同，说明种子确实参与事件排布。
- 读取归档 `data/examples/cli_outputs/scenario_combined.json`，与第一次 live 输出按字符串 trim 后相等；归档来自真实 CLI 输出，不是手写期望值。
- 对第一次 live 输出解析 JSON 并断言：`result.events` = 3，`result.samples` = 32，`result.timeline.processed_events` = 3，`result.scenario` = `combined`。四项均满足。
- `data/examples/cli_outputs/scenario_none.json` 亦用 stage 后的真实 CLI 重跑 `scenario --fault none` 核验，可 JSON 解析且与归档逐字节一致；未静默覆盖任何归档文件。

## 4. UI 回放与 CLI 一致 + 事件可定位

设置 `EUV_DLL_PATH` 为 `build_manual/euv.dll`，`CARGO_TARGET_DIR` 指向系统临时目录（避开工作区 target 的 exit 5 问题），实际命令：

```text
cargo test --manifest-path ui/Cargo.toml timeline_replay_matches_cli_fixture -- --nocapture
cargo test --manifest-path ui/Cargo.toml panels::timeline::tests -- --nocapture
```

- fixture 测试：exit 0，`test result: ok. 1 passed; 0 failed`，summary 中 passed >= 1、failed = 0。该测试用真实 DLL 会话执行 scenario，与 CLI 归档的 `events`/`samples`/`timeline`/`script` 逐字段一致，并验证点击事件后 `current_time` 等于事件 time。
- timeline 面板单测：exit 0，`test result: ok. 8 passed; 0 failed`，passed >= 8、failed = 0；覆盖解析坏包络、`set_data` 夹取、播放到终点自动暂停、`seek` 夹取、最近 sample/event 定位、点击事件记录时间、请求 JSON 字段。
- 这是自动测试路径的验收，未做人工点击 GUI 的视觉走查。

## 5. DoD 文件清单

脚本检查 26 个文件，缺失 0：

- code（8）：`Timeline.cpp`、`StageSync.cpp`、`DoseLoop.cpp`、`Drift.cpp`、`Faults.cpp`、`Session.cpp`、`core/cli/main.cpp`、`ui/src/panels/timeline.rs`。
- test（7）：六个动态测试与 `core/tests/redlines/test_redlines.cpp`。
- docs（8）：五份 dynamics 文档、`timeline_ui_v0.1.md`、本报告、`ADR-11-scenario-command-变更说明.md`。
- demo（3）：`scenario_combined.json`、`scenario_none.json`、`scripts/acceptance_pr5.ps1`。

## 6. 已发现的契约文字偏差（未修改实现）

架构师派发契约初稿曾要求日志含字面量 `All 37 C++ tests + test_redlines passed.`，但 `scripts/build_msvc.ps1` 的 `$testNames` 实际列出 36 个 C++ 测试，运行后打印 `All 36 C++ tests + test_redlines passed.`；加上单独运行的 `test_redlines` 才是 37 个测试可执行文件。CMake 轨的 37 个 ctest 条目为 35 个 `EUVLAB_TESTS` + `test_redlines` + `test_synthetic_regression`。这是派发契约与现有构建脚本之间的 off-by-one 文字偏差，不是任务卡契约变更，也不是测试缺失：脚本已断言总数 37 与 37 行 run 记录，未放宽断言。架构师确认按现有构建脚本口径验收；本卡未改 `build_msvc.ps1`、`CMakeLists.txt` 或任何测试。

## 7. 诚实边界

- 全部结果为教学级 L0 / 非工程级；参数与时间为教学假设 source=assumption，tu 不绑定物理秒。
- 未做真实机台数据标定；不宣称物理精度等级、工程可用性或可流片。
- 薄掩模 M3D 措辞仍为 MANUAL 人工核对，沿用 PR4 报告口径，未伪称自动 PASS。
- UI 验收是自动测试路径，未人工点击界面；不再声称人工视觉走查。
- 客户数据不上传；CLI 与 UI 只在进程内处理 JSON 请求，归档文件为本机脚本生成的示例输出。
- PowerShell 终端对中文可能显示乱码；归档文件为 UTF-8，JSON 内容未损坏。
