# PR3 集成验收报告（PR3-11）

> 日期：2026-12-04
> 范围：PR3-01 ~ PR3-11 的 DoD 汇总 + 五项跨模块集成验证
> 执行入口：`scripts\acceptance_pr3.ps1`
> 执行结果：五项全部 PASS，脚本末行 `PR3 ACCEPTANCE: PASS`，退出码 `0`

本报告只串联已交付卡片。未修改 C++ 内核、`Cargo.toml` / `Cargo.lock`、`build_msvc.ps1` / `build_cmake.ps1`、CI、任务卡；UI 侧唯一改动是在 `ui/src/main.rs` 注册 `#[cfg(test)] mod acceptance;`，新增测试集中在 `ui/src/acceptance.rs`。本报告不伪称未执行过的检查为 PASS。

---

## 1. 五项集成验证实测结果

统一入口命令（仓库根目录，PowerShell 5.1）：

```
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\acceptance_pr3.ps1
```

脚本把 `CARGO_TARGET_DIR` 指向系统临时目录，避免工作区新建 exe 的执行策略问题；DLL 路径固定为 `E:\my-works\euvlab\build_manual\euv.dll`。

| # | 验证项 | 实测命令 / 来源 | 关键输出 | 结果 |
|---|---|---|---|---|
| 1 | C++ 全量构建与测试 + 红线 | `build_msvc.ps1 -SkipUi` + 系统临时目录下独立运行 `test_redlines.exe` | `build log: All 23 C++ tests + test_redlines passed.`；`exit=0; last line='REDLINES: 7/7 PASS'` | PASS |
| 2 | 无 DLL 的 Rust 测试 | `cargo test --manifest-path ui/Cargo.toml -- --skip acceptance_pr3_full_loop`，`EUV_DLL_PATH` 置空 | `exit=0 EUV_DLL_PATH_unset=True 53 passed / 0 failed / 1 filtered` | PASS |
| 3 | 带 DLL 的 Rust 测试 | `cargo test --manifest-path ui/Cargo.toml`，设置 `EUV_DLL_PATH` | `exit=0 ... 54 passed / 0 failed; acceptance case ok=True` | PASS |
| 4 | 端到端闭环测试 | `cargo test --manifest-path ui/Cargo.toml acceptance_pr3_full_loop -- --nocapture` | `exit=0 marker=True done=True`；stdout 含 `PR3 ACCEPTANCE LOOP ... DONE` | PASS |
| 5 | DoD 文件与红线静态检查 | 文件清点 + `ui/src/*.rs` 扫描 | `DoD files=14/14; scenarios=3; ui_rs_files=13; lattice refs=0; affirmative banned wording=0` | PASS |

脚本最终行：`PR3 ACCEPTANCE: PASS`（退出码 0）。

### 检查 2 的口径说明

任务卡要求端到端测试在 `EUV_DLL_PATH` 未设置时**直接 panic、不允许静默跳过**；同时检查 2 要求在无 DLL 环境下跑通普通 `cargo test`。两者在同一测试二进制中不可同时成立，因此脚本在检查 2 中对这一条用例使用 `--skip acceptance_pr3_full_loop`（显式、可见，不是静默跳过），其余 UI 测试全部照常运行；检查 3/4 均由脚本设置真实 DLL 路径并实际执行该用例。测试本体未放宽前置条件：路径未设置、路径不符或 DLL 加载失败都会 panic。

---

## 2. 端到端闭环实测值

来源：`scripts/acceptance_pr3.ps1` 检查 4 捕获的 stdout（标记 `PR3 ACCEPTANCE LOOP`）。

| 环节 | 实测值 |
|---|---|
| 打开 | 内核版本 `0.1.0-pr0`；`EuvKernel::load` + `TaskQueue::new` + `ParamsPanel::default()` 成功 |
| 改参数 | 导入 `02_dose_sweep` 场景 config；`validate()` 通过；显式 `set_value("source.dose", 30.0)` 后再次校验通过 |
| 扫描 | 7 个 CD：`48.04142149 / 48.73325615 / 49.28143844 / 49.80348895 / 50.30480230 / 50.78926142 / 51.25973468` nm；与场景 `expected.cd_nm` 逐点一致（容差 1e-4 nm） |
| UI 不卡死 | sweep 总耗时 `14.9026 ms`（上限 5 s）；全过程 poll 最大耗时 `29.5 µs`、取消作业 poll 最大耗时 `10.4 µs`（上限 100 ms）；poll 期间 worker 持续推进 |
| 取消 | 提交 simulate 作业后立即 `cancel()`，收到 `Cancelled`，`last_result` / 场快照回滚清空 |
| 看图 | aerial `64x64 / 4096` 点；resist `64x1`；轮廓 CD `49.80348781` nm，JSON `result.metrics.cd_nm` `49.80348895` nm，差值 `0.00000114` nm（< 0.05 nm） |
| 工艺窗口 | Bossung `dof_nm=200`、`el_percent=40`，剂量网格 24/27/30/33/36，离焦 -100/-50/0/50/100 nm |
| 导出 | `config_hash=0be874973ba0028f`；示例目录 `C:\Users\Admin\AppData\Local\Temp\euvlab_pr3_acceptance_53204_1796354198555450300`（每次运行唯一，测试结束自动删除）；四个文件名均含哈希；三份 CSV 逐值读回相等，PNG `64x64` RGBA 像素与界面热图完全一致 |

脚本 stdout 关键行（抄录，耗时随运行略有波动）：

```
PR3 ACCEPTANCE LOOP BEGIN
PR3 ACCEPTANCE LOOP 内核版本=0.1.0-pr0
PR3 ACCEPTANCE LOOP 打开：EuvKernel + TaskQueue + ParamsPanel OK
PR3 ACCEPTANCE LOOP 改参数：导入 02_dose_sweep，source.dose=30.0
PR3 ACCEPTANCE LOOP 扫描：7 CD=[48.04142149, 48.73325615, 49.28143844, 49.80348895, 50.30480230, 50.78926142, 51.25973468] nm；总耗时 14.9026ms；poll 次数=10；poll 最大耗时 26.4µs
PR3 ACCEPTANCE LOOP 取消：Cancelled 收到；旧结果(last_result/场快照)已清空；poll 最大耗时 10.4µs
PR3 ACCEPTANCE LOOP 看图：aerial 64x64/4096 点；resist 64x1；轮廓 CD=49.80348781 nm，JSON cd_nm=49.80348895 nm，差值=0.00000114 nm
PR3 ACCEPTANCE LOOP 看图：Bossung dof_nm=200 el_percent=40 doses=[24.0, 27.0, 30.0, 33.0, 36.0] defocus=[-100.0, -50.0, 0.0, 50.0, 100.0]
PR3 ACCEPTANCE LOOP 导出：config_hash=0be874973ba0028f；目录=...；文件=euvlab_0be874973ba0028f_metrics.csv, euvlab_0be874973ba0028f_sweep.csv, euvlab_0be874973ba0028f_bossung.csv, euvlab_0be874973ba0028f_heatmap.png；metrics/sweep/bossung CSV 逐值相等；PNG 64x64 像素一致
PR3 ACCEPTANCE LOOP DONE；UI 线程 poll 最大耗时=29.5µs（上限 < 100ms）；sweep 总耗时=14.9026ms（上限 < 5s）
```

---

## 3. PR3-01 ~ PR3-11 DoD 勾选表

DoD 四项 = 代码 + 测试 + 文档 + 可演示（任务卡 §2）。

| 卡片 | 代码 | 测试 | 文档 | 可演示 | 证据 |
|---|---|---|---|---|---|
| PR3-01 Rust 项目与依赖 | ☑ | ☑ | ☑ | ☑ | `ui/Cargo.toml` + 分层模块；有/无 DLL `cargo test`；本报告静态检查；UI 可启动 |
| PR3-02 FFI Session/错误/取消 | ☑ | ☑ | ☑ | ☑ | `ui/src/ffi.rs`；`ffi.rs` 单测；本报告；取消作业闭环 |
| PR3-03 后台任务队列 | ☑ | ☑ | ☑ | ☑ | `ui/src/app.rs`；`app.rs` 作业/取消/压力单测；本报告；poll 计时 |
| PR3-04 参数面板 | ☑ | ☑ | ☑ | ☑ | `panels/params.rs`；参数校验/导入导出单测；本报告；场景一键导入 |
| PR3-05 2D 热图 | ☑ | ☑ | ☑ | ☑ | `render/heatmap.rs`；RGBA/PNG 往返单测；本报告；PNG 导出读回 |
| PR3-06 胶轮廓与 CD | ☑ | ☑ | ☑ | ☑ | `render/profile.rs`；CD 语义与真实 DLL 单测；本报告；轮廓 CD 与 JSON 差值 < 0.05 nm |
| PR3-07 Bossung 面板 | ☑ | ☑ | ☑ | ☑ | `panels/bossung.rs`；解析与真实 DLL 单测；本报告；DoF/EL 复现 |
| PR3-08 指标卡片与教学标注 | ☑ | ☑ | ☑ | ☑ | `panels/metrics.rs`；否定式话术单测；本报告；固定教学横幅 |
| PR3-09 示例场景 | ☑ | ☑ | ☑ | ☑ | 3 个 `data/examples/scenarios/*.json`；场景复现单测；本报告；内置引导一键运行 |
| PR3-10 导出功能 | ☑ | ☑ | ☑ | ☑ | `ui/src/export.rs`；CSV/PNG 往返单测；本报告；哈希文件名与逐值读回 |
| PR3-11 集成验收 | ☑ | ☑ | ☑ | ☑ | `ui/src/acceptance.rs` + `scripts/acceptance_pr3.ps1`；五项验收；本报告；完整闭环实测 |

---

## 4. 诚实说明与边界

- UI 取消是**队列级/协作式**取消：`TaskQueue::cancel()` 置协作标志并对当前会话调用 `euv_cancel`；内核 `euv_cancel` 仅置标志，C++ 命令实现不检查该标志，不能承诺强制中断已经开始的 `euv_exec`。实测语义是“取消后不再上报成功结果并回滚旧数据”。
- 薄掩模 / M3D 仍登记为 **MANUAL**（PR2 红线 7 口径），本卡没有把未验证的 3D 掩模效应写成自动 PASS。
- PNG 导出是 `rgba_from_field` 在 CPU 上生成的 RGBA 纹理经 `png` crate 编码，**不是体渲染**，也不依赖 GPU；测试用 `png::Decoder` 解码后逐像素比对。
- 所有结果均为 `teaching_v0.1` 教学级近似，**非工程级真值**，不作为工程判据或流片依据。
- 检查 5 的静态口径：扫描范围限定 `ui/src/*.rs`；`Cargo.toml` 注释中的“不复制 latticeKernel”不在 UI 源码扫描范围内。中文禁用话术按“出现即命中，除非同一行、该词之前 64 字符内出现否定词（非/不/无/未/禁/止/拒/绝/避/免）或 ASCII `!` / `not` / `non-` / `never`”判定，因此 `非工程级真值`、`不表达工程级真值`、`assert!(!...contains("工程级真值。"))` 均不计为肯定式命中。窗口从 16 扩到 64 是因为 `assert!(!TEACHING_NOTICE.contains("工程级真值。"))` 中的 `!` 距命中词 27 字符，16 字符窗口会误报；未放宽词表本身。
- 本报告未声称执行过 `cargo build --release` 或人工点击 GUI；本卡的可演示证据是 `acceptance_pr3_full_loop` 以真实 DLL 跑完“打开→改参数→扫描→看图→导出”全链路并逐值核对。

---

## 5. 遇到的问题与处理

1. 首次整脚本运行时，嵌套调用的 `build_msvc.ps1 -SkipUi` 返回 1（外层只看到 `NativeCommandError`）。单独重跑同一构建命令得到 `All 23 C++ tests + test_redlines passed.` 且退出 0；再次运行验收脚本后检查 1 正常 PASS。未修改构建脚本。
2. 检查 5 首轮误报 1 处肯定式话术：`ui/src/panels/metrics.rs:317` 的 `assert!(!TEACHING_NOTICE.contains("工程级真值。"));`。原判定窗口 16 字符看不到 27 字符前的 `!`；把否定语境窗口扩到 64 字符后该项归零，词表与“肯定式即命中”的规则未变。
3. 端到端测试最初要求“取消前已有场快照”，但 sweep 作业按现有设计不回传场快照，因此断言失败。改为以 sweep 的 `last_result` 作为“旧结果”，收到 `Cancelled` 后同时断言 `last_result` / `field` / `resist_field` 均为空；取消行为与回滚语义本身未被削弱。
