# PR4-07 无数据模式 v0.1

> 教学级 L0 / 非工程级。本文描述"没有标定数据时系统如何诚实降级"的命令契约、CLI/UI 行为与能力边界。冻结 C ABI（`core/include/euv/api.h`）的函数签名、错误码与结构体均未改变；仅在既有命令注册表新增命令字符串 `calibration_status`。

## 1. 触发条件

满足任一条件即进入无数据模式：

- CLI 调用 `euvcli calibration-status` 时未给 `--measurements`；
- 请求中 `measurements` 字段缺失或为空字符串；
- UI 的 `FitCompareView::ui` 收到 `data=None`（尚未提交 `fit_compare` 结果）。

此时内核只报告"数据可用性"，**不进入任何物理计算路径**（不调用 `EuvProcessSweep`，不复用 `fit_compare` 的物理逻辑），因此不存在"无数据时顺手算出 CD"的可能。

## 2. 内核命令契约

请求：

```json
{"cmd":"calibration_status"}
{"cmd":"calibration_status","measurements":"<PR4-01 CSV 文本>"}
```

成功时沿用 `Result` 的 `{ok,result,notes}` envelope；`notes` 与 `result.notes` 都带教学级声明。

无数据（或空字符串）成功片段：

```json
{
  "ok": true,
  "result": {
    "status": "trend_only",
    "fidelity_level": "teaching_v0.1",
    "notice": "无标定数据；仅显示趋势；不输出绝对 CD 预测",
    "allowed": ["trend", "sensitivity", "shape"],
    "absolute_cd_prediction": null
  },
  "notes": ["teaching-scale / non-engineering-grade", "...教学级 L0 / 非工程级..."]
}
```

合法 CSV（PR4-01 schema，表头 + 数据行）成功片段：

```json
{
  "ok": true,
  "result": {
    "status": "calibration_data_available",
    "fidelity_level": "teaching_v0.1",
    "measurement_count": 3,
    "notice": "已有标定数据，可用于实测与预测对比/拟合；仍为教学级 L0、非工程级，不作为工程级 CD 预测结论",
    "allowed": ["trend", "sensitivity", "shape", "comparison", "fit"],
    "absolute_cd_prediction": null
  }
}
```

非法 CSV（坏表头、NaN、无数据行等）返回 `EUV_ERR_INVALID_ARG`，`euv_last_error` 含 `calibration_status: invalid measurements CSV: ...`，错误风格与 `fit_compare` 一致。`measurements` 字段存在但不是 JSON 字符串（数字、`null`、数组等）同样返回 `EUV_ERR_INVALID_ARG`，错误为 `calibration_status: measurements must be a JSON string`；不得静默降级为 `trend_only`。CSV 只做结构校验与计数，不做物理推导。

**绝对预测禁令**：两种成功结果中 `absolute_cd_prediction` 均为 `null`（或缺失）；任何分支都不出现 `cd_nm` 数值预测字段。

## 3. 趋势允许清单

无数据时只允许定性内容：

| 允许项 | 含义 |
|---|---|
| `trend` | 剂量/离焦变化的单调方向、相对形状等趋势性描述 |
| `sensitivity` | 哪个参数更敏感的定性排序，不给出绝对数值结论 |
| `shape` | 轮廓/曲线形态的定性比较 |

不允许：绝对 CD 预测、工程级拟合参数、声称来自真实机台的精度承诺。

## 4. CLI 行为

```
euvcli calibration-status
euvcli calibration-status --measurements <path>
```

- 不带 `--measurements`：构造 `{"cmd":"calibration_status"}` 经 `euv_exec` 走 C ABI，打印 trend-only JSON，exit 0。
- 带 `--measurements <path>`：按现有 `read_whole_file` 思路读取文件全文，仅做 JSON 字符串转义后放进请求；CLI 不解析 CSV、不算物理。文件不存在/不可读 → stderr 明确报 `cannot open measurements file: <path>`，exit 3；内核错误 → stderr 输出 `euv_last_error`，exit 4。
- 帮助文本含上述两条用法，不影响 `simulate` / `sweep` / `process-window`。

## 5. UI 行为

`ui/src/panels/fit_compare.rs` 提供可测试的 `no_data_notice()`，文案含"无标定数据""仅显示趋势""不输出绝对 CD 预测"。`FitCompareView::ui` 的 `data=None` 分支用醒目红色加粗文字显示该提示并立即返回：不绘制坐标轴、不渲染任何 CD 数值。有数据时保持原行为。单元测试断言三段关键词齐全，且提示中不含 `cd_nm=` 或任何数字预测。

## 6. 为什么教学 demo 的 simulate 不受影响

`simulate` 是**教学演示**：用固定教学参数展示 aerial image → resist → CD/EPE/LER 的一条链路，其输出带 `fidelity_level=teaching_v0.1` 与"非工程级真值"声明。它不是标定结论，也不读取量测数据，因此：

- 教学 demo 可以照常输出演示用 CD，用于理解物理链路；
- 但无标定数据时，任何"对比/拟合/预测"面板都不得把这些演示数字包装成绝对 CD 预测；
- `calibration_status` 只回答"有没有可用的标定数据"，不改变 `simulate` 的语义。

## 7. 诚实性声明

本实现为自研；不承诺工程级绝对精度。无数据时明确说"无标定数据"，有数据时也只说"可用于对比/拟合"而非"已标定成功"。量测 CSV 的来源由调用方提供，系统不声称其来自真实机台；客户数据仅在本机/本地工作区处理，未经许可不上传。
