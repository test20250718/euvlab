# PR4 集成验收报告

> 教学级 L0 / 非工程级。本报告记录 PR4「标定工作台」的阶段验收结果、证据与诚实边界。所有结果来自本机真实构建与运行，不把合成数据回归解释为工程级标定能力。

验收脚本：`scripts/acceptance_pr4.ps1`（ASCII-only，五项显式 PASS/FAIL，全部通过才 exit 0）。本机复跑结果：

```text
PASS 1. C++ full build/tests + redlines 7/7 PASS
PASS 2. Synthetic four-parameter regression within fixed tolerances
PASS 3. Deviation report fields complete and banned claims tested
PASS 4. No-data mode: kernel, CLI and UI notice all explicit
PASS 5. DoD inventory: code + tests + docs + demonstrable outputs
PR4 ACCEPTANCE: PASS
```

## 1. C++ 全链与红线

`build_msvc.ps1 -SkipUi` 实测：30 个 C++ 测试全部通过，红线 `REDLINES: 7/7 PASS`。另有 CMake 轨独立复跑：ctest 31/31 全过（含 `test_synthetic_regression`）。两类构建轨都包含新测试，不是只在手工轨验证。

## 2. 合成数据四参数回归

`core/tests/calib/test_synthetic_regression.cpp` 使用真实 `EuvProcessSweep` 前向模型（曝光 → PEB → 显影 → 亚像素 CD），固定种子生成 10 个合成点，并在归一化 `[0,1]^4` 空间用自研 LM 还原四个可拟合参数：

```text
truth      = 30.000000 0.500000 5.000000 0.700000
recovered  = 29.530436 0.474545 5.228579 0.711397
tolerances = 0.6       0.05     0.8      0.02
```

四项误差 `0.470 / 0.025 / 0.229 / 0.011` 均在预设容差内。固定种子两次生成逐位相同。拟合 cost 低于真值 cost 是含噪数据最小二乘的正常结果，不表示真值被“改进”。

## 3. 偏差报告字段

验收脚本同时检查：

- `test_deviation_report` 退出 0 且末行 `all checks passed`；该测试覆盖 JSON/CSV 字段齐全、手算 summary、逐字节可复现、失败时 output 不变、禁用话术与对抗样例。
- `DeviationReport.cpp` 静态包含 `report_id`、`fidelity_level`、`fitted_params`、`comparisons`、`summary`、`notes`、`provenance`、`measured_cd_nm`、`predicted_cd_nm` 等必需字段，缺失数为 0。

当前没有独立的“生成报告 CLI 命令”；报告生成器是 C++ 内部模块，由测试直接调用。这是已知范围边界，不伪称已有产品级导出入口。

## 4. 无数据模式

三层证据齐全：

- `test_no_data_mode` 退出 0：无数据时 `status=trend_only`、能力清单仅 `trend/sensitivity/shape`、成功响应不含 `cd_nm` 绝对预测；非法 CSV 与非字符串 `measurements` 均明确报错，不静默降级。
- 真实 CLI：`euvcli calibration-status` 退出 0，输出含 `trend_only` 与 `absolute_cd_prediction:null`，且全串无 `cd_nm`。归档在 `data/examples/cli_outputs/calibration_status_no_data.json`。
- UI：`no_data_notice_is_explicit_and_has_no_absolute_cd` 测试通过，确认提示含“无标定数据 / 仅显示趋势 / 不输出绝对 CD 预测”且不含任何数字预测。

## 5. DoD 四项

验收脚本检查 29 个文件，缺失 0：

- 代码：`MeasurementCsv`、`ParamRegistry`、`LmFit`、`Uncertainty`、`DeviationReport`、`Session`、`cli/main`、`fit_compare.rs`。
- 测试：CSV、fit_compare、LM、不确定带、偏差报告、无数据模式、合成回归、七条红线。
- 文档：量测 schema、拟合参数 schema、LM、不确定带、偏差报告、无数据模式、合成回归。
- 可演示：三份既有 CLI 输出、无数据状态输出、合成回归输出、PR4 验收脚本。

## 6. 本轮架构师修正

- PR4-07：`measurements` 为数字 / `null` / 数组时原本会被 JSON 类型回退静默当成“无数据”，已改为 `EUV_ERR_INVALID_ARG`，并加入三组对抗测试。
- 复验中发现 Excel 导出的带 UTF-8 BOM 量测 CSV 被误判为坏表头，已在 `MeasurementCsv::parse` 入口剥离一个前导 BOM，加入回归测试与 schema 说明；CLI 带 BOM 文件实测通过。
- PR4-08：初版在原始参数空间拟合会落入局部极小；改为归一化坐标 + 较大中心差分步长，并用宽剂量覆盖拆开剂量比例与 Dill C 的相关性。容差始终预先写死，未按结果反推放宽。

## 7. 诚实边界

- `source.dose` 在 PR4-08 测试前向模型中被明确解释为“剂量轴比例因子的基准值”。这不是产品侧 `fit_compare` 已实现剂量比例拟合，也不改变 `simulate` 语义。
- 未使用任何客户实测数据；合成噪声来自固定 LCG，不能证明真实量测条件下的收敛性、置信覆盖或工程精度。
- 32×32 回归网格只用于测试速度与可重复性，不能直接与 64×64 教学演示的 CD 数值比较。
- 红线第 7 条中的薄掩模 M3D 措辞仍为 `MANUAL` 人工核对项，未伪称自动 PASS。
- UI 提示通过单元测试验证，未做人工点击 GUI 的视觉走查。
- PowerShell 终端对中文可能出现显示乱码；归档文件为 UTF-8，源码与 JSON 内容未损坏。
