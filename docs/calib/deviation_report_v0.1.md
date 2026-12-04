# PR4-06 自研偏差报告 v0.1

> 教学级 L0 / 非工程级。本文描述 `core/src/calib/DeviationReport.{h,cpp}` 的 JSON / CSV 输出结构、溯源规则、统计定义、校验与失败语义。本报告不修改 C ABI、CLI/UI 或构建脚本。

## 1. 接口

```cpp
bool euv_build_deviation_report(const EuvDeviationReportInput& input,
                                EuvDeviationReport& output,
                                std::string* error);
```

输入包含 `report_id`、`fidelity_level`、`fitted_params`（拟合参数及区间）、`comparisons`（预测与实测对照点）、`notes`。输出包含 `json` 与 `csv` 两个字符串。函数不使用时钟、随机数或全局状态；相同输入产生逐字节相同的 JSON 与 CSV。

## 2. JSON schema

输出为 UTF-8 JSON 对象，字段顺序固定，数值类型为 JSON number：

```json
{
  "ok": true,
  "report_id": "string",
  "fidelity_level": "string",
  "disclaimer": "teaching-scale L0 / non-engineering-grade; trend assistance only",
  "fitted_params": [
    {
      "key": "string",
      "value": 0.0,
      "unit": "string",
      "low": 0.0,
      "high": 0.0,
      "source": "string",
      "fidelity_level": "string",
      "note": "string",
      "provenance": {
        "value": "fitted from <source>",
        "interval": "bootstrap from <source>"
      }
    }
  ],
  "comparisons": [
    {
      "dose_mJ_cm2": 0.0,
      "defocus_nm": 0.0,
      "measured_cd_nm": 0.0,
      "predicted_cd_nm": 0.0,
      "residual_nm": 0.0,
      "sigma_nm": 0.0,
      "sample_count": 0,
      "source": "string",
      "provenance": "measurement source: <source>"
    }
  ],
  "summary": {
    "count": 0,
    "mean_abs_error_nm": 0.0,
    "max_abs_error_nm": 0.0,
    "rmse_nm": 0.0,
    "derived_from": "comparisons"
  },
  "notes": ["string"]
}
```

`residual_nm = predicted_cd_nm - measured_cd_nm`。`disclaimer` 是固定文案，不随输入变化。

## 3. CSV schema

表头固定为 16 列：

```
section,key,dose_mJ_cm2,defocus_nm,measured_cd_nm,predicted_cd_nm,residual_nm,sigma_nm,sample_count,value,low,high,source,fidelity_level,note,provenance
```

行顺序与内容：

| section | 行数 | 填写列 |
| --- | --- | --- |
| `fitted` | 每个 fitted param 一行 | `key`、`value`、`low`、`high`、`source`、`fidelity_level`、`note`、`provenance` |
| `comparison` | 每个 comparison 一行 | `dose_mJ_cm2`、`defocus_nm`、`measured_cd_nm`、`predicted_cd_nm`、`residual_nm`、`sigma_nm`、`sample_count`、`source`、`provenance` |
| `summary` | 固定三行：`mean_abs_error`、`max_abs_error`、`rmse` | `key`（统计量名）、`value`（统计量值）、`source = derived_from: comparisons`、`provenance = computed from comparison rows` |

未使用的列留空。字段含逗号、双引号、换行或回车时用双引号包裹并把内部双引号翻倍；数值用 `std::setprecision(17)` 与 classic locale 格式化。行间以 `\n` 分隔，末尾不额外加换行；总行数 = 1（表头）+ fitted 数 + comparison 数 + 3。

## 4. 溯源规则

- 每个 fitted param 的 `value` 记为 `fitted from <source>`，`low/high` 记为 `bootstrap from <source>`；CSV 的 `provenance` 合并两者。
- 每个 comparison 的 `residual_nm` 及其他数值来自该行的量测记录，`provenance` 记为 `measurement source: <source>`。
- summary 的三个统计量只由 `comparisons` 行计算，`derived_from = "comparisons"`（CSV 中写在 `source` 列），`provenance` 记为 `computed from comparison rows`。
- 每一行 CSV 的 `provenance` 列必须非空；任何数值都能沿所在行回溯到对应的输入来源或计算规则。
- 输入未提供来源文本时报告直接失败，不生成“来源未知”的占位数值。

## 5. 禁用话术

报告正文与错误文案不得包含以下子串：`真值`、`可流片`、`绝对精度`。校验会扫描 `report_id`、`fidelity_level`、fitted param 的 `key/unit/source/fidelity_level/note`、comparison 的 `source` 以及全部 `notes`；命中任一子串即返回失败。注意这是精确子串匹配：`非工程级`、`教学级 L0`、`teaching-scale L0 / non-engineering-grade` 均允许使用，不因包含“工程级”三字而被拒绝。

## 6. summary 统计定义

记 `N = comparisons.size()`，`r_i = predicted_i - measured_i`，`a_i = |r_i|`，`M = max(a_i)`：

- `count = N`；
- `max_abs_error_nm = M`；
- `mean_abs_error_nm = (1/N) * sum(a_i)`；
- `rmse_nm = sqrt((1/N) * sum(a_i^2))`。

实现先把 `a_i` 按 `M` 归一化再求均方，最后乘以 `M`，避免极端但有限的输入导致平方溢出；均值用递推形式。三种统计量都检查有限性，若结果非有限则报告失败。`comparisons` 为空时输入校验已拒绝，不做除零。

## 7. 输入校验与失败语义

- `report_id`、`fidelity_level` 必须非空；`fitted_params`、`comparisons` 必须非空。
- 每个 fitted param：`key`、`unit`、`source`、`fidelity_level` 非空；`value`、`low`、`high` 有限；`low <= value <= high` 且 `low <= high`。
- 每个 comparison：全部数值有限；`dose > 0`、`measured_cd > 0`、`predicted_cd > 0`、`sigma >= 0`、`sample_count >= 1`、`source` 非空。
- 成功返回 `true`，`json`/`csv` 均非空，`error`（若非空指针）清空。
- 失败返回 `false`，写入明确且不含禁用话术的 `error`，`output` 保持调用前内容不变；`error` 可以传 `nullptr`。

## 8. 诚实性声明

- 本报告的文本生成、CSV 转义、统计汇总与校验均为本卡自研实现；没有 fork、移植或逐行翻译任何开源报告库，也没有引入新依赖（JSON 序列化使用仓库已内置的 nlohmann/json）。
- 拟合区间是本教学流程的 bootstrap 散布示意，**不是**真值边界、工程公差或可流片依据；报告只用于趋势辅助。
- 客户数据仅在本机/本地工作区使用，未经许可不上传；报告须保留数据来源与不确定性等级。
- 本卡不 commit/push；新增源文件、测试与本文档的构建/测试集成由架构师负责。
