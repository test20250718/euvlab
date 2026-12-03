# PR1 集成验收报告（PR1-11）

> 日期：2026-12-03
> 范围：PR1-01 ~ PR1-11 的 DoD 汇总 + 五项跨模块集成验证
> 执行入口：`scripts\acceptance_pr1.ps1`
> 执行结果：五项全部 PASS，脚本末行 `PR1 ACCEPTANCE: PASS`，退出码 `0`

本报告只串联已交付卡片，不修改冻结契约、core/ui 源码、CMakeLists.txt、构建脚本、`docs/cli.md`、`reference_compare/*` 或任务卡。任务卡 §4 进度表由架构师统一更新。

---

## 1. 集成验证实测结果

统一入口命令（仓库根目录，PowerShell 5.1）：

```
powershell -ExecutionPolicy Bypass -File scripts\acceptance_pr1.ps1
```

脚本实际调用 `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_msvc.ps1 -SkipUi` 完成 C++ 构建；构建日志含 `All 14 C++ tests passed.`。随后把 `euv.dll`、`euvcli.exe` 和 14 个 `test_*.exe` 拷到系统临时目录运行，避开工作区新 exe 的执行策略限制。

| # | 验证项 | 实测命令 / 来源 | 关键输出 | 结果 |
|---|---|---|---|---|
| 1 | 14 个 C++ 测试全过 | `build_msvc.ps1 -SkipUi` + 系统临时目录下逐个运行 `test_*.exe` | `staged test_*.exe: 14/14 exit 0`；`build log: All 14 C++ tests passed.`；`failed=` | PASS |
| 2 | CLI 输出 aerial image | 系统临时目录下 `euvcli simulate --config data\examples\config_minimal.json` | `exit=0 ok=True status=ok fidelity=teaching_v0.1 size=64x64 min/max/mean=0.001675650414/1/0.4161359069`，满足 `0<=min<=mean<=max<=1` | PASS |
| 3 | 红线第 2 条：离焦→NILS 下降 | `core/tests/test_imaging.cpp::test_defocus_nils()`，由暂存 `test_imaging.exe` 独立运行 | `[redline #2] NILS(defocus=0)=8.367337523 NILS(defocus=200nm)=1.258712375 ratio=0.150432`；`test_imaging ALL PASS` | PASS |
| 4 | 红线第 3 条：照明形状改变成像 | `core/tests/test_illumination.cpp::test_shape_difference()` + `core/tests/test_imaging.cpp::test_illumination_switch()`，由两个暂存 exe 独立运行 | 三形状两两对比：`Circle->Annulus L1=0.362245, |dMx|=0.022064`；`Circle->Dipole L1=1.637755, |dMx|=0.252958`；`Annulus->Dipole L1=1.557632, |dMx|=0.230894`；σ 切换 `mean L1=0.047620829` | PASS |
| 5 | 数值对照框架就绪 | `core/tests/reference_compare/` 目录扫描 + `baseline_pr1.json` / `report_template.md` 解析 | `files=5/5`；`baseline defocus=0/100/200 nm`；`report_template reference column pending=True (15/15 case rows)` | PASS |

两条机理红线的实测数值按任务卡口径记录：

- **红线第 2 条**：`NILS(defocus=0)=8.367337523`（约 8.37）→ `NILS(defocus=200nm)=1.258712375`（约 1.26），严格下降，`ratio=0.150432`。来源是 `test_imaging.exe` 的 `[redline #2]` 行，测试内部断言 `nils_blurred < nils_sharp` 且两者均大于 0。
- **红线第 3 条**：σ=0.3→0.9  aerial image 的 `mean L1=0.047620829`（约 0.0476），大于测试预设阈值 `1e-4`；三照明形状的采样网格两两 L1 均大于 0.05、二阶矩差均大于 0.01。来源是 `test_illumination.exe` 与 `test_imaging.exe` 的既有输出，本卡只做证据串联，不新增物理实现。

精度边界如实说明：本阶段是**教学级 L0**；采用标量 Hopkins 光源点求和、**薄掩模近似**（13.5 nm EUV，忽略吸收层相位与三维掩模效应），明确为**非工程级**；**M3D 不在范围内**；PR1 尚无胶、显影与量测链。结果只用于教学与避坑，不作更高等级精度宣称，也不产出绝对标定结论。

---

## 2. PR1-01 ~ PR1-11 DoD 勾选

依据任务卡 §0 规则 2：DoD = 代码 + 测试 + 文档 + 可演示。下表状态对应任务卡 §4 进度表（PR1-01 ~ PR1-10 已完成，PR1-11 由本卡交付）。

| 卡片 | 代码 | 测试 | 文档 | 可演示 | 证据 / 说明 |
|---|:---:|:---:|:---:|:---:|---|
| PR1-01 数学与网格基础 | ☑ | ☑ | ☑ | ☑ | `core/src/math/Grid.{h,cpp}`、`Vec.h`；`test_math_grid.exe`；中心原点约定记于任务卡 §4 |
| PR1-02 自研 radix-2 FFT | ☑ | ☑ | ☑ | ☑ | `core/src/math/Fft.{h,cpp}`；`test_fft.exe`，往返误差 ~4e-15（阈值 1e-6） |
| PR1-03 常量与单位体系 | ☑ | ☑ | ☑ | ☑ | `core/src/physics/Constants.h`；`test_constants.exe`，13.5 nm→91.84 eV |
| PR1-04 LPP 光源参数化模型 | ☑ | ☑ | ☑ | ☑ | `core/src/physics/Source.{h,cpp}`；`test_source.exe`，光谱积分、泊松矩与固定种子复现 |
| PR1-05 照明源形状 | ☑ | ☑ | ☑ | ☑ | `core/src/physics/Illumination.{h,cpp}`；`test_illumination.exe`，三形状归一化与二阶矩 |
| PR1-06 薄掩模衍射 | ☑ | ☑ | ☑ | ☑ | `core/src/physics/Mask.{h,cpp}`；`test_mask.exe`，50% 占空比级数与中文精度标注 |
| PR1-07 光瞳与基础像差 | ☑ | ☑ | ☑ | ☑ | `core/src/physics/Pupil.{h,cpp}`；`test_pupil.exe`，NA 截止与 Zernike 已知点 |
| PR1-08 Hopkins/SOCS 成像 | ☑ | ☑ | ☑ | ☑ | `core/src/physics/Imaging.{h,cpp}`；`test_imaging.exe`，对称/FFT 自洽/NILS 红线 |
| PR1-09 场快照导出 | ☑ | ☑ | ☑ | ☑ | `core/src/api/FieldStore.{h,cpp}`；`test_field.exe`、`test_cli.exe`；快照生命周期写入头文件注释与任务卡 §4 |
| PR1-10 数值对照框架 | ☑ | ☑ | ☑ | ☑ | `reference_compare/` 五文件；`collect_baseline.ps1` 真实采集三档基线；参考值列留空 |
| PR1-11 PR1 集成验收 | ☑ | ☑ | ☑ | ☑ | `scripts/acceptance_pr1.ps1` + 本报告；五项集成验证 PASS，退出 0 |

---

## 3. 执行备注

- 验收脚本源码保持 ASCII；Windows PowerShell 5.1 按 ANSI 读取无 BOM 的 `.ps1`，因此报告模板中文表头用 Unicode 码点在脚本内构造，不改变被校验文件的任何内容。
- 首次运行因该编码问题触发解析错误，已修正后完整重跑；上文记录的是修正后退出码为 0 的实测结果。
- 沙箱执行新 exe 的限制沿用 PR0-10 的兜底方式：全部 exe 在系统临时目录运行，工作目录保持在仓库根目录以读取配置。

---

## 4. 结论

PR1 成像链在本机自洽可用：14 个 C++ 测试全绿；`euvcli simulate` 产出结构合法、范围受控的 aerial image 摘要；离焦增大导致 NILS 严格下降，照明形状/σ 切换改变成像，两条机理红线均通过；数值对照框架五文件齐全、三档真实基线归档且参考值列保持待填。

**结论：PR1 五项集成验证全部通过，DoD 四项齐全，红线 2/3 通过，可进入 PR2 光刻胶与量测链。**
