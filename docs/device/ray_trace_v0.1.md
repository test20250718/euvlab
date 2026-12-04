# PR6-04 · 设备 XZ 光线追迹 v0.1

> 固定声明：**教学级 L0 / 非工程级**。本模块只在前视图 XZ 平面上生成确定性教学光线折线、相对强度与相对指标；**不接真实机台参数**，**不声明物理精度**，**不代表真实机台坐标**，**不宣称工程级、可流片或绝对精度**。所有结论仅用于教学示意与确定性回归。

## 1. 坐标、单位与依赖

- 平面：前视图 **XZ**，`x` 水平、`z` 竖直；观察方向沿 Y，Y 不参与本模块。
- 长度单位固定为 `du`（device unit），纯教学抽象单位，**不绑定 nm/m**，无物理换算；`tu` 属于后续 PR6-05 的抽象时间单位，本卡不产生。
- 实现：`core/src/device/DeviceRayTrace.{h,cpp}`；测试：`core/tests/test_device_ray_trace.cpp`。
- 依赖：复用 PR6-01 契约、PR6-02 的 `EuvDeviceVec2` / `euv_device_vec_*` / `euv_device_polyline_hit` / `euv_device_reflect`、PR6-03 的 `EuvDeviceLayout` 与组件折线。不重新生成镜面线段，不引入第三方几何库。
- 不使用 `<random>`、时钟或全局可变状态；相同输入逐字段可复现。
- 不改 C ABI、不注册命令、不改 `EuvField`、不改 `Session.cpp`。

## 2. 接口

```cpp
struct EuvDeviceRay {
    int id = 0;                        // 0-based，按扇形采样顺序
    std::vector<EuvDeviceVec2> points; // 起点 + 各段折点，单位 du
    double intensity = 0.0;            // 教学相对值 [0,1]
    int bounces = 0;                   // 实际执行的反射次数（0..5）
    std::string terminated_reason;     // wafer_hit | missed | mask_absorbed
};
struct EuvDeviceHit {
    int ray_id = 0;
    EuvDeviceVec2 point;               // 晶圆命中点，单位 du
    double intensity = 0.0;            // 教学相对值 [0,1]
};
struct EuvDeviceTraceResult {
    std::vector<EuvDeviceRay> rays;
    std::vector<EuvDeviceHit> hits;
    double throughput = 0.0;           // [0,1] 教学相对量
    double uniformity = 0.0;           // [0,1] 教学相对量
};

bool euv_device_trace_rays(const EuvDeviceLayout& layout,
                           double ray_count,
                           const nlohmann::json* config,
                           EuvDeviceTraceResult* out,
                           std::string* error);
std::string euv_device_trace_to_json(const EuvDeviceTraceResult& result);
```

接口微调说明：`ray_count` 用 `double` 而非 `int`，以便在入口显式拒绝 NaN、inf 与非整数；合法取值是 `[5,201]` 内的整数，`JSON` 仍以整数输出。`config` 可为 `nullptr` 或 JSON object，本卡只校验类型、**不读取任何字段**（扇形角、亮度、投影宽度都取自 `layout` 的映射结果）。失败返回 `false`、写可读中文 `error` 且**不写 `*out`**；成功清空 `error`。

## 3. 扇形采样公式

设 `N = ray_count`，`A = layout.emission_half_angle_deg`（由 PR6-03 的 `8 + 12 * sigma` 得到，限制在 `(0,90)` 度，保证方向朝 `+x`），采样序号 `i = 0,1,...,N-1`：

```
u_i     = -1 + 2*i/(N-1)                  // 归一化扇形坐标，端点 u_0=-1, u_{N-1}=+1
theta_i = u_i * A * pi/180                // 弧度
d_i     = (cos(theta_i), sin(theta_i))    // 起点均为 layout.source，方向 x 分量恒 > 0
```

`i=0` 与 `i=N-1` 两个端点都覆盖；`N` 为奇数时 `i=(N-1)/2` 对应中心光线 `theta=0`。

## 4. 固定反射路径与引导规则

固定教学路径：

```
collector_mirror -> illumination_mirror -> mask -> projection_mirror_1
                 -> projection_mirror_2 -> wafer
```

每一步只从 `layout.components` 按 id 取现成折线，调用 `euv_device_polyline_hit` 求最近严格前向交点；交点写入 `points`，`bounces` 在成功反射后加一。没有交点或反射退化时 `terminated_reason = "missed"`，最多 5 次反射。

**教学引导（非物理）**：PR6-03 的 60 du 短镜面对度级扇形非常敏感，严格镜面反射会让绝大多数光线在前两跳脱靶。为了得到可观察的教学扇形，本卡在调用 `euv_device_reflect` 取得实际反射方向后，把出射方向限制在“指向下一元件中心的设计方向”附近 `±0.5°`：

```
r_actual = euv_device_reflect(d, n)          // n 为命中段切线的法线
g        = normalize(next_center - hit)
delta    = atan2(cross(g, r_actual), dot(g, r_actual))
r_out    = rotate(g, clamp(delta, -0.5°, +0.5°))
```

中心光线的镜面就是按参考入射/出射方向构造的，其 `r_actual` 与 `g` 一致，因此中心光线**严格按上述固定路径反射**，并穿过各组件中心锚点。最后一跳 `projection_mirror_2 -> wafer` 的瞄准点做确定性 Z 平移：

```
spread_du = 6 * layout.projection_spread_du * tan(A_rad)
target.z  = wafer_center_z + spread_du * u_i
```

这产生随扇形角变化的命中分布，是教学投影宽度的示意，不是像差模型或数值孔径模型。

`missed` 光线沿当前前向方向追加长度 `120 du` 的外推点，保证每条光线的 `points` 至少两个顶点，便于前端画折线；该**外推点不是命中点**，也不计入强度路径长度与 `hits`。

## 5. 掩模吸收的确定性规则

光线到达 `mask` 折线时，在反射之前把命中点投影到掩模线段，得到归一化参数 `s ∈ [0,1]`（`s=0` 为 `points[0]`，`s=1` 为 `points[1]`）：

```
a = mask.points[0]; ab = mask.points[1] - a
s = dot(hit - a, ab) / dot(ab, ab)
if (s >= 0.545 && s <= 0.555) => terminated_reason = "mask_absorbed"
```

这是掩模上的一段**教学不透光条纹**（靠近线段一端，归一化宽度 `0.01`）。判定只依赖命中几何与固定常量，**不依赖光线 id、seed、随机数、时钟或全局可变状态**；吸收时光线不写入 `hits`，不再反射，`bounces` 保持已完成的反射次数（中心光路到达掩模时为 2）。中心光线 `s=0.5` 不在吸收带内。`mask` 线段退化时直接拒绝请求，不做参数判定。

## 6. 强度衰减

设 `L` 为从光源到终止点的实际折线路径长度（`du`，不含 `missed` 外推点），固定教学衰减系数 `k = 0.0015 /du`：

```
intensity = clamp(layout.dose_brightness_factor * exp(-k * L), 0, 1)
```

这是**教学相对值**，随路径长度单调下降，并被钳到 `[0,1]`；它不是真实 EUV 功率、反射率或剂量，也不代表任何多层膜损耗模型。

## 7. throughput 与 uniformity

- `throughput = hits.size() / ray_count`，即到达晶圆的光线比例；`ray_count >= 5`，范围 `[0,1]`。
- `uniformity` 用命中 Z 分布的归一化分箱方差定义。固定 `K = 8` 个箱，区间为
  `[wafer_center_z - projection_spread_du, wafer_center_z + projection_spread_du]`，
  越界命中钳到端点箱。令 `p_j = count_j / hits.size()`：

```
variance   = (1/K) * sum_j (p_j - 1/K)^2
maxvar     = (K-1)/K^2                    // 全部命中落在一个箱时取得
uniformity = 1 - variance/maxvar          // hits.size() == 0 时定义为 0
```

结果钳到 `[0,1]`。`projection_spread_du <= 0` 或布局缺组件时 `uniformity = 0`。分子（`hits`）为 0 时 `throughput = 0`、`uniformity = 0`；分母固定为 `ray_count`。`ray_count` 从 21 增到 81 时，同一布局的分箱方差下降（测试独立重算方差验证，不放宽阈值）。

## 8. terminated_reason 三枚举

| 值 | 含义 |
|---|---|
| `wafer_hit` | 穿过 5 次反射后命中晶圆线段，写入 `hits` |
| `mask_absorbed` | 掩模命中点的线段参数 `s ∈ [0.545,0.555]`（教学不透光条纹），不写 `hits` |
| `missed` | 任一环节无严格前向交点，或反射方向退化；不写 `hits` |

## 9. JSON 输出

`euv_device_trace_to_json()` 输出对象（字段顺序固定、`dump()` 逐字节可复现）：

```json
{
  "fidelity_level": "teaching_v0.1",
  "plane": "XZ",
  "units": "du",
  "rays": [
    {"id": 0, "points": [[-220.0, 0.0], [x, z]], "intensity": 0.0,
     "bounces": 0, "terminated_reason": "missed"}
  ],
  "hits": [
    {"ray_id": 10, "component": "wafer", "x": 250.0, "z": -40.0,
     "intensity": 0.0}
  ],
  "metrics": {"ray_count": 21, "hit_count": 0,
              "throughput": 0.0, "uniformity": 0.0}
}
```

`points` / `hits[].x,z` 单位为 `du`；`intensity`、`throughput`、`uniformity` 为有限教学相对量。此 JSON 是 PR6-06 组装 `device_view` 响应的输入片段，本卡不注册命令、不输出完整响应信封。

## 10. 边界

- 这是 2D 前视图 XZ 教学示意；`du` 是教学抽象单位，**不绑定 nm/m**，不接真实机台参数，不声明物理精度。
- `intensity` **不是**真实 EUV 功率或反射率；`throughput` / `uniformity` 是归一化相对量，不表示实测产出或良率。
- 教学引导的角度限幅、投影 Z 平移与掩模吸收带都是确定性示意，不是物理光学、像差、数值孔径或真实掩模图案/吸收率模型。
- 架构师对抗验证：`test_mask_absorption_band` 独立重算每条光线在掩模上的 `s`，断言吸收光线必在带内、到晶圆的光线必在带外、相邻 id 落在同一区间时判定一致、中心光线 `s=0.5` 不被吸收，并验证退化掩模线段被拒绝。
- 本模块**不宣称工程级、可流片或绝对精度**；不替代 PR0–PR5 的任何既有命令语义与统计模型。
