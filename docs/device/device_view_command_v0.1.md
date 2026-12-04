# PR6-06 · `device_view` 内核命令接线 v0.1

> 固定声明：**教学级 L0 / 非工程级**。本命令只返回 XZ 前视图的教学示意数据；`du`（长度）与 `tu`（时间）均为抽象教学单位，**不绑定 nm/m 或物理秒**，不接真实机台参数，不声明物理精度等级。

## 1. 实现边界

- 实现：`core/src/api/Session.cpp`（新增 `command_device_view`、命令表注册、信封 notes 分支）；测试：`core/tests/test_device_view_command.cpp`（真实 C ABI）。
- C ABI `core/include/euv/api.h` 的函数签名与 `EuvField` 结构**未改动**；`scenario` / `simulate` 等既有命令语义与 notes 字节保持不变。
- 每次请求都重新 `euv_device_build_layout` + `euv_device_trace_rays` 后再 `euv_device_apply_timeline`；后者会原地修改 layout 与 trace，禁止复用已施加过时序的对象。
- 字段顺序固定，同请求逐字节可复现；`notes` 只由外层信封注入，body 内不重复。

## 2. 请求

```json
{
  "cmd": "device_view",
  "config": {
    "source": {"shape": "circle", "sigma": 0.7, "dose": 30},
    "optics": {"na": 0.33, "defocus": 0},
    "resist": {"peb": {"diffusion_nm": 5}}
  },
  "time_tu": 0.0, "ray_count": 21, "seed": 1, "fault": "none"
}
```

| 字段 | 必填 | 约束 | 默认值 |
|---|---|---|---|
| `cmd` | 是 | 字符串 `device_view` | 无 |
| `config` | 否 | JSON 对象；内部字段由 `euv_device_build_layout` 严格校验 | 空对象 |
| `time_tu` | 否 | 有限 number，`>= 0` | `0.0` |
| `ray_count` | 否 | JSON integer，`[5,201]` | `21` |
| `seed` | 否 | JSON integer，`[0,4294967295]` | `1` |
| `fault` | 否 | `none` / `source_power_drop` / `stage_desync` / `contamination_spike` / `combined` | `none` |

顶层由 `euv_device_view_validate_request` 校验；`config` 内部已知字段（`source.sigma` `[0,1]`、`source.dose` `[1,100]`、`optics.na` `[0.1,0.6]`、`optics.defocus` `[-200,200]`、`resist.peb.diffusion_nm` `[0,30]`）类型错、非有限或越界均拒绝，不静默回退。

## 3. 成功响应（`euv_exec` 信封）

外层：`{"ok":true,"result":{...},"notes":[...]}`。`notes` 含 `teaching-scale / non-engineering-grade` 与 `2D front view XZ; du/tu are teaching-scale abstract units`。

`result` 字段（固定顺序）：

- `status` = `"ok"`，`fidelity_level` = `"teaching_v0.1"`，`teaching_scale` = `true`，`non_engineering_grade` = `true`
- `plane` = `"XZ"`，`units` = `"du"`，`time_tu` 回显，`seed` 回显，`fault` 回显
- `components`（数组，固定 10 个组件）、`mapping`（布局参数映射对象）
- `rays`（数组）、`hits`（数组）、`metrics{ray_count,hit_count,throughput,uniformity}`
- `animation{droplet_z_du,laser_phase,laser_pulse_on,stage_offset_x_du,intensity_factor,fault}`，供 UI 播放使用

## 4. 错误

| 情形 | 返回值 | `euv_last_error()` |
|---|---|---|
| 非 JSON / 非对象 / 缺 `cmd` | `EUV_ERR_INVALID_ARG` | 可读原因 |
| 顶层字段类型错、非有限、越界、未知 `fault` | `EUV_ERR_INVALID_ARG` | `invalid argument: device_view: ...` |
| `config` 非对象或内部字段非法 | `EUV_ERR_INVALID_ARG` | `invalid argument: device_view: <内层模块原始错误>` |
| 未知命令 | `EUV_ERR_NOT_IMPLEMENTED` | `unknown command: ...` |
| 内部异常 | `EUV_ERR_INTERNAL` | 由 `execute()` 的 catch 统一包装 |

失败响应不含 `result` 对象，也不产生部分结果。

## 5. 边界与对抗验证

- 本命令只提供 2D 前视图 XZ 教学示意；`intensity` / `throughput` / `uniformity` 是相对量，不是真实 EUV 功率、良率或机台产出。
- 故障是 PR6-05 的教学联动，不替代 PR5 的故障统计模型；不接真实机台参数或受控参数，不宣称工程级、可流片或绝对精度。
- 架构师对抗验证：两个不同会话句柄执行同请求逐字节一致；同一会话夹入 `simulate` / `scenario` 后再执行同请求仍逐字节一致；顶层与 `config` 内未知字段被忽略；新命令的 notes 不泄漏到 `simulate`。
- 已知边界：C ABI 的会话池按句柄查找加锁，但同一句柄上的并发 `euv_exec` 未做会话级串行化；UI 应为每个后台作业创建独立会话，不共享同一句柄并发执行。
