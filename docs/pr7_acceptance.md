# PR7 集成验收报告

> 验收口径：教学级 L0 / 非工程级。PR7 交付的是 **2D 前视图 XZ** 拱形教学布局 v2；`du`（长度）与 `tu`（时间）均为抽象教学单位，不绑定 nm/m 或物理秒。不接机台参数与受控参数，不宣称工程能力、量产能力或绝对准确性。

## 1. 验收执行

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\acceptance_pr7.ps1
```

脚本为 PowerShell 5.1 兼容、ASCII-only 源码（中文文件名由 Unicode 码点拼接），只向系统临时目录写暂存与 cargo 产物；不改 `core/`、`ui/`、`CMakeLists.txt`、Cargo 文件或任务卡。脚本开头清除小写代理变量，cargo 使用绝对路径 `C:\Users\Admin\.cargo\bin\cargo.exe`，并设置 `EUV_DLL_PATH=build_manual/euv.dll` 与系统临时目录 `CARGO_TARGET_DIR`。

末行实测：`PR7 ACCEPTANCE: PASS`，进程退出码 `0`。

## 2. 五项结果

| # | 项目 | 结果 | 实测证据 |
|---|---|---|---|
| 1 | C++ 全量构建与红线 | PASS | CMake `100% tests passed out of 43` + `PR0-09 CMake build track: DONE`（exit 0）；手工轨 42 个 C++ 测试 + `test_redlines` 共 43 个可执行文件、`==> run` 43 行、`All 42 C++ tests + test_redlines passed.`，输出含 `REDLINES: 7/7 PASS`；暂存到系统临时目录的 `test_redlines.exe` exit 0 且末行严格等于 `REDLINES: 7/7 PASS` |
| 2 | PR7 单元全绿 | PASS | 四个 C++ 设备测试 `test_device_layout` / `test_device_ray_trace` / `test_device_timeline` / `test_device_view_command` 全部 exit 0，末行同时含 `all checks passed` 与 `teaching-scale L0 / non-engineering-grade`；Rust 全套在真实 DLL 下 `test result: ok. 115 passed; 0 failed; 0 ignored; 0 measured; 0 filtered out`（exit 0） |
| 3 | CLI 可复现与 v2 归档一致 | PASS | `euvcli device-view` 两次 stdout 逐字节相同；换 `--seed 2` 不同；`device_view_default.json` 与 `device_view_source_drop.json` 的 UTF-8 payload 逐字节与 live 输出相同（两份归档可解析）；`ray_count=21`、`plane=XZ`、`units=du`、`fidelity_level=teaching_v0.1`、10 组件、`mapping.if_x_du=-70`；source_drop 的 `intensity_factor` 由 1.0 降至 0.733394，最大命中强度 0.443820 → 0.325495 |
| 4 | UI 与 CLI 一致 | PASS | 真实 DLL 下 `device_view_matches_cli_fixture` 1 passed / 0 failed（打印 `PR7-08 fixture` 标记），`workbench_v2_fixture_drives_displayed_values_and_canvas_geometry` 1 passed / 0 failed；`workbench` 过滤集 31 passed / 0 failed，工作台画布、指标、状态与布局单测全过 |
| 5 | DoD 文件清单缺失 0 | PASS | 代码 8 + 测试 4 + 文档 10 + 归档 2 + release/脚本 25，共 49 个文件全部存在，缺失 0 |

## 3. release 重打包与验证

来源：重新执行 `scripts/build_msvc.ps1` 得到最新 `build_manual/euv.dll`、`build_manual/euvcli.exe`；`euvlab-ui.exe` 取自系统临时 `CARGO_TARGET_DIR` 的 `release/euvlab-ui.exe`（`cargo build --release`）；保留根目录 `LICENSE` / `NOTICE` 与 `examples/` 结构，并把 v2 两份归档同步进 examples。

| 文件 | 字节 |
|---|---:|
| `euvlab-demo-win64.zip` | 3,404,473 |
| `euv.dll` | 940,032 |
| `euvcli.exe` | 964,608 |
| `euvlab-ui.exe` | 6,235,136 |
| `LICENSE` | 11,357 |
| `NOTICE` | 1,403 |
| `examples/device_view_default.json` / `device_view_source_drop.json` | 11,200 / 11,325 |
| `examples/device_view_config.json` | 175 |
| `examples/config_fullchain.json` / `config_minimal.json` | 924 / 445 |
| `examples/mask_1d.json` / `params_v0.1.json` | 661 / 2,545 |
| `examples/cli_outputs/*`（10 个文件，含 v2 两份归档） | 299 – 11,325 |
| `examples/scenarios/01_baseline.json` / `02_dose_sweep.json` / `03_bossung.json` | 1,797 / 1,907 / 1,661 |

解压核验：zip 内共 25 个文件；用 `Compress-Archive` 重打、`Expand-Archive` 解压到系统临时目录后 3 个 exe、2 份许可证文件、全部 examples 文件均存在且大小合理。自包含冒烟：在解压目录直接运行 `euvcli.exe device-view`，返回 `status=ok`、`ray_count=21`、`plane=XZ`、`units=du`、`if=-70`，且包内 `euv.dll` 与 `build_manual/euv.dll` 逐字节相同。GUI 启动后的人工点击验证记为 **MANUAL**，本卡未执行。

## 4. 如实登记的边界

- 拱形教学布局 v2 是**教学简化剖面**，不是机台剖面；XZ 前视图，`du` / `tu` 为教学单位；**无 3D**、无机台参数、无受控参数。
- 故障视觉数值（光线 alpha、平台偏移标注）全部由内核 `animation.intensity_factor` / `animation.stage_offset_x_du` 驱动；设计稿示意数字已清除，UI 不硬编码。
- 首屏已替换为工作台；旧长列表数值能力保留在 CLI 与 C ABI，调试开关 `EUVLAB_SHOW_LEGACY=1` 可查看旧界面。
- 1366 左栏 564px < 628px 是**布局计算值**，不是像素级截图结论；**未人工点击 GUI（MANUAL）**。
- M3D 仍为 **MANUAL** 人工核对，不伪称自动 PASS。
- IF **不算第 11 个组件**，只作追迹 waypoint 与画布标注，不进 `components[]`、不参与拾取。
- `intensity` / `throughput` / `uniformity` / `intensity_factor` 均为相对量；几何基线的有意变更已由 v2 归档留痕，旧归档不再作为断言基线。

## 5. 结论与发现

PR7-09 五项集成验收全 PASS，exit 0；release 包重打后自包含、解压可运行，最新内核与工作台 UI 均已入包。本卡只新增验收脚本、报告与 release 产物并更新进度表，未改内核源码、UI 业务代码、C ABI 或既有命令语义，未执行 git 提交。发现项：重打包前 release 目录中的 DLL、CLI 与两份 v2 归档为旧版本，已在本卡按最新构建产物与归档替换并复验。
