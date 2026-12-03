# PR1-10 数值对照报告模板

> 使用说明：复制本文件为 `report_<日期>_<参考实现名>.md` 后填写。
> **参考实现值列留空或写 `pending external run`；不得编造、不得从网络粘贴数值。**
> 本模板不含任何参考实现数据。

---

## 报告头（填写）

| 项目 | 内容 |
|---|---|
| 报告日期 | `____-__-__` |
| 本内核版本 | `0.1.0-pr0`（取自 `baseline_pr1.json` → `kernel_version`，以实际归档为准） |
| 本内核 fidelity_level | `teaching_v0.1`（L0 教学级，见 `baseline_pr1.json` 各 case） |
| 基线数据文件 | `core/tests/reference_compare/baseline_pr1.json`（由 `collect_baseline.ps1` 真实运行产生） |
| 参考实现名称 | `pending external run`（例如 OpEnUV / Elitho / euvsimulator / EUVlitho） |
| 参考实现版本 | `pending external run`（commit / 包版本 / 发布日期） |
| 参考实现环境 | `pending external run`（OS、Python/PyTorch 或编译器版本、GPU/CPU） |
| 同配置来源 | `core/tests/reference_compare/config_template.json`（标准工况：1D L/S pitch=100nm、cd=50nm、圆光源 σ=0.7、NA=0.33、dose=30mJ/cm²、defocus=0/100/200nm） |
| 阈值来源与当前值 | 项目计划 v0.2 §5.2 提议值：Pearson r ≥ 0.95；CD 相对差 ≤ 10%。调整须书面原因（见文末） |

**精度话术（必读）**：本对照仅针对**教学级 L0** 结果——标量 Hopkins 光源点求和、薄掩模近似、
13.5 nm EUV、忽略吸收层相位与三维掩模效应，PR1 阶段无胶/显影/量测链。
结论不构成工程级精度宣称，不产出"真值 / 可流片"表述。

---

## 对照结果表

> 一行一个工况；"本内核值"从 `baseline_pr1.json` 抄录实际值；
> "参考实现值"必须由操作者在自己环境运行参考实现后填写，当前一律留空 / `pending external run`。

| 工况ID | 配置项 | 本内核值 | 参考实现值（待填） | 差异指标 | 是否超阈值 | 书面原因/解释 |
|---|---|---|---|---|---|---|
| STD-LS100-C50-SIG07-DF000 | mode / source.shape / sigma | teaching / circle / 0.7 | pending external run | — | — | 待填：双方光源形状与 σ 是否同定义 |
| STD-LS100-C50-SIG07-DF000 | mask pitch / cd (nm) | 100 / 50 | pending external run | — | — | 待填：薄掩模近似差异 |
| STD-LS100-C50-SIG07-DF000 | optics NA / defocus (nm) | 0.33 / 0 | pending external run | — | — | 待填：离焦符号约定是否一致 |
| STD-LS100-C50-SIG07-DF000 | dose (mJ/cm²) | 30（配置记录，L0 未消费） | pending external run | — | — | 待填：参考实现是否提供 aerial 级剂量归一化 |
| STD-LS100-C50-SIG07-DF000 | aerial min / max / mean | *见 baseline_pr1.json* | pending external run | 剖面 Pearson r / L1 / L2（待填） | 待判定 | 待填 |
| STD-LS100-C50-SIG07-DF000 | CD (nm) | pending external run（PR2-06 才提取） | pending external run | CD 相对差（待填） | 待判定 | 待填：L0 无 CD 提取链 |
| STD-LS100-C50-SIG07-DF000 | NILS | pending external run（快照剖面可后算） | pending external run | NILS 相对差（待填） | 待判定 | 待填 |
| STD-LS100-C50-SIG07-DF100 | optics NA / defocus (nm) | 0.33 / 100 | pending external run | — | — | 待填 |
| STD-LS100-C50-SIG07-DF100 | aerial min / max / mean | *见 baseline_pr1.json* | pending external run | 剖面 Pearson r / L1 / L2（待填） | 待判定 | 待填 |
| STD-LS100-C50-SIG07-DF100 | CD (nm) | pending external run | pending external run | CD 相对差（待填） | 待判定 | 待填 |
| STD-LS100-C50-SIG07-DF100 | NILS | pending external run | pending external run | NILS 相对差（待填） | 待判定 | 待填 |
| STD-LS100-C50-SIG07-DF200 | optics NA / defocus (nm) | 0.33 / 200 | pending external run | — | — | 待填 |
| STD-LS100-C50-SIG07-DF200 | aerial min / max / mean | *见 baseline_pr1.json* | pending external run | 剖面 Pearson r / L1 / L2（待填） | 待判定 | 待填 |
| STD-LS100-C50-SIG07-DF200 | CD (nm) | pending external run | pending external run | CD 相对差（待填） | 待判定 | 待填 |
| STD-LS100-C50-SIG07-DF200 | NILS | pending external run | pending external run | NILS 相对差（待填） | 待判定 | 待填 |

---

## 差异指标计算口径

设本内核剖面 `a_i`、参考剖面 `b_i`（同采样点、同物理坐标）：

- Pearson `r = Σ(a_i-ā)(b_i-b̄) / sqrt(Σ(a_i-ā)² Σ(b_i-b̄)²)`，阈值 **≥ 0.95**（v0.2 §5.2 提议）；
- L1 相对误差 `Σ|a_i-b_i| / Σ|b_i|`；L2 相对误差 `sqrt(Σ(a_i-b_i)²) / sqrt(Σ b_i²)`（首轮只记录）；
- CD 相对差 `|CD_local-CD_ref|/CD_ref`，阈值 **≤ 10%**（v0.2 §5.2 提议）；
- NILS 相对差 `|NILS_local-NILS_ref|/|NILS_ref|`（首轮只记录）。

本内核大数组经 `euv_field("aerial", ...)` 快照导出，JSON 只含 min/max/mean 摘要；
采集剖面时须用快照，不得用摘要代替全剖面计算 r。

---

## 超阈值处理规则（强制）

1. **禁止删除或改写不利数据。** 一旦某工况指标超阈值，原样保留该行与原始基线 JSON；
   不得通过删行、换工况、悄悄改配置来"让报告变绿"。
2. **必须写书面原因**，"待查 / 未知"不算原因。可选原因类别（可多选，需附具体证据）：
   - **模型层级差异**：本内核为 L0 薄掩模标量 Hopkins；参考实现若含 RCWA / 严格 EM / M3D /
     高 NA 矢量效应 / 完整胶模型，则差异属层级差异，需列出具体缺失物理项；
   - **参数不可用**：参考实现不暴露本内核的某参数（如 dose 在 aerial 级不可用），
     写清缺失字段与采用的替代处理，不得编造替代值；
   - **参考实现限制**：分辨率 / 网格 / 光源采样数 / 归一化约定不同，写清双方数值；
   - **单位或符号约定不一致**：离焦符号、CD 阈值定义、强度归一化基准不同，写清换算关系；
   - **本内核缺陷**：若确认是 L0 实现错误，开新任务卡修复，本报告保留原数据并标注 "known issue + 卡号"。
3. 超阈值项须给出**后续动作**：补做自洽性对照（层级 2）、加测解析解（层级 1）、
   或申请调整阈值。阈值调整须写明新值、理由、批准人，并同步更新 `README.md` 第 4 节；
   **不得静默放宽阈值**。
4. 报告末尾附"参考实现运行记录"：谁、何时、用什么版本与环境、用什么命令产生参考值。
   若参考实现未运行，整份报告保持 `pending external run`，**不得用本内核数值冒充参考值**。

---

## 参考实现运行记录（待填）

| 项目 | 内容 |
|---|---|
| 运行人 / 日期 | pending external run |
| 命令与环境 | pending external run |
| 版本 / commit | pending external run |
| 输出剖面路径（本地，不入仓） | pending external run |
| 备注 | 本仓库不包含参考实现代码、数据文件与着色器 |
