# PR0 集成验收报告（PR0-10）

> 日期：2026-12-03
> 范围：PR0-01 ~ PR0-10 的 DoD 汇总 + 五项跨模块集成验证
> 执行入口：`scripts\acceptance_pr0.ps1`
> 执行结果：五项全部 PASS，脚本末行 `PR0 ACCEPTANCE: PASS`，退出码 `0`

本报告只串联已交付卡片，不修改任何冻结契约、core/ui 源码、构建脚本、CI 或任务卡。任务卡 §4 进度表由架构师统一更新。

---

## 1. 集成验证实测结果

统一入口命令（仓库根目录，PowerShell 5.1）：

```
powershell -ExecutionPolicy Bypass -File scripts\acceptance_pr0.ps1
```

脚本先调用 `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_msvc.ps1 -SkipUi` 完成 C++ 构建（本机 `build_manual\` 产物已存在时仍重新构建），构建日志包含 `All 5 C++ tests passed.`，随后把 `euv.dll / euvcli.exe / test_cli.exe` 与临时 C ABI 探针拷到系统临时目录运行。

| # | 验证项 | 实测命令 | 关键输出 | 结果 |
|---|---|---|---|---|
| 1 | `euvcli version` == `euv_version()` | `euvcli version`；临时 `euv_version_probe.exe`（手工设置 MSVC `INCLUDE/LIB`，`cl /std:c++17 /EHsc /W3 /I core\include`，链接 `build_manual\euv.lib`） | `euvcli='0.1.0-pr0'  C ABI probe='0.1.0-pr0'  frozen version='0.1.0-pr0'` | PASS |
| 2 | simulate 合法 JSON / `ok=true` / `fidelity_level=L0` | `euvcli simulate --config data\examples\config_minimal.json` | `{"ok":true,"result":{"fidelity_level":"L0","notes":["physics not implemented; PR1+"],"status":"placeholder"},"notes":[]}`，`exit=0` | PASS |
| 3 | FFI 冒烟（含 `load_kernel_via_env_and_read_version`） | `EUV_DLL_PATH=E:\my-works\euvlab\build_manual\euv.dll`；`cargo test --manifest-path ui\Cargo.toml -- --nocapture`（cargo 绝对路径 `C:\Users\Admin\.cargo\bin\cargo.exe`，`CARGO_TARGET_DIR` 指向系统临时目录） | `running 2 tests`；`test ffi::tests::load_kernel_via_env_and_read_version ... ok`；`test ffi::tests::missing_dll_reports_readable_error ... ok`；`test result: ok. 2 passed; 0 failed` | PASS |
| 4 | 未知命令 / 销毁后句柄 | 系统临时目录下 `test_cli.exe`（仓库根目录为工作目录） | `test_cli: all checks passed`，`exit=0` | PASS |
| 5 | CLI/UI 版本一致性 | 与第 3 项同一 `cargo test -- --nocapture` 输出，对比第 1 项 CLI 输出 | `FFI 冒烟测试通过，内核版本 = 0.1.0-pr0`；`euvcli version=0.1.0-pr0` | PASS |

第 4 项来源说明：断言位于 `core/tests/test_cli.cpp::test_pr0_03_regressions()`——`{"cmd":"no_such_command"}` 期望 `EUV_ERR_NOT_IMPLEMENTED`（结果 JSON `ok=false`），`euv_destroy` 后再 `euv_exec` 期望 `EUV_ERR_INVALID_ARG`；本卡复用该既有测试，不新增重复实现。

无头沙箱未启动 GUI 窗口；按任务卡本卡只验证 FFI 版本一致性，`ui/src/main.rs` 的窗口显示路径不在本卡复验范围。

---

## 2. PR0-01 ~ PR0-10 DoD 勾选

依据任务卡 §0 规则 2：DoD = 代码 + 测试 + 文档 + 可演示。下表状态对应任务卡 §4 进度表（PR0-01 ~ PR0-09 已完成，PR0-10 由本卡交付）。

| 卡片 | 代码 | 测试 | 文档 | 可演示 | 证据 / 说明 |
|---|:---:|:---:|:---:|:---:|---|
| PR0-01 仓库骨架与许可证 | ☑ | ☑ | ☑ | ☑ | `docs/ core/ ui/ scripts/ data/examples/`；LICENSE(Apache-2.0)、NOTICE、CONTRIBUTING（参考不复制）、`.gitignore` |
| PR0-02 C ABI 头文件冻结 | ☑ | ☑ | ☑ | ☑ | `core/include/euv/api.h` 全函数 `extern "C"`、纯 POD；MSVC `/TC /W4 /WX` 复验通过（§4 进度表） |
| PR0-03 会话与命令分发 | ☑ | ☑ | ☑ | ☑ | `core/src/api/Session.{h,cpp}`；`test_session.exe`（未知命令、销毁后句柄、连续 100 句柄） |
| PR0-04 JSON 工具与配置 schema | ☑ | ☑ | ☑ | ☑ | `core/src/api/Json.h`、`docs/schema/config_v0.1.json`；`test_json.exe`（nlohmann 3.11.3） |
| PR0-05 参数注册表与元数据 | ☑ | ☑ | ☑ | ☑ | `core/src/api/ParamRegistry.{h,cpp}`、`data/examples/params_v0.1.json`；`test_param_registry.exe` |
| PR0-06 错误码与结果 JSON | ☑ | ☑ | ☑ | ☑ | `core/src/api/Result.{h,cpp}`、`docs/schema/result_v0.1.md`；`test_result.exe`、CLI 退出码 2/3/4 |
| PR0-07 euvcli 骨架 | ☑ | ☑ | ☑ | ☑ | `core/cli/main.cpp`、`docs/cli.md`、`test_cli.exe`；`version` / `simulate --config` 实测 |
| PR0-08 Rust/eframe 空壳与 FFI | ☑ | ☑ | ☑ | ☑ | `ui/Cargo.toml`、`ui/src/ffi.rs`、`ui/src/main.rs`；`cargo test` 2/2，缺 DLL 错误路径可读 |
| PR0-09 构建双轨与 CI | ☑ | ☑ | ☑ | ☑ | `CMakeLists.txt`、`scripts/build_msvc.ps1`、`.github/workflows/ci.yml`；五测全过、7 产物齐全 |
| PR0-10 PR0 集成验收 | ☑ | ☑ | ☑ | ☑ | `scripts/acceptance_pr0.ps1`、本报告；五项集成验证 PASS，退出 0 |

---

## 3. 已知风险与兜底

- **本机 CMake 一度报"No CMAKE_CXX_COMPILER"（已定位并修复，2026-12-03）**：初判为"沙箱检测不到 MSVC"，实为误判。真实根因是沙箱注入了大小写重复的代理变量（`HTTP_PROXY`/`http_proxy`、`HTTPS_PROXY`/`https_proxy`、`NO_PROXY`/`no_proxy`），Windows 下 .NET 的 `ProcessStartInfo` 环境字典大小写不敏感，MSBuild 启动 CL.exe 做编译器识别时抛 `MSB6001 / System.ArgumentException: 已添加项`，CMake 因而误报找不到编译器。MSVC 本身完整安装（vswhere 可定位到 `D:\Program Files\Microsoft Visual Studio\2022\Community`，编译器 19.44.35228.0）。修复：用 .NET API 清除小写代理变量（置空串无效，空键仍冲突），已固化为 `scripts/build_cmake.ps1`；实测 CMake configure/build/ctest 全绿 5/5。`scripts/build_msvc.ps1` 手工轨仍然保留，两条路径都可用。
- **CI 兜底**：`.github/workflows/ci.yml` 在 `windows-latest` 上用 `ilammy/msvc-dev-cmd@v1` 配置 MSVC x64，再执行 `cmake -S . -B build -G "Visual Studio 17 2022" -A x64`、`cmake --build build --config Release`、`ctest --test-dir build -C Release --output-on-failure`；Rust job 用 `dtolnay/rust-toolchain@stable` 执行 `cargo build` / `cargo test`。CI 未设置 `EUV_DLL_PATH`，FFI 冒烟测试按设计跳过（本地验收脚本已显式设置并跑通）。
- **沙箱新 exe 执行限制**：工作区 `target/` 或 `build_manual/` 下新生成的可执行文件可能被执行策略拒绝；验收脚本把 exe 拷到系统临时目录运行，`CARGO_TARGET_DIR` 也指向系统临时目录。
- **PowerShell 环境冲突**：本机同时存在 `HTTPS_PROXY` 与 `https_proxy`，`Start-Process` 在 PowerShell 5.1 下会因大小写重复键抛错；验收脚本改用 `&` 调用 + 文件重定向，可在本机稳定复现。

---

## 4. 结论

冻结契约在 PR0 内自洽可用：C ABI（`euv_create/destroy/exec/field/cancel/last_error/version` 与 `EuvField`）、命令协议（`{"cmd":"...", ...}` → 统一 JSON 结果）、配置/结果 schema（含 `fidelity_level` 与五字段参数元数据）、场快照结构（指针 + 尺寸 + 像素间距，下次 `euv_exec` 前有效）以及结果字段（`cd_nm / nils / epe_nm / ler_nm_3sigma / fidelity_level / notes`）已经由头文件、文档与测试共同固定；CLI 与 UI 经同一 ABI 读到相同版本，未知命令与销毁后句柄按错误码表返回。

边界如实说明：`simulate` 目前返回 `status=placeholder`、`fidelity_level=L0`，物理结果与 `euv_field` 的实际场数据由 PR1 填充（场快照 PR1-09）；本卡确认的是契约声明与链路可用，不宣称物理能力已就绪。

**结论：PR0 五项集成验证全部通过，DoD 四项齐全，可进入 PR1 成像链开发。**
