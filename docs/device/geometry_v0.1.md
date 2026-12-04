# PR6-02 · 2D 几何基础 v0.1

> 固定声明：**教学级 L0 / 非工程级**。本模块只描述前视图 XZ 平面上的教学抽象几何；**不接真实机台参数**，**不声明物理精度**。所有结论仅用于教学示意与确定性回归。

## 1. 坐标与单位

- 平面：前视图 **XZ**，`x` 水平、`z` 竖直；Y 不参与本模块。
- 长度单位：`du`（device unit），纯教学抽象单位，**不绑定 nm/m**，无物理换算。
- 输入坐标必须是有限数；含 `NaN` 或 `inf` 的输入按失败处理。

## 2. 文件与依赖

- 实现：`core/src/device/DeviceGeometry.h` / `.cpp`
- 测试：`core/tests/test_device_geometry.cpp`
- 依赖：仅 C++17 标准库；不引入第三方几何库，不使用 `<random>`、时钟或全局可变状态。相同输入逐位可复现。

接口微调：`euv_device_reflect` 相比建议签名增加可选参数 `std::string* error = nullptr`，两参数调用保持兼容；用于覆盖“退化法线写 error”的验收要求。

## 3. 数据结构

```cpp
struct EuvDeviceVec2 { double x; double z; };
struct EuvDeviceSegment { EuvDeviceVec2 a; EuvDeviceVec2 b; };
```

`EuvDeviceSegment` 表示从 `a` 到 `b` 的有向线段，但该方向不影响求交结果。

## 4. 函数语义

### 4.1 向量基础

- `euv_device_vec_add/sub/scale`：逐分量加减或缩放。
- `euv_device_vec_length(v)`：用 `std::hypot` 计算长度，降低中间溢出风险。
- `euv_device_vec_normalize(v)`：先算长度；长度非有限或 `<= epsilon` 时返回 `{0,0}`，避免产出 `NaN` 方向。

### 4.2 `euv_device_ray_segment_intersect`

射线参数化：`origin + t * direction`。`t` 是相对于**传入 direction** 的参数，`direction` 不需要是单位向量；函数内部只在平行判定与段内投影时使用归一化向量，对外返回的 `t` 仍按原向量解释。

成功条件全部满足：

1. 原点、方向、线段两端均有限；
2. `length(direction) > epsilon` 且 `length(b-a) > epsilon`；
3. 归一化方向之间的 `|sin θ| > epsilon`（不平行/不近似平行）；
4. `t > epsilon` 严格前向；`t == epsilon` 不算命中；
5. 段上投影参数落在 `[0, length(b-a)]`，端点包含在内；
6. 交点坐标有限，不产生 `NaN/inf`。

失败返回 `false`，`error` 非空时写中文可读原因；**失败不修改** `point` 与 `t`，便于调用方区分“未命中”和“脏输出”。

### 4.3 `euv_device_reflect`

法线先归一化，再按 `r = d - 2 * (d·n) * n` 计算；该式与法线正反方向无关。

- 法线长度非有限或 `<= epsilon`：写 error 并返回原 `direction`。
- 入射方向非有限或投影/结果非有限：写 error 并返回原 `direction`。
- 成功时清空 `error`（若指针非空）。

### 4.4 `euv_device_polyline_hit`

`points` 按顺序构成 `points.size()-1` 条线段。遍历全部线段，返回其中 `t` 最小且严格前向的交点；`t` 相同时保留较早的线段索引，保证确定性。

- `points.size() < 2`：失败 + error。
- 顶点含 `NaN/inf`：失败 + error。
- 任一段长度 `<= epsilon`：本卡按**非法折线**处理，失败 + error，不静默跳过。
- 全部线段都无前向交点：失败 + error。
- 成功才写 `point`、`segment_index`、`t`；失败保持调用前值。

### 4.5 `euv_device_point_segment_distance`

垂足在线段内取垂距；垂足落在端点外取到最近端点的距离；退化线段退化为点到端点距离。输入含非有限数时返回 `NaN`（该函数没有 error 参数）。

## 5. epsilon 策略

本模块只使用固定常量 `kEuvDeviceGeometryEpsilon = 1e-9`（教学级绝对容差，单位 `du` 或 `t` 参数量纲）；不使用相对容差，也不随输入自适应，以便测试与文档完全对齐。

| 位置 | 规则 |
|---|---|
| 零方向 / 零长度线段 | `length <= epsilon` 判为退化并失败 |
| 平行判定 | 用归一化方向叉积 `|sin θ| <= epsilon` 判为平行或近似平行 |
| 前向判定 | `t > epsilon`；等于 `epsilon` 不算命中 |
| 端点命中 | 段上投影距离 `mu ∈ [-epsilon, segment_length + epsilon]`，端点算命中 |
| 输出有限性 | 交点、投影、反射结果均检查 `isfinite`，异常即失败 |

端点容差只吸收教学级浮点往返误差，不用于放宽“反向不算命中”。

## 6. 错误约定

- `bool` 函数失败返回 `false`；`error` 非空时写入可读中文原因，成功时清空。
- `error == nullptr` 合法，仅表示调用方不接收原因；判定不受影响。
- 反射函数在退化/非法输入时返回原方向，并通过 `error` 说明，不抛出 `NaN`。
- 所有函数不抛异常；不写全局可变状态；不注册任何命令，不修改 C ABI 函数签名或 `EuvField` 结构。

## 7. 边界

教学级 L0 / 非工程级；不接真实机台参数，不声明物理精度。本模块不替代 PR6-04 的光线追迹，也不产生 `intensity`、`throughput`、`uniformity` 等结果字段。
