# PR6-07 · `euvcli device-view` CLI v0.1

> 固定声明：**教学级 L0 / 非工程级**。`device-view` 只输出 XZ 前视图的教学示意数据；`du`（长度）与 `tu`（时间）为抽象教学单位，不绑定 nm/m 或物理秒。命令只经冻结 C ABI `euv_exec` 调用内核，不直接链接设备模块，不接真实机台参数，不宣称工程级、可流片或绝对精度。

## 1. 命令语法

```text
euvcli device-view [--config <path>] [--time <tu>] [--rays <n>] [--seed <uint32>] [--fault <kind>]
```

`--help` / 无参数输出的 Usage 与 Commands 两段均包含本命令。所有参数均可省略；省略时请求体为 `{"cmd":"device_view"}`，由内核按 `docs/device/device_view_command_v0.1.md` 的默认值处理。

| 参数 | 约束 | CLI 行为 |
|---|---|---|
| `--config <path>` | 文件路径；文件内容必须是 JSON 对象文本 | 原样读入并嵌入请求的 `config` 字段；CLI 不解析物理字段、不校验内部范围，由内核校验。文件打不开或读不出 → exit 3。 |
| `--time <tu>` | 有限数且 `>= 0` | 非法（含 `nan` / `inf` / 负数 / 非数字 / 缺值）→ exit 2。 |
| `--rays <n>` | 十进制整数，`[5,201]` | 非法或越界 → exit 2。 |
| `--seed <uint32>` | 十进制整数，`[0,4294967295]` | 非法或越界 → exit 2。 |
| `--fault <kind>` | `none` / `source_power_drop` / `stage_desync` / `contamination_spike` / `combined` | **CLI 先拒绝未知值** → exit 2；合法值按请求顶层 `fault` 传给内核。 |

未知参数、缺参数值、重复参数（含重复 `--config`）均按 usage 错处理，exit 2，并在 stderr 打印用法。请求成功时 stdout 输出完整 `euv_exec` 信封 JSON（含 `ok` / `result` / `notes`），末尾换行；非 `EUV_OK` 时 stdout 无结果，stderr 打印 `euv_last_error()`，exit 4。

## 2. 退出码

| 码 | 含义 |
|---|---|
| `0` | 成功；完整信封 JSON 已写到 stdout |
| `2` | usage 错：未知命令、未知/重复/缺值参数、`--time`/`--rays`/`--seed` 非法、`--fault` 非五个枚举之一 |
| `3` | 输入文件错：`--config` 指定文件打不开或读不出，stderr 含可读原因 |
| `4` | 内核执行错：`euv_create` 失败或 `euv_exec` 未返回 `EUV_OK`，stderr 含 `euv_last_error()` |

## 3. 真实归档与生成命令

归档目录：`data/examples/cli_outputs/`。两份文件均由构建出的 `euvcli.exe` 真实执行、stdout 重定向生成（沙箱下须把 `euvcli.exe` 与 `euv.dll` 拷到系统临时目录运行，输出重定向回本路径），为单行 JSON、UTF-8 无 BOM，并已用 `python -c "import json; json.load(open(..., encoding='utf-8'))"` 验证可解析。两份归档均为 **v2 拱形布局**（PR7-02/03）的真实输出：光源 `(-176,0)` 朝 −x 发射、IF waypoint `(-70,0)`、`components[].points` 按 `docs/device/layout_v2.md` 锚点重排；旧 v1 链式坐标已不再出现在归档中。

| 文件 | 真实命令 |
|---|---|
| `device_view_default.json` | `euvcli device-view` |
| `device_view_source_drop.json` | `euvcli device-view --fault source_power_drop --seed 1 --time 1.25` |

关键字段：`result.metrics.ray_count` 默认为 `21`；默认归档的三类真实分布为 `wafer_hit=18 / mask_absorbed=1 / missed=2`（以内核返回为准，见 `docs/device/ray_trace_v2.md` §5）；两份归档的 `result.plane` 为 `XZ`、`result.units` 为 `du`、`result.fidelity_level` 为 `teaching_v0.1`、`result.teaching_scale`/`result.non_engineering_grade` 均为 `true`。同请求逐字节可复现，换 seed 输出不同。

### 比较口径

故障效果只看相对教学量，不解释为功率或产率：

1. `result.animation.intensity_factor`：光源/故障联动后的相对强度因子；
2. `sum(hits[].intensity)`：本次追迹所有命中强度的教学相对求和。

本次归档按任务卡固定命令生成，因此 default 的时间基线与 source_drop 不同（`0.0` 对 `1.25`）。比较时以上述两个相对指标为准，`source_power_drop` 的 `intensity_factor` 与命中强度总和均低于默认输出。若需严格隔离故障因素，可用 `euvcli device-view --time 1.25 --seed 1 --fault none` 生成临时基线，只切换 `--fault` 后比较同样两个指标；归档文件仍保留任务卡指定的两条命令。

## 4. 边界

- 仅为 2D 前视图 XZ；Y 不参与，不是 3D/L0 以上设备模型。
- `du` / `tu` 是教学抽象单位；`intensity` / `throughput` / `uniformity` 是相对量，不是真实 EUV 功率、产率或良率。
- 故障注入是 PR6-05 的教学联动，不替代 PR5 的故障统计模型，不用于可靠性定量结论。
- `--config` 文件内容按字节原样嵌入请求，CLI 不解析、不剥离 UTF-8 BOM。带 BOM 的 JSON 会使内核判定为 malformed request JSON 并返回 exit 4；与 PR4 量测 CSV 在解析入口剥离 BOM 的处理不同，请勿混用。
- 不接真实机台参数与受控参数，不宣称工程级、可流片或绝对精度。
