# PR1-10 数值对照框架（方法论 / 基线采集）

> 日期：2026-12-03　适用范围：PR1 成像链（L0 教学级）
> 本目录只建立**对照协议**与**本内核真实运行产生的基线数据**，不写新物理代码。

---

## 0. 红线声明（先读）

1. **参考实现只作数值裁判 / 避坑清单，不进入本仓库交付代码。**
   禁止逐行翻译、移植、fork、复制任何参考项目的代码、数据文件、着色器、脚本、配置或注释；
   禁止联网抓取参考实现源码。本仓库的全部实现均从公开公式与原理独立推导
   （与 `NOTICE` 的"参考边界声明"一致）。
2. **绝不编造参考实现的数值结果。** `baseline_pr1.json` 只包含本内核用 `euvcli` 真实运行
   产生的数据；`report_template.md` 的参考值列必须留空或写 `pending external run`，
   由操作者在**各自环境**运行参考实现后自行填入。
3. 对照的是**教学级 L0 结果**，不构成工程级 / 可流片 / 真值宣称；所有产物带
   `fidelity_level` 与"教学级 / non-engineering-grade"话术。

---

## 1. 三类对照层级

| 层级 | 含义 | 本仓库现状 / 对应测试 |
|---|---|---|
| **(1) 解析解对照** | 与已知数学解逐点比对：FFT 单频复指数与 delta、掩模衍射级数（50% 占空比 c0=0.5、奇数级 1/π、偶数级 0）、Zernike 已知点（Z4=-√3、Z11=√5、Z5=√6·ρ²）、光子统计矩（泊松均值/方差） | 已由各单元测试覆盖：`core/tests/test_fft.cpp`、`core/tests/test_mask.cpp`、`core/tests/test_pupil.cpp`、`core/tests/test_source.cpp`、`core/tests/test_constants.cpp`、`core/tests/test_math_grid.cpp` |
| **(2) 自洽性对照** | 同一物理积分的不同实现路径互相验证：例如近相干条件下光源点求和结果与独立 2D FFT 参考路径逐点一致；离焦相位两种推导一致；光瞳模长守恒 | `core/tests/test_imaging.cpp`（独立 FFT oracle，逐点 0 差）、`core/tests/test_pupil.cpp`、`core/tests/test_illumination.cpp`、`core/tests/test_field.cpp` |
| **(3) 外部参考实现对照** | 本框架（PR1-10）。在**同等配置**下，双方各自环境运行，采集中间量（aerial image 强度剖面等），按第 4 节指标计算差异。**本仓库不含参考实现数据，也不含参考实现代码。** | 本目录：`config_template.json`、`collect_baseline.ps1`、`baseline_pr1.json`（仅本内核）、`report_template.md`（参考值待填） |

层级 (1)(2) 已随 PR1-01~09 全绿；本卡只补层级 (3) 的协议与基线。

---

## 2. 参考项目清单（只列公开事实与 URL，作裁判不作代码源）

信息来源：项目计划 v0.2 §1.2"竞品盘点"的已核实公开信息；本卡执行时**未下载、未复制、未运行**下列任何项目。
本表只记录定位事实与公开地址，供后续人工运行产生参考值；**任何条目都不是本仓库的代码来源**。

| 项目 | 定位（公开描述） | 公开地址 | 本框架用途 |
|---|---|---|---|
| **OpEnUV** | 开源 EUV 全流程模拟器（PyPI 包 `openuv`），覆盖 LPP 等离子体源 → Mo/Si 多层膜 → RCWA 掩模 → Hopkins 成像 → Dill 胶 → CD 量测；PyTorch / Apache-2.0 | https://pypi.org/project/openuv/ | 数值裁判候选（全流程，层级偏高，注意与 L0 的模型层级差异） |
| **Elitho** | Python 开源 EUV 光刻模拟器，支持标准 NA 与 high-NA；见论文 "Elitho: an open-source high-NA EUV lithography simulator" | https://github.com/takahashi-edalab/elitho （论文索引：https://www.scilit.net/publications/34b55ed100b37293444697753f8775b1） | 数值裁判候选（aerial image / pupil 行为） |
| **euvsimulator** | Python/PyTorch 开源 EUV 模拟器：Mo/Si 镜、薄掩模与 RCWA 衍射、部分相干成像、Dill/PEB/显影胶、随机 LER/LWR、工艺窗口；Apache-2.0 | https://github.com/Flowbudget/euvsimulator | 数值裁判候选（薄掩模 Hopkins 对照最贴近 L0） |
| **EUVlitho** | 高 NA EUV 严格电磁仿真（elitho）+ 用 CNN 复现 M3D 参数以加速仿真；JM3 论文支持 | https://github.com/takahashi-edalab/EUVlitho | 数值裁判候选（严格 EM / M3D；与 L0 薄掩模差异须书面说明） |
| **OpenILT / OpenLithoHub** | OpenILT：开源逆光刻技术（ILT）研究平台，PyTorch，解耦仿真/初始化/优化/评估（https://github.com/OpenOPC/OpenILT/）。OpenLithoHub：开源计算光刻工作流、可制造性基准与掩模/EDA 数据引擎 | https://github.com/OpenOPC/OpenILT/ ；https://github.com/OpenLithoHub/OpenLithoHub | 裁判 / 避坑清单（ILT 与可制造性视角；非 L0 正向成像的直接同配置对象） |

> 若上述地址在后续执行时已迁移，以项目官方文档为准；**不要因为找不到代码而修改本仓库的实现**。

---

## 3. 对照协议步骤

1. **同配置**：以 `config_template.json` 为唯一输入源，锁定标准工况
   （1D 线/间距 `pitch=100nm` / `cd=50nm`、圆光源 `sigma=0.7`、`NA=0.33`、
   `dose=30mJ/cm²`、`defocus=0/100/200nm` 三档）。双方使用同一组物理值；
   单位、离焦符号约定、归一化基准必须逐项确认并记录。
2. **双方各自运行**：本内核执行 `collect_baseline.ps1`（脚本调 `euvcli simulate --config <临时配置>`）；
   参考实现由操作者在**自己的环境**按其官方说明运行，本仓库不代为下载或执行。
3. **采集中间量**：优先取 aerial image 强度剖面（本内核大数组走 `euv_field("aerial", ...)`
   快照，不进 JSON；JSON 只含 min/max/mean 摘要）。参考实现应导出同网格、同物理坐标的强度剖面；
   若只能导出标量摘要，须在报告中注明对照粒度下降。
4. **计算差异指标**：按第 4 节定义计算 Pearson r、L1/L2 相对误差、CD 相对差、NILS 相对差。
5. **超阈值写书面原因**：任一项超阈值不得删除数据，按 `report_template.md` 的"超阈值处理规则"
   写明原因（模型层级差异 / 参数不可用 / 参考实现限制 / 单位或符号约定不一致等）。

---

## 4. 差异指标定义与阈值

设本内核剖面为 `a_i`，参考实现剖面为 `b_i`（同采样点、同坐标，i=1..N）：

- **Pearson r**：
  `r = Σ(a_i-ā)(b_i-b̄) / sqrt(Σ(a_i-ā)² · Σ(b_i-b̄)²)`
  衡量形状相关性；对整体强度缩放不敏感。
- **L1 相对误差**：`Σ|a_i - b_i| / Σ|b_i|`
- **L2 相对误差**：`sqrt(Σ(a_i-b_i)²) / sqrt(Σ b_i²)`
- **CD 相对差**：`|CD_local - CD_ref| / CD_ref × 100%`
  （当前 L0 内核不提取 CD，见 PR2-06；在 CD 链就绪前该列填 `pending external run`）
- **NILS 相对差**：`|NILS_local - NILS_ref| / |NILS_ref| × 100%`

**阈值提议（来自项目计划 v0.2 §5.2 验收标准，为提议值）**：
强度剖面 **Pearson r ≥ 0.95**、**CD 相对差 ≤ 10%**。
首轮实测后可按书面原因调整阈值；调整必须记录新阈值、理由与批准人，**不得静默放宽**。
L1/L2 与 NILS 相对差首轮只记录不判定，待积累数据后再设阈值。

> 注意：v0.2 §5.2 原文与 §1.2 清单文件在 PR1-10 执行时不在工作目录中（任务卡内已引用其结论）；
> 数值以任务卡与本节记录为准，归档后由架构师核对原文。

---

## 5. 产物与运行方式

| 文件 | 作用 |
|---|---|
| `README.md` | 本方法论说明 |
| `config_template.json` | 同配置对照输入模板（六组字段 + 三档标准工况） |
| `collect_baseline.ps1` | 本内核基线采集脚本；**真实运行** `euvcli` 并写出 `baseline_pr1.json` |
| `baseline_pr1.json` | 脚本真实产生的基线（status/fidelity_level/width/height/dx_nm/aerial 摘要/notes + 机器信息 + 内核版本），**不含参考实现数据** |
| `report_template.md` | 对照报告模板；参考值列留空待填 |

运行（PowerShell，仓库根目录）：

```powershell
powershell -ExecutionPolicy Bypass -File core\tests\reference_compare\collect_baseline.ps1
```

可选参数：`-CliPath <path>`、`-TemplatePath <path>`、`-OutputPath <path>`。
若沙箱拒绝从工作区树启动 exe（退出码 5），脚本会自行把 exe 与临时配置复制到系统临时目录再运行；
失败一律以非零退出码结束，不会回退到硬编码数值。

---

## 6. 精度话术

本框架对照的是**教学级 L0 结果**：标量 Hopkins 光源点求和、薄掩模近似、13.5 nm EUV、
忽略吸收层相位与三维掩模效应，且 PR1 阶段无胶/显影/量测链。
对照结果只用于教学与避坑，**不构成工程级精度宣称**，也不产出"真值 / 可流片"结论。
