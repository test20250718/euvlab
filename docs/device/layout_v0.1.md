# PR6-03 · 设备 XZ 布局与参数映射 v0.1

> 固定声明：**教学级 L0 / 非工程级**。本模块只生成前视图 XZ 平面上的教学示意布局；**不接真实机台参数**，**不声明物理精度**，**不代表真实机台坐标**。所有结论仅用于教学示意与确定性回归。

## 1. 坐标与单位

- 平面：前视图 **XZ**，`x` 水平、`z` 竖直；观察方向沿 Y，Y 不参与本模块。
- 长度单位固定为 `du`（device unit），纯教学抽象单位，**不绑定 nm/m**，无物理换算。
- `du/tu` 均为教学抽象单位；本卡只产生 `du` 坐标，不产生时间量。
- 实现：`core/src/device/DeviceLayout.{h,cpp}`；测试：`core/tests/test_device_layout.cpp`。
- 依赖：复用 PR6-02 的 `EuvDeviceVec2`、`euv_device_vec_*`、`euv_device_reflect`；不重复实现几何基础。不使用 `<random>`、时钟或全局可变状态。

## 2. 组件表

| id | kind | 教学示意几何（du） | 说明 |
|---|---|---|---|
| `point_source` | `point_source` | 单点 `(-220, 0)` | 教学点光源，发射扇形角由 `source.sigma` 映射 |
| `droplet_stream` | `droplet_stream` | `(-220, 80) → (-220, -80)` | 锡滴流示意线；只动画，不参与光线求交 |
| `laser_beam` | `laser_beam` | `(-280, -50) → (-220, 0)` | 入射激光示意线；只动画 |
| `collector_mirror` | `mirror_polyline` | 中心 `(-150, 0)`，长 `60` | 收集镜教学折线，参与求交与反射 |
| `illumination_mirror` | `mirror_polyline` | 中心 `(-60, 60)`，长 `60` | 照明镜教学折线 |
| `mask` | `mask_segment` | 中心 `(60, 80)`，按反射方向自动定向，长 `60` | 反射式掩模教学示意；中心光线经掩模折向投影镜 1 |
| `projection_mirror_1` | `mirror_polyline` | 中心 `(150, 20)`，长 `60` | 投影镜组第一段 |
| `projection_mirror_2` | `mirror_polyline` | 中心 `(200, -20)`，长 `60` | 投影镜组第二段 |
| `wafer` | `wafer_segment` | 中心 `(250, -40)`，长 `40` | 晶圆胶层线段，接收教学命中点 |
| `stage` | `stage` | 以 `(250, -55)` 为中心的示意框 | 平台示意框，随 `defocus` 做 Z 平移 |

每个组件 JSON 对象均包含 `id`、`kind`、`points`、`label`、`fidelity_level`；`points` 是 `[x, z]` 数组。镜面折线由入射参考点、出射参考点与固定中心构造：

1. `d_in = normalize(center - incoming_reference)`，`d_out = normalize(outgoing_reference - center)`；
2. `n ∝ d_in - d_out`，再用 `euv_device_reflect(d_in, n)` 校验得到 `d_out`；
3. 镜面线段垂直于 `n`，总长固定 `60 du`；端点为 `center ± 30 * tangent`。

## 3. 固定教学锚点（du）

| 位置 | x | z |
|---|---:|---:|
| 光源 / 打靶点 | -220 | 0 |
| 收集镜中心 | -150 | 0 |
| 照明镜中心 | -60 | 60 |
| 掩模中心 | 60 | 80 |
| 投影镜 1 中心 | 150 | 20 |
| 投影镜 2 中心 | 200 | -20 |
| 晶圆中心 | 250 | -40 |

锚点是内部固定常量，不通过配置暴露真实尺寸，也不随参数映射改变。

## 4. 配置校验

`config` 可为 `nullptr`（等同空对象）或 JSON object。只读取以下已知字段；**未知字段一律忽略**：

| 字段 | 类型 | 有限 | 范围 |
|---|---|---|---|
| `source.sigma` | number | 是 | `[0, 1]` |
| `source.dose` | number | 是 | `[1, 100]` |
| `optics.na` | number | 是 | `[0.1, 0.6]` |
| `optics.defocus` | number | 是 | `[-200, 200]` |
| `resist.peb.diffusion_nm` | number | 是 | `[0, 30]` |

已知字段类型错、非有限数或越界：返回 `false` + 可读中文 `error`，**不静默回退**，且**不写 `out`**（不产生部分结果）。成功时清空 `error`。

## 5. 参数映射（全部 `source = assumption`）

| 参数 | 教学映射公式 | 影响范围 |
|---|---|---|
| `source.sigma` | `emission_half_angle_deg = 8 + 12 * sigma`（度） | 只改发射扇形角；不改锚点 |
| `source.dose` | `dose_brightness_factor = dose / 30`（教学相对亮度） | 只改亮度；不改几何 |
| `optics.na` | `projection_spread_du = 2 + 6 * (0.6 - na)`（du） | 只作为投影宽度提示；不改锚点 |
| `optics.defocus` | `defocus_offset_du = 0.05 * defocus_nm`（du） | 只平移 `wafer` / `stage` 的 Z；不改镜面 |
| `resist.peb.diffusion_nm` | 原值写入 `mapping.peb_diffusion_nm` | 只写元数据；不改几何 |

默认值：`sigma = 0.7` → `16.4°`；`dose = 30` → `1.0`；`na = 0.33` → `3.62 du`；`defocus = 0` → `0 du`；`peb_diffusion_nm = 5`。

上述公式都是**教学假设**，不是物理模型、不是标定结果、不是真实机台参数接口。

## 6. JSON 输出

`euv_device_layout_to_json()` 输出对象含 `components` 与 `mapping`。`mapping` 字段：`emission_half_angle_deg`、`dose_brightness_factor`、`projection_spread_du`、`defocus_offset_du`、`peb_diffusion_nm`、`source = "assumption"`、`fidelity_level = "teaching_v0.1"`。数值由 nlohmann/json 以最短往返形式输出，可无损还原 `double`，等价于 17 位有效数字精度；相同输入逐字节一致。

## 7. 边界

- 这不是真实机台坐标，不接真实机台参数，不声明物理精度。
- 本模块不追迹光线，不产生 `intensity`、`throughput`、`uniformity` 等结果字段，也不注册命令、不改 C ABI 或 `EuvField`。
- 镜面/反射几何只用于教学示意，不表示真实 EUV 多层膜反射率或光学像差。
- 架构师对抗验证：掩模不能写死为竖直线段，否则中心光线会被弹回照明侧；现按反射方向构造，并由 `test_device_layout` 断言五个反射式元件的中心光线方向。
