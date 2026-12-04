# ADR-12：`device_view` 命令变更说明（PR6-01 契约冻结）

> 日期：2026-12-04  
> 状态：冻结（PR6-01）  
> 依据：`EUV虚拟系统-设备可视化规划-v0.1.md` §3 / §4 / §5，`任务卡-设备可视化-v0.1.md` PR6-01  
> 教学级 L0 / 非工程级：本文只冻结教学示意协议，不声明任何精度等级，不接真实机台参数。

## 1. 变更来源与范围

- `{"cmd":"device_view",...}` 不是临时新增命令：`EUV虚拟系统-设备可视化规划-v0.1.md` §5
  已将 `device_view` 列为 PR6 的统一内核命令，ADR-12 只把该行协议冻结为可校验契约。
- 本卡只做 PR6-01：ADR 文档、schema 文档、请求校验器与契约测试。
- **本卡不注册命令**：不修改 `core/src/api/Session.cpp` 的命令表，`euv_exec` 目前仍不识别
  `device_view`；命令接线由 PR6-06 完成。
- **本卡不生成光路**：不写几何、布局、追迹、时序或故障效果；组件/光线/命中/指标由
  PR6-02~05 实现，PR6-06 组装。
- 核心实现全部自研；参考项目 latticeKernel 仅用于通用架构思路，未复制代码、文件、
  着色器或数据结构定义。
- 校验器不使用 `<random>`、时钟或全局可变状态；同一输入始终得到同一判定。

## 2. 冻结边界：C ABI 不变

- 不修改 `core/include/euv/api.h` 中任何函数签名：
  `euv_create / euv_destroy / euv_exec / euv_field / euv_cancel / euv_last_error / euv_version`
  全部保持原样。
- 不修改 `EuvField` 结构及其 `data / width / height / dx_nm / dy_nm` 字段。
- 不新增 C ABI 函数，不让 C++ 类型或异常跨越 C ABI。
- 变更只增加命令名 `device_view` 与 `euv_exec` 的 JSON 请求/响应协议；既有的
  `scenario` 等命令语义不变。
- 本阶段校验器只返回 `EuvDeviceViewStatus::InvalidArgument` 语义与可读错误文本，
  **不直接写 C ABI 错误码**；到 PR6-06 再映射为 `EUV_ERR_INVALID_ARG` 与
  `euv_last_error`。

## 3. 固定声明

- 视图：2D 前视图 XZ 平面，Y 不参与；不是 3D 视图。
- 长度单位：`du`（device unit）为纯教学单位，不绑定 nm/m，不表示真实机台尺寸。
- 时间单位：`tu` 沿用 PR5 教学抽象，不绑定物理秒，不接真实机台时序。
- 结果标记：`fidelity_level = "teaching_v0.1"`、`teaching_scale = true`、
  `non_engineering_grade = true`、`source = assumption`。
- 所有输出必须带教学级 L0 / 非工程级说明；不承诺真值、工程级、可流片或绝对精度。

## 4. 请求 schema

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

| 字段 | 必填 | 类型 / 约束 | 默认值 |
|---|---|---|---|
| `cmd` | 是 | JSON 字符串，必须等于 `device_view` | 无 |
| `config` | 否 | 若存在必须是 JSON 对象；省略表示不提供覆盖配置 | 省略 |
| `time_tu` | 否 | JSON number，有限且 `>= 0` | `0.0` |
| `ray_count` | 否 | JSON integer，范围 `[5, 201]` | `21` |
| `seed` | 否 | JSON integer，范围 `[0, 4294967295]` | `1` |
| `fault` | 否 | 字符串枚举：`none` / `source_power_drop` / `stage_desync` / `contamination_spike` / `combined` | `"none"` |

严格类型校验，禁止静默回退：布尔不是 number/integer，`21.0` 不是 integer，
未知 `fault`、`config` 为数字/数组/null 都判为非法。完整字段表见
`docs/schema/device_view_v0.1.md`。

## 5. 成功响应 schema（`euv_exec` 的 `result` 对象）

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
  }
}
```

- `status` 固定 `"ok"`；`plane` 固定 `"XZ"`；`units` 固定 `"du"`；
  `time_tu` 回显请求值（教学单位 `tu`）。
- `components` / `rays` / `hits` 是本命令的大数组 JSON，不新增 `euv_field` 语义，
  不调用 `euv_field`。
- `metrics` 的四个字段均为教学相对量，不表示真实 EUV 功率或机台产率。
- 外层信封遵循 `docs/schema/result_v0.1.md` 的 `ok / result / notes` 约定。

## 6. 错误约定

| 情形 | 本卡校验器 | PR6-06 命令层约定 |
|---|---|---|
| `cmd` 缺失、非字符串或错名 | `InvalidArgument` + 可读错误 | `EUV_ERR_INVALID_ARG` + `last_error` |
| `config` 非对象 | `InvalidArgument` + 可读错误 | 同上 |
| 字段类型错、非有限数、越界、未知 `fault` | `InvalidArgument` + 可读错误 | 同上 |
| 成功 | `Ok`，仅此时输出有效 | `EUV_OK`，返回 §5 响应 |

失败时不产生 `result` 对象，不静默改用默认值；校验器失败时不写出部分解析结果。

## 7. 影响范围

- **CLI**：本卡无 CLI 改动。PR6-07 再新增 `euvcli device-view`，退出码 0/2/3/4 语义不变。
- **UI**：本卡无 UI 改动。PR6-08 再新增 XZ 面板；面板必须显示 `du/tu` 与教学级 L0 /
  非工程级提示。
- **测试**：新增 `core/tests/test_device_contract.cpp`，直接构造 JSON 调用 `DeviceSchema`，
  不依赖命令是否注册；已纳入 CMake 与手工 MSVC 双轨。
- **构建**：新增 `core/src/device/DeviceSchema.{h,cpp}`；已纳入 `CMakeLists.txt` 与
  `scripts/build_msvc.ps1`，两条轨均保留 `/utf-8` 以承载中文精度话术。
- **未变**：`Session.cpp` 命令表、C ABI 头文件、`EuvField` 结构、PR0~PR5 既有命令语义。

## 8. 后续卡片边界

PR6-02~05 负责几何/布局/追迹/故障效果；PR6-06 负责把校验器接入 `euv_exec`；
PR6-07/08 负责 CLI/UI；PR6-09 做集成验收。任何对本文请求/响应字段、C ABI 或
既有命令语义的修改都必须另开 ADR。
