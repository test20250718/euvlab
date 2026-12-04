# PR2 集成验收报告（PR2-11）

> 日期：2026-12-04
> 范围：PR2-01 ~ PR2-11 的 DoD 汇总 + 五项跨模块集成验证
> 执行入口：`scripts\acceptance_pr2.ps1`
> 执行结果：五项全部 PASS，脚本末行 `PR2 ACCEPTANCE: PASS`，退出码 `0`

本报告只串联已交付卡片，不修改冻结契约、`core/` 源码、`CMakeLists.txt`、`build_msvc.ps1`、`build_cmake.ps1`、`ci.yml`、`docs/cli.md`、任务卡、`reference_compare/*` 或 `config_*.json`。任务卡 §4 进度表由架构师统一更新。

---

## 1. 五项集成验证实测结果

统一入口命令（仓库根目录，PowerShell 5.1）：

```
powershell -ExecutionPolicy Bypass -File scripts\acceptance_pr2.ps1
```

脚本实际调用 `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_msvc.ps1 -SkipUi` 完成全量构建与测试，构建日志含 `All 23 C++ tests + test_redlines passed.`；随后把 `euv.dll`、`euvcli.exe`、全部 `test_*.exe` 拷到系统临时目录运行，避开工作区新 exe 的执行策略限制。测试数用正则 `All\s+\d+\s+C\+\+ tests \+ test_redlines passed\.` 宽容匹配，不写死具体数字；当前实际为 23 个 C++ 测试（含 `test_cli_fullchain`）+ 独立的 `test_redlines`。

| # | 验证项 | 实测命令 / 来源 | 关键输出 | 结果 |
|---|---|---|---|---|
| 1 | C++ 全量构建与测试 | `build_msvc.ps1 -SkipUi` + 系统临时目录下逐个运行 `test_*.exe` | `staged test_*.exe: 23/23 exit 0`；`build log: All 23 C++ tests + test_redlines passed.`；`failed=` | PASS |
| 2 | 七条机理红线 7/7 | 系统临时目录下独立运行 `test_redlines.exe` | `exit=0`；末行 `REDLINES: 7/7 PASS` | PASS |
| 3 | CLI 全链 JSON | `euvcli simulate --config data\examples\config_fullchain.json` | `exit=0 ok=True status=ok fidelity=teaching_v0.1`；`cd_nm=49.80348895 nils=8.332517913 epe_nm=-0.19651105 ler_3sigma_nm=3`；`disclaimer=True bannedHit=False` | PASS |
| 4 | 三命令 + Bossung CSV + 可复现 | `euvcli process-window --config ...`、`euvcli sweep --config ... --axis dose --from 24 --to 36 --steps 7`、再次 `simulate` | `process-window: dof_nm=200 el_percent=40 csv_ok=True`；`sweep: steps=7 cd_nm=[48.04142149, ..., 51.25973468]`；`simulate rerun: cd/nils/epe/ler identical=True` | PASS |
| 5 | 对照归档 + CLI 示例入库 | `core/tests/reference_compare/` 与 `data/examples/cli_outputs/` 目录扫描 + `baseline_pr1.json` 解析 | `reference_compare files=5/5`；`baseline defocus=0/100/200 nm`；`cli_outputs=simulate.json=540B, sweep_dose.json=331B, process_window.json=890B` | PASS |

---

## 2. 七条机理红线实测摘要

来源：`core/tests/redlines/test_redlines.cpp` 产出的 `test_redlines.exe`，经系统临时目录暂存后独立运行；阈值与判定口径见 `core/tests/redlines/README.md`。以下为该次运行 stdout 抄录（末行 `REDLINES: 7/7 PASS`，退出 0）：

| 编号 | 实测输出摘要 |
|---|---|
| 1 | `[REDLINE 1] PASS: dose 24/27/30/33/36 mJ/cm^2 -> CD 48.825853/49.748332/50.622853/51.467194/52.080855 nm (strictly increasing)` |
| 2 | `[REDLINE 2] PASS: defocus 0/50/100/150/200 nm -> NILS 8.367338/7.579810/4.995044/1.979931/1.258712 (strictly decreasing)` |
| 3 | `[REDLINE 3] PASS: Circle-Annulus L1=0.3622/\|dMx\|=0.0221; Circle-Dipole L1=1.6378/\|dMx\|=0.2530; Annulus-Dipole L1=1.5576/\|dMx\|=0.2309; sigma 0.3->0.9 aerial mean L1=0.047620829` |
| 4 | `[REDLINE 4] PASS: Poisson lambda=100 mean=99.7937 var=103.5094 fixed-seed 4096/4096; CV 0.010176/0.005874/0.003391; LER_3sigma 5.196152/3.000000/1.732051 nm (all strictly decreasing)` |
| 5 | `[REDLINE 5] PASS: threshold 0.2/0.4/0.6 -> CD 50.133834/43.041178/36.958822 nm (strictly decreasing)` |
| 6 | `[REDLINE 6] PASS: dose=30 defocus -100/-50/0/+50/+100 nm -> CD 72.555082/55.424432/50.622853/55.424432/72.555082 nm (center best, bell-shaped, no sawtooth)` |
| 7 | `[REDLINE 7] PASS: 10 modules with metadata_json + Metrics.to_json: 55 entries, fidelity=teaching_v0.1, banned claims=0 (literal hits=4, all negated disclaimers); thin-mask M3D wording=MANUAL` |

诚实性说明：红线 7 的薄掩模/M3D 措辞子项按 `core/tests/redlines/README.md` 登记为 `[REDLINE 7] MANUAL` 人工核对（源码头注释第 9 行写明"非工程级；M3D 效应不在本模型范围内"，未修改 `core/src` 以加入运行时字段）；七条自动断言均通过，但该项不作为自动 PASS 计数。

---

## 3. CLI 全链实测与可复现证据

全链配置文件：`data\examples\config_fullchain.json`。真实输出示例原样入库于 `data\examples\cli_outputs/`（三份纯 JSON + `README.md` 记录生成命令）。

- **simulate**：`cd_nm=49.80348895`（约 49.80 nm）、`nils=8.332517913`（约 8.33）、`epe_nm=-0.19651105`（约 -0.20 nm）、`ler_3sigma_nm=3`。`fidelity_level=teaching_v0.1`，`notes` 含 `teaching-scale / non-engineering-grade` 与 "LER from synthetic edge, teaching-scale"。
- **process-window**：`dof_nm=200`、`el_percent=40`、`best_dose=30.57651571`、`best_focus=0`；`result.csv` 为 Bossung CSV，表头含 `defocus_nm`，首行注释含 `fidelity_level=teaching_v0.1`。
- **sweep**：`--axis dose --from 24 --to 36 --steps 7`，CD 序列 `48.04142149 / 48.73325615 / 49.28143844 / 49.80348895 / 50.3048023 / 50.78926142 / 51.25973468` nm，严格递增。
- **可复现性**：同一 `simulate` 命令连续运行两次，四个指标逐点相同——`cd_nm=49.80348895`、`nils=8.332517913`、`epe_nm=-0.19651105`、`ler_3sigma_nm=3`（脚本断言 `cd/nils/epe/ler identical=True`）。`test_cli_fullchain.exe` 也独立复验了同一组指标与窗口值。

---

## 4. PR2-01 ~ PR2-11 DoD 勾选

依据任务卡 §0 规则 2：DoD = 代码 + 测试 + 文档 + 可演示。下表状态对应任务卡 §4 进度表（PR2-01 ~ PR2-10 已完成，PR2-11 由本卡交付）。"文档"一项由任务卡 §4 的逐卡实证记录、本验收报告及新增的 `cli_outputs/README.md` 承担；未改动冻结文档。

| 卡片 | 代码 | 测试 | 文档 | 可演示 | 证据 / 说明 |
|---|:---:|:---:|:---:|:---:|---|
| PR2-01 Dill ABC 曝光 | ☑ | ☑ | ☑ | ☑ | `core/src/physics/Resist.{h,cpp}`；`test_dill.exe`，解析解 0 差、剂量/深度单调 |
| PR2-02 散粒噪声与电子模糊 | ☑ | ☑ | ☑ | ☑ | `core/src/physics/Stochastics.{h,cpp}`；`test_stochastics.exe`，固定种子复现、CV 剂量单调 |
| PR2-03 PEB 扩散 | ☑ | ☑ | ☑ | ☑ | `core/src/physics/Peb.{h,cpp}`；`test_peb.exe`，解析高斯对照与 10-90 宽度单调 |
| PR2-04 Mack 显影与亚像素 CD | ☑ | ☑ | ☑ | ☑ | `core/src/physics/Develop.{h,cpp}`；`test_develop.exe`，红线下阈值→CD 递减、亚像素 0 误差 |
| PR2-05 LER/LWR 统计 | ☑ | ☑ | ☑ | ☑ | `core/src/physics/Metrology.{h,cpp}`；`test_metrology.exe`，3σ/LWR 关系与剂量单调 |
| PR2-06 NILS / EPE / CD 指标 | ☑ | ☑ | ☑ | ☑ | `core/src/physics/Metrics.{h,cpp}`；`test_metrics.exe`，解析 NILS=50、EPE 与 `to_json` 字段 |
| PR2-07 Bossung 工艺窗口 | ☑ | ☑ | ☑ | ☑ | `core/src/api/Commands/{Sweep,ProcessWindow}.cpp`；`test_process_window.exe`，钟形曲线、CSV 导出 |
| PR2-08 GDSII/位图掩模 I/O | ☑ | ☑ | ☑ | ☑ | `core/src/io/MaskIO.{h,cpp}`；`test_mask_io.exe`，PGM/GDSII 往返、非法输入与 2D 未实现桩 |
| PR2-09 机理红线自动化 | ☑ | ☑ | ☑ | ☑ | `core/tests/redlines/`；`test_redlines.exe`，7/7 PASS、README 阈值表、CI 强制 |
| PR2-10 CLI 端到端 | ☑ | ☑ | ☑ | ☑ | `core/cli/main.cpp` 三命令；`test_cli_fullchain.exe`；`cli_outputs/` 三份真实输出 + README |
| PR2-11 PR2 集成验收 | ☑ | ☑ | ☑ | ☑ | `scripts/acceptance_pr2.ps1` + 本报告 + `cli_outputs/` 入库；五项集成验证 PASS，退出 0 |

---

## 5. 精度边界

- 本阶段为**教学级 L0**，`fidelity_level=teaching_v0.1`，结果为**非工程级**教学演示。
- 采用标量 Hopkins 光源点求和与**薄掩模近似**（13.5 nm EUV），忽略吸收层相位与三维掩模效应；**M3D 不在本轮范围**。
- **LER 来自合成边缘**（`synthetic_edge` + 带通/相关长度），只用于统计机理教学，不代表实测边缘。
- 输出不产出"真值"或"可流片"结论；所有结果 JSON 均带 `teaching-scale / non-engineering-grade` 等免责声明，红线 7 对肯定式措辞做了自动拦截。

---

## 6. 结论

PR2 光刻胶与量测链在本机自洽可用：23 个 C++ 测试与独立红线套件全绿；七条机理红线 7/7 通过（薄掩模措辞按 README 人工核对）；CLI 一条命令即可复现全链实验，`simulate` 四项指标两次逐点相同，`process-window` 给出 DoF=200 nm、EL=40% 与含 `defocus_nm`/`fidelity_level` 的 Bossung CSV；数值对照框架五文件与三档真实基线归档齐全，三份 CLI 输出示例已由真实运行入库。

**结论：PR2 五项集成验证全部通过，DoD 四项齐全，红线 7/7，CLI 一条命令可复现实验，可进入 PR3 Rust 教学界面。**
