# PR2-09 · 机理红线自动化（v0.2 §3.4 七条）

> **来源说明**：v0.2 原文文件已从磁盘移除。下表依据任务卡 `任务卡-v0.1.md` 各卡验收行（PR1-04/05/08、PR2-01/02/04/05/07）与 `docs/pr1_acceptance.md` §1 的实测数值重建，不引用任何既有测试的 stdout，不把已有实测值硬编码成断言期望值。
>
> **精度边界**：这是**教学级 L0 机理自检**，不是工程级精度宣称；薄掩模近似，**M3D 不在范围**。每条测试都真实构造物理模块做数值计算，固定参数与固定种子保证可复现。
>
> 运行入口：`test_redlines.cpp` 单一可执行文件；全过打印 `REDLINES: 7/7 PASS` 并退出 0；任一条失败打印 `[REDLINE n] FAIL: <量名 + 实测值 + 期望方向>` 并退出 1。

## 七条红线定义表

| 编号 | 物理行为 | 可测指标（本测试真实计算的量） | 阈值 | 阈值来源 | 对应已有测试文件 | 本自动化测试函数 | 实测摘要（运行后填写） |
|---|---|---|---|---|---|---|---|
| 1 | 固定掩模/照明/聚焦，剂量扫描 CD 按模型方向单调 | `EuvProcessSweep::run` 在 dose 24/27/30/33/36 mJ/cm²、defocus=0 下的 CD(nm) | 各点有限且 >0；相邻严格递增（`cd[i] > cd[i-1]`），不出现非单调 | 任务卡 PR2-01/04 验收 + PR2-07 的 24~36 mJ/cm² 教学扫描网格；方向由冻结链极性推导：`Sweep.cpp::center_line_shift` 把透光区移到中心→中心薄（显影开口），按 `Develop.h:129-131` 中心薄时显影越强 CD 越大（红线禁的是非单调，不规定符号） | `core/tests/test_dill.cpp`、`test_develop.cpp`、`test_process_window.cpp` | `test_redline_1()` | |
| 2 | 离焦/像差↑ → NILS 下降 | `EuvAerialImage::nils(0.3, 32)` 在 defocus 0/50/100/150/200 nm 的值 | 各点有限且 >0；相邻严格递减 | `docs/pr1_acceptance.md` §1 第 3 项：NILS(0)=8.367337523 → NILS(200nm)=1.258712375；`test_imaging.cpp::test_defocus_nils` 断言 `nils_blurred < nils_sharp` | `core/tests/test_imaging.cpp` | `test_redline_2()` | |
| 3 | 照明形状/σ 改变 → 成像输入与结果改变 | 三形状 `EuvIllumination::sampled_grid()` 两两 L1、`second_moment_x/y` 差；σ=0.3→0.9 的 aerial image mean L1 | 两两 L1 > 0.05、\|dMx\| > 0.01、\|dMy\| > 0.01；σ 切换 mean L1 > 1e-4 | 任务卡 PR1-05 验收原文（L1>0.05、二阶矩差>0.01）；PR1-08 验收原文 + `docs/pr1_acceptance.md` §1 第 4 项 mean L1=0.047620829（阈值 1e-4） | `core/tests/test_illumination.cpp`、`test_imaging.cpp` | `test_redline_3()` | |
| 4 | 泊松统计 + LER/LWR 剂量单调 | `EuvPhotonStats::sample_series(λ=100, seed=12345, n=4096)` 的均值/方差与逐点复现；`EuvStochasticModel::apply_shot_noise` 的 CV；`EuvLineEdgeRoughness::synthetic_edge/measure` 的 LER_3σ（dose 10/30/90） | 均值相对误差 <3%、方差相对误差 <8%；固定种子 4096/4096 逐点相同；CV 相对理论值误差 <30%；CV 与 LER_3σ 随剂量严格递减 | 任务卡 PR1-04 验收（λ=8/100 均值/方差误差 <3%/8%）；`test_stochastics.cpp::test_poisson_statistics` 预置 30%；PR2-02/PR2-05 验收实测 CV 0.0102/0.0059/0.0034、LER 5.196/3.0/1.732 | `core/tests/test_source.cpp`、`test_stochastics.cpp`、`test_metrology.cpp` | `test_redline_4()` | |
| 5 | 显影阈值变化 → CD 单调响应 | `EuvDevelopment::cd_from_profile` 对固定高斯模糊线宽剖面在阈值 0.2/0.4/0.6 的 CD(nm) | 各点有限且 >0；严格递减 | 任务卡 PR2-04 验收 + `test_develop.cpp::test_redline5_threshold_cd`：CD 50.13/43.04/36.96 nm 递减；方向推导为中心厚剩余胶线阈值越高越窄 | `core/tests/test_develop.cpp` | `test_redline_5()` | |
| 6 | Bossung 曲线形状合理、无数值伪影 | `EuvProcessSweep::run` 在固定 dose=30、defocus -100/-50/0/+50/+100 nm 的 CD(nm) 与 \|CD−target\| | 中心（defocus=0）偏差最小；向两端严格增大；相邻 CD 跳变 ≤ 25 nm（半目标 CD 50 nm）；端点偏差 > 最佳偏差 + 0.5 nm | 任务卡 PR2-07 验收：`test_process_window.cpp::test_bossung_shape` 的 25 nm/0.5 nm 固定阈值；实测对称钟形 -100→72.6 / 0→50.6 / +100→72.6 nm | `core/tests/test_process_window.cpp` | `test_redline_6()` | |
| 7 | 诚实性/精度话术红线 | 10 个有 `metadata_json()` 的物理模块逐条 parse；`fidelity_level` 与所有字符串字段禁用词；薄掩模非工程级/M3D 标注 | `fidelity_level` 存在且逐字等于 `EuvConstants::fidelity_level`（`teaching_v0.1`）；肯定式"工程级/真值/可流片"出现即 FAIL；覆盖模块数 ≥8 | 任务卡 §0 规则 7、PR1-06 验收（薄掩模非工程级、M3D 不在范围）、PR2-02/04/05 话术约束 | `core/tests/test_mask.cpp`、`test_imaging.cpp`、`test_stochastics.cpp`、`test_develop.cpp`、`test_metrology.cpp`、`test_metrics.cpp` | `test_redline_7()` | |

## 阈值与判定口径补充

- **红线 1/5 的"严格单调"是没有数值容差的方向断言**：只判定模型推导方向，不引入"允许小幅回弹"的宽松判据。红线 1 的方向不是"剩余胶线越曝越窄"的直觉：本链中心是显影开口，实测 dose 24→36 mJ/cm² 时 CD 由 48.83 nm 严格增至 52.08 nm；初次按递减方向实现时 4/4 相邻点 FAIL，核对 `Sweep.cpp` 与 `Develop.h:129-131` 后修正断言符号（严格性未变）。若架构师要求 CD 语义为剩余胶线宽度，这是模型口径问题，需另行决策，本卡不改物理源码。
- **红线 3 的三形状 L1 为未归一逐点和**（与 PR1-05 口径一致），σ 切换用逐像素 L1 的均值（与 PR1-08 口径一致）；两种口径不可互换。
- **红线 4 的泊松矩阈值 3%/8% 与 CV 阈值 30% 均取自既有验收的固定阈值**，不按实测结果反推；λ、剂量、种子、样本数在源码中固定。
- **红线 7 禁用词按"紧邻否定修饰"判定**（架构师 2026-12-04 收紧）：任务卡同时要求输出"薄掩模近似，非工程级"（PR1-06）与本条"不得含工程级/真值"，字面上冲突；本测试把「非工程级」「也不是工程级参数」「不产出'真值/可流片'结论」等**紧邻否定修饰的免责声明**识别为合规，把无紧邻否定修饰的肯定式措辞判为 FAIL。判定只看禁用词前紧邻 24 字节（容纳"不产出真值/可流片"这类跨词结构）、遇强句读（。；;!）截断，防止跨句复用远处否定词。字面命中次数全部计入并打印，便于人工复核。
  - **收紧原因**：初版用"前 24 字节窗口内出现任一否定词即合规"，架构师独立探测证实其会放过肯定式宣称——如 `非工程级; 结果是工程级精度` 中第二处"工程级"被误判为免责。收紧后该样例第二处被正确判为 FAIL，而源码中 4 处真实免责（均为"非工程级"/"不产出'真值/可流片'结论"）仍识别为合规。此处是修复漏判，不是放宽阈值。
- **薄掩模子项人工核对**：`EuvThinMask::metadata_json()` 当前没有 `notes/ref` 中的"非工程级/M3D"字段，`EuvThinMask.h` 也没有可运行时检查的标注字符串常量（仅在文件头注释第 9 行写有"非工程级；M3D 效应不在本模型范围内"）。按任务卡许可，未修改 `core/src`，本子项在测试中打印 `[REDLINE 7] MANUAL`，在本 README 登记为人工核对，不作为自动 PASS。
- `EuvMetrics` 没有 `metadata_json()`，按其公开 `to_json()` 追加核对（不计入 ≥8 个模块名额）。

## CI 约束

**任何红线失败都阻断该次提交**：`test_redlines.exe` 返回非 0 即视为构建/验收失败。CI 强制执行由架构师在 CMake / CI 层集成（本卡不修改 `CMakeLists.txt`、构建脚本、`ci.yml` 或 `docs/*`）。
