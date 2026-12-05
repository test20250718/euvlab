# PR7-03 · 光线追迹 v2（朝 −x 发射 + IF waypoint）

> 固定声明：**教学级 L0 / 非工程级**。本文描述的是前视图 XZ 平面上的教学示意追迹，长度 `du`、时间 `tu` 均为教学抽象单位；`intensity` 是教学相对值，不是功率、反射率或工程精度指标。不接真实机台参数，不声明物理精度。
> 状态：PR7-03 已落地实现与自动化断言；执行者未提交 git，待架构师独立复验。
> 依据：`EUV虚拟系统-光路工作台规划-v0.1.md` §4.2、`任务卡-光路工作台-v0.1.md` PR7-03、`docs/device/layout_v2.md` §6/§7。
> 实现载体：`core/src/device/DeviceRayTrace.cpp`；测试载体 `core/tests/test_device_ray_trace.cpp` / `core/tests/test_device_timeline.cpp`。公共结构 `.h`、C ABI、字段集合、三终止原因、10 组件 id 与 5 故障枚举全部不变。

## 1. 路径顺序与发射

```text
source → collector_mirror → IF waypoint → illumination_mirror
       → mask → projection_mirror_1 → projection_mirror_2 → wafer
```

- 光源锚点 `(-176, 0)`；发射基准方向 **`(-1, 0)`，即朝 −x**。第 `i` 条光线（`count` 条等距采样）的采样参数 `u = -1 + 2i/(count-1)`，偏角 `θ = u * emission_half_angle_deg`，方向 `(-cos θ, sin θ)`。
- 半角由 `layout.emission_half_angle_deg` 给出（`source.sigma` 教学映射：`8° + 12°·sigma`，默认 `sigma=0.7` → `16.4°`），取值 `(0,90)`。中心光线 `u=0` 沿 `(-1,0)` 命中收集镜顶点 `(-213, 0)`。
- 不使用 `<random>`、时钟或全局可变状态；`config` 只校验 JSON object 类型，不读取任何字段（含 `seed`），换 seed 不改变几何，同请求逐字节可复现。

## 2. 各跳行为与教学引导边界

所有跳均先调用 `DeviceGeometry` 的 `euv_device_polyline_hit` / `euv_device_reflect` 做严格求交与反射，再按"朝下一元件中心方向拉回、拉回角不超过上限"做**教学引导**。拉回量上限按跳分别取：

| 跳 | 引导上限 | 说明 |
|---|---:|---|
| collector → IF | 8° | 15 点椭圆折线离散补偿；折线反射与理想焦点方向的偏差由该上限吸收 |
| IF → illumination（转向） | 非物理 | 见 §3 |
| illumination → mask | 0.5° | 常规镜面小角度引导 |
| mask → M1 | **40°** | 水平掩模与斜入射严格反射不自洽，单独放宽；设计稿已知的教学近似 |
| M1 → M2 | 0.5° | 常规镜面小角度引导 |
| M2 → wafer | 0.5° | 瞄准点另加确定性 Z 平移，见 §4 |

上述引导是**教学近似，不是物理光线追迹**，不表示真实光学面形、像差、数值孔径或机台行为。

## 3. IF waypoint（非物理说明）

- 收集镜反射后把 IF 点 **`(-70, 0)` 精确写入 `rays[].points`**，作为第 3 个顶点（索引 2）。IF 不是镜面，**不增加 `bounces`**。
- IF 不计入 `components[]`、不参与拾取、不产生 `hits`；只作 waypoint 与画布标注（`mapping.if_x_du=-70`、`mapping.if_z_du=0`，`source=assumption`）。
- **IF 之后从 IF 点朝照明镜中心重新引导，并在照明镜切向按采样序号做确定性偏移**（`kIfTurnSpreadFactor · projection_spread_du · tan(half_angle) · u`，`kIfTurnSpreadFactor=1.3`），用来形成可观察的教学扇形。这一段是教学转折，不是光线在焦点处分束的物理行为；锚点不因此改变。
- 因为 waypoint 被写入折线，中心光线的 8 个顶点依次为 `(-176,0) → (-213,0) → (-70,0) → (10,44) → (95,74) → (128,32) → (72,-8) → (95,-63)`，`points.size()==8`、`bounces==5`、`terminated_reason=="wafer_hit"`。

## 4. 掩模、晶圆与强度

- 掩模是水平线段 `(45,74) → (145,74)`。吸收带仍按线段归一化参数 **`s ∈ [0.545, 0.555]`**（即 `x ∈ [99.5, 100.5]`）几何判定，不用 id 取模；命中点只落在水平 wafer 线段 `(55,-63) → (135,-63)` 上（defocus 时随布局 Z 平移）。
- M2 → wafer 的瞄准点按采样序号做确定性 Z 平移：`target.z = wafer_center.z + 6 · projection_spread_du · tan(half_angle) · u`，产生随扇形角变化的命中分布。
- `intensity = clamp01(dose_brightness_factor · exp(-0.0015 · L))`，`L` 为 `points` 逐段长度之和（含 IF waypoint 的教学转折段），范围 `[0,1]`。
- 均匀度 `uniformity` 与 v1 同为 8 分箱的 `[0,1]` 教学相对量；**v2 的 wafer 是水平线段，所有命中 z 相同，因此改按命中点 x 分箱**（以 wafer 中点为中心、`projection_spread_du` 为半宽）。字段名、范围与语义"命中分布均匀度"不变。
- `missed` 光线沿当前方向追加有限外推点（120 du），只为画折线，不计入强度路程；外推点可越出世界窗口但保持有限。三终止原因 `wafer_hit / missed / mask_absorbed` 不变。

## 5. 真实三类分布（默认配置，实测）

数据来自编译后的 `euv_device_trace_rays`（`sigma=0.7`、`dose=30`、`na=0.33`、`defocus=0`，`config=nullptr`），非设计稿示意值：

| `ray_count` | `wafer_hit` | `mask_absorbed` | `missed` | `throughput` | `uniformity` |
|---:|---:|---:|---:|---:|---:|
| 21（默认） | 18 | 1 | 2 | 0.857143 | 0.888889 |
| 81 | 68 | 5 | 8 | 0.839506 | 0.913495 |
| 201 | 169 | 12 | 20 | 0.840796 | 0.909132 |
| 5（边界） | 4 | 0 | 1 | 0.800000 | 0.857143 |

- 默认 21 条下三类均存在；`mask_absorbed` 的那条（id=19）掩模命中点 `(99.8046, 74)`，几何 `s≈0.548`，确实落在吸收带内。
- 边界 `ray_count=5` 只有 4/0/1 三类中的两类（无 `mask_absorbed`），这是小样本采样的真实结果，不伪造数量；`ray_count=5/201` 均不崩，所有顶点有限。
- 21 → 81 的独立重算命中分箱方差下降（0.012153 → 0.009462），`uniformity` 上升，符合测试要求。

## 6. 与 v1 的差异

| 项 | v1（PR6-04，链式布局） | v2（PR7-03，拱形布局） |
|---|---|---|
| 发射方向 | `+x` | **`-x`**（基准 `(-1,0)`） |
| 中心光线锚点 | `(-150,0) → (-60,60) → … → (250,-40)`，7 点 | `(-213,0) → IF → (10,44) → (95,74) → (128,32) → (72,-8) → (95,-63)`，8 点 |
| IF | 无 | **精确 waypoint** `(-70,0)`，`bounces` 不增加，不计组件 |
| 收集镜 | 短折线 | 15 点椭圆弧，8° 离散补偿引导 |
| 掩模引导 | 0.5° | **40°**（水平掩模教学近似） |
| 晶圆 | 斜线段，命中 z 变化 | 水平线段，命中 z 恒定；均匀度改按 x 分箱 |
| 强度路程 | 交点 t 累加 | `points` 逐段长度累加（含 IF 教学转折段） |
| 测试基线 | 旧锚点 / 朝 +x 断言 | 全部按 v2 锚点与三类真实分布更新 |

## 7. 自动化断言落地

- `test_device_ray_trace.cpp`：朝 −x 发射、中心光线 8 点 / 5 跳 / IF waypoint 精确 / 命中收集镜与锚点、默认三类分布均存在、21→81 分箱方差下降、强度随路径长度递减、mask 吸收带几何判定、JSON schema、退化 mask 拒绝、seed 变化不改几何、`config=nullptr` 与空对象一致、`ray_count=5/201` 边界、所有顶点有限且在 `x[-280,400]/z[-160,160]`。
- `test_device_timeline.cpp`：基于 v2 默认追迹的真实命中集验证故障强度差；三类分布存在且命中点落在水平晶圆上，故障才会体现强度差。
- 两测试末行分别为 `test_device_ray_trace: all checks passed (teaching-scale L0 / non-engineering-grade)` 与对应 timeline 文案。
- 本卡不改 `.h` 公共接口、C ABI、其他模块源码与构建脚本；执行者不提交 git。
