# `device_view` 契约 v0.1（PR6-01 冻结）

> 状态：冻结  
> 依据：`EUV虚拟系统-设备可视化规划-v0.1.md` §4 / §5，`任务卡-设备可视化-v0.1.md` PR6-01  
> 教学级 L0 / 非工程级：本 schema 只描述教学示意协议，不声明任何精度等级，不接真实机台参数。

## 0. 固定声明

- 视图固定为 **2D 前视图 XZ 平面**，Y 不参与；不提供 3D 视图。
- 长度单位固定为 `du`（device unit），纯教学单位，不绑定 nm/m，不代表真实机台尺寸。
- 时间单位固定为 `tu`，沿用 PR5 教学抽象，不绑定物理秒。
- `fidelity_level` 固定 `"teaching_v0.1"`；`teaching_scale=true`；
  `non_engineering_grade=true`；`source=assumption`。
- 不承诺真值、工程级、可流片或绝对精度；不接入真实机台参数或受控参数。
- 本卡只冻结契约与校验器：不注册 `device_view` 命令，不生成光路，不调用 `euv_field`。

## 1. 请求

外层仍为 `euv_exec` 的 JSON 字符串；`cmd` 必须是字符串且等于 `device_view`。

```json
{
  "cmd": "device_view",
  "config": {
    "source": { "shape": "circle", "sigma": 0.7, "dose": 30 },
    "optics": { "na": 0.33, "defocus": 0 },
    "resist": { "peb": { "diffusion_nm": 5 } }
  },
  "time_tu": 0.0,
  "ray_count": 21,
  "seed": 1,
  "fault": "none"
}
```

### 1.1 字段表

| 字段 | 必填 | JSON 类型 | 默认 | 约束与说明 |
|---|---|---|---|---|
| `cmd` | 是 | string | 无 | 必须严格等于 `device_view`；大小写敏感，不接受非字符串 |
| `config` | 否 | object | 省略 | 若存在必须是 JSON 对象；数字/数组/null/布尔均非法。省略时不提供覆盖配置，默认值由后续卡片定义 |
| `time_tu` | 否 | number | `0.0` | 必须有限且 `>= 0`；字符串、布尔、NaN、±Inf、负数均非法 |
| `ray_count` | 否 | integer | `21` | 范围 `[5, 201]`；字符串、`21.0`、布尔、`4`、`202` 均非法 |
| `seed` | 否 | integer | `1` | 范围 `[0, 4294967295]`；负数、字符串、`1.0`、`4294967296` 均非法 |
| `fault` | 否 | string | `"none"` | 五值枚举之一，见 §1.2；未知字符串、数字、null 均非法 |

类型严格：JSON 布尔不是 number/integer；带小数点的 `21.0` 不是 integer；
字段存在但类型不符时不得静默回退到默认值。

### 1.2 故障枚举

| `fault` | 含义（教学联动） |
|---|---|
| `none` | 无故障，默认 |
| `source_power_drop` | 教学光源功率跌落示意 |
| `stage_desync` | 教学平台失步示意 |
| `contamination_spike` | 教学污染尖峰示意 |
| `combined` | 上述教学效果叠加 |

故障只改变教学示意，不替代 PR5 的统计模型；具体效果由 PR6-05 定义。

## 2. 成功响应

外层信封遵循 `docs/schema/result_v0.1.md`：`ok=true`，`result` 为下述对象，`notes`
携带教学级提示。`result` 字段与规划 §5.2 一致：

```json
{
  "ok": true,
  "result": {
    "status": "ok",
    "fidelity_level": "teaching_v0.1",
    "teaching_scale": true,
    "non_engineering_grade": true,
    "plane": "XZ",
    "units": "du",
    "time_tu": 0.0,
    "components": [],
    "rays": [],
    "hits": [],
    "metrics": {
      "ray_count": 21,
      "hit_count": 0,
      "throughput": 0.0,
      "uniformity": 0.0
    },
    "notes": ["教学级 L0 / 非工程级；du/tu 均为教学抽象单位"]
  },
  "notes": ["教学级 L0 / 非工程级；du/tu 均为教学抽象单位"]
}
```

| 字段 | 类型 | 固定值 / 约定 |
|---|---|---|
| `status` | string | 固定 `"ok"` |
| `fidelity_level` | string | 固定 `"teaching_v0.1"` |
| `teaching_scale` | bool | 固定 `true` |
| `non_engineering_grade` | bool | 固定 `true` |
| `plane` | string | 固定 `"XZ"`（2D 前视图） |
| `units` | string | 固定 `"du"`；时间单位由 `time_tu` 字段名承载 `tu` |
| `time_tu` | number | 回显请求值；有限且 `>= 0`，单位 `tu` |
| `components` | array | 组件数组；每项含 `id / kind / points / label / fidelity_level` |
| `rays` | array | 光线数组；每项含 `id / points / intensity / bounces / terminated_reason` |
| `hits` | array | 命中数组；每项含 `ray_id / component / x / z / intensity` |
| `metrics` | object | `ray_count / hit_count / throughput / uniformity`，均为教学相对量 |
| `notes` | string[] | 必含教学级 L0 / 非工程级与 `du/tu` 抽象单位说明 |

### 2.1 数组元素约定

- `components[].kind` 仅取
  `point_source / droplet_stream / laser_beam / mirror_polyline / mask_segment /
  wafer_segment / stage`；坐标为 `du`。
- `rays[].points` 为 `[[x,z], ...]` 折线，坐标单位为 `du`；`intensity` 为教学相对值，
  不表示真实 EUV 功率；`bounces` 为非负整数；`terminated_reason` 仅取
  `wafer_hit / missed / mask_absorbed`。
- `hits[].x / hits[].z` 单位为 `du`；`intensity` 为教学相对值。
- `metrics.throughput / metrics.uniformity` 为有限教学相对量，范围 `[0,1]`；
  `ray_count` 为请求值或默认值，`hit_count` 为教学命中计数。

本阶段只冻结字段与枚举；数组的具体取值由 PR6-02~05 生成，PR6-06 组装响应。

## 3. 错误约定

本卡校验器返回 `EuvDeviceViewStatus::InvalidArgument` 语义与可读错误文本，
**不直接写 C ABI 错误码**；PR6-06 再统一映射为 `EUV_ERR_INVALID_ARG` 与
`euv_last_error`，并按 `docs/schema/result_v0.1.md` 返回：

```json
{"ok":false,"error":"invalid argument: 字段 ray_count 必须在 [5, 201] 内","notes":[]}
```

| 情形 | 语义 | 可读错误要求 |
|---|---|---|
| 根节点非对象 | `InvalidArgument` | 说明根节点必须是 JSON 对象 |
| `cmd` 缺失 / 非字符串 / 不等于 `device_view` | `InvalidArgument` | 指明 `cmd` |
| `config` 为数字 / 数组 / null / 布尔 | `InvalidArgument` | 指明 `config` 必须是对象 |
| `time_tu` 非数字 / 非有限 / 负数 | `InvalidArgument` | 指明 `time_tu` |
| `ray_count` 非整数 / `<5` / `>201` | `InvalidArgument` | 指明 `ray_count` 与范围 |
| `seed` 非整数 / 负数 / `>4294967295` | `InvalidArgument` | 指明 `seed` 与范围 |
| `fault` 非字符串 / 未知枚举 | `InvalidArgument` | 指明 `fault` 与五值枚举 |

失败时：不产生 `result` 对象；不静默回退到默认值；校验器失败时不写出部分解析结果。

## 4. 非目标与变更控制

- 不注册命令、不改 `Session.cpp` 命令表、不改 C ABI 函数签名与 `EuvField` 结构。
- 不生成光路、不调用 `euv_field`、不接真实机台参数。
- 任何对本文请求/响应字段、单位、枚举或 C ABI 的修改必须先开 ADR。
