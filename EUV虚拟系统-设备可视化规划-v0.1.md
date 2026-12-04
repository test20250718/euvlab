# EUV 虚拟系统 · 设备级可视化规划 v0.1（PR6）

> 日期：2026-12-04  
> 状态：待用户确认后按任务卡执行  
> 依据：`EUV虚拟系统-项目计划-v0.2.md`、`实现规划-v0.1.md`、`任务卡-v0.1.md`（PR0–PR5 已完成）  
> 关系：本规划是 PR6 的独立阶段规划，覆盖原 `实现规划-v0.1.md` 中“PR6 仅留接口”的位置。

---

## 1. 本轮要交付什么

一个**教学级 L0、前视图 XZ 平面的 2D 设备流程可视化仿真**：

- 在 UI 里画出一条简化的 EUV 光路剖面：锡液滴/激光打靶点 → EUV 光源 → 收集镜 → 照明镜 → 掩模 → 投影镜组 → 晶圆/光刻胶平台。
- 用自研 2D 几何/光线追迹计算光线走向、反射次数、到达晶圆的命中点与强度分布。
- 参数改变时，光路和命中分布随之改变；可播放/暂停，展示液滴与激光脉冲的时序。
- CLI 和 UI 共用同一个内核命令 `device_view`，结果与示例输出可归档、可复现。

**本轮不承诺**：真实机台几何、真实多层膜反射率、真实锡滴频率、真实激光参数、受控参数、3D 视图、工程级精度。全部结果标注 `fidelity_level=teaching_v0.1`、`source=assumption`、`non_engineering_grade=true`。

---

## 2. 与已完成阶段的关系

| 已有能力 | 本轮复用方式 |
|---|---|
| PR0 C ABI / 命令协议 | 不新增 C 函数；只通过 `euv_exec` 增加 `device_view` 命令 |
| PR1 光源/照明/成像参数 | 读取 `source.*`、`optics.*` 作为教学映射输入，不改物理内核 |
| PR2 胶与量测 | 命中点可叠加到晶圆胶层示意；不替代既有 CD/NILS 计算 |
| PR3 egui 面板与后台队列 | 新增设备视图面板，作业仍走 TaskQueue，指针/数组立即拷贝 |
| PR5 `scenario` / `fault` / 时间轴 | 时序与故障只做教学联动：源功率跌落→光线变暗，失步→平台偏移，污染→强度衰减 |

---

## 3. 架构决策（ADR 摘要）

| # | 决策 | 选择 | 理由 |
|---|---|---|---|
| ADR-12 | 命令 | 新增 `{"cmd":"device_view",...}`，C ABI 函数与 `EuvField` 结构不变 | 与 PR5-06 `scenario` 一致：命令层扩展，冻结 ABI 不动 |
| ADR-13 | 坐标 | 前视图 XZ 平面，Y 不参与；长度单位用教学单位 `du`，不绑定 nm/m | 避免伪装成真实机台尺寸；2D 剖面足够教学 |
| ADR-14 | 光路 | 自研线段/折线几何 + 2D 光线反射，无第三方几何库 | 核心自主；规则透明，便于教学解释 |
| ADR-15 | 渲染 | egui Painter 直接画折线/圆点/标签，不用 OpenGL/体渲染 | 第一版简单、跨平台、可单文件分发 |
| ADR-16 | 动态 | 时间单位 `tu` 沿用 PR5 教学抽象；液滴/脉冲为确定性示意动画 | 不引入真实机台时序参数，不与受控参数挂钩 |
| ADR-17 | 精度边界 | 只输出教学趋势：有/无命中、相对强度、均匀性、路径存在性 | 公开信息不足以支撑设备级定量精度 |

---

## 4. 坐标与几何约定（冻结）

### 4.1 坐标系

- 屏幕水平为 X，竖直为 Z；观察方向沿 Y，前视图只看 XZ 剖面。
- `du` 是 device unit 的纯教学单位，无物理换算。
- 初始布局（可在 `DeviceLayout` 内集中定义，不在配置暴露真实尺寸）：

```text
锡滴/激光打靶点  收集镜        照明镜       掩模      投影镜组      晶圆
   x=-220  ───▶  x=-120  ───▶  x=-30  ───▶ x=60 ───▶ x=150 ───▶ x=240
   z=0          折线弧       线段         线段      两段折线      线段
```

### 4.2 组件类型

| kind | 含义 |
|---|---|
| `point_source` | 教学点光源，含发射扇形角 |
| `droplet_stream` | 锡滴流示意，仅动画，不参与光线求交 |
| `laser_beam` | 入射激光示意线，仅动画 |
| `mirror_polyline` | 折线镜面，参与求交与反射 |
| `mask_segment` | 掩模线段，含吸收区间的教学示意 |
| `wafer_segment` | 晶圆胶层线段，接收命中点 |
| `stage` | 平台示意框，受失步故障影响产生 X 偏移 |

### 4.3 光线结果字段

```json
{
  "id": 0,
  "points": [[x1, z1], [x2, z2], "..."],
  "intensity": 0.72,
  "bounces": 3,
  "terminated_reason": "wafer_hit|missed|mask_absorbed"
}
```

`intensity` 是教学相对值，不表示真实 EUV 功率。

---

## 5. 命令协议（冻结）

### 5.1 请求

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

约束：

- `config` 可省略；省略时用 `data/examples/params_v0.1.json` 的默认值。
- `ray_count` 整数，范围 `[5, 201]`；`time_tu` 有限且 `>=0`；`seed` 为 `uint32`。
- `fault` 取 `none|source_power_drop|stage_desync|contamination_spike|combined`。
- 字段类型错、非有限数、越界、未知 fault 一律返回 `EUV_ERR_INVALID_ARG`，不静默回退。

### 5.2 成功响应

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

`components`、`rays`、`hits` 为本命令的大数组 JSON；不新增 `euv_field` 语义。

---

## 6. 分阶段执行计划（PR6）

| 卡片 | 内容 | DoD 核心 |
|---|---|---|
| PR6-01 | ADR-12 + `device_view` schema 冻结 | ADR 文档、schema 文档、契约测试 |
| PR6-02 | 2D 几何基础 | 线段求交、反射、折线命中，独立单测 |
| PR6-03 | 设备 XZ 布局 | 组件定义、参数映射、JSON 输出 |
| PR6-04 | 光线追迹引擎 | 扇形光源、多次反射、命中/终止原因 |
| PR6-05 | 液滴/脉冲时序与故障联动 | 确定性动画、故障影响强度/平台偏移 |
| PR6-06 | `device_view` 内核命令 | 严格校验、CLI/UI/测试共用 |
| PR6-07 | CLI `device-view` | 真实输出归档、退出码约定 |
| PR6-08 | UI XZ 设备视图面板 | Painter 绘制、缩放/平移、播放/暂停 |
| PR6-09 | PR6 集成验收 | 五项验收全 PASS、报告如实登记边界 |

每张卡依旧执行 **代码 + 测试 + 文档 + 可演示**；执行者不提交，架构师独立复验后提交并更新进度表。

---

## 7. 风险与边界

1. **几何过度解释风险**：所有坐标都是 `du` 教学单位，禁止在 UI 文案里写“真实距离/机台尺寸”。
2. **反射率误读风险**：`intensity` 是教学相对值，禁止写成真实反射率或 EUV 功率。
3. **故障联动误读风险**：故障只改变示意光线与平台位置，不替代 PR5 的统计模型。
4. **误称 3D 风险**：本轮只有前视图 XZ 平面，所有文档和 UI 必须写“2D 前视图”。
5. **性能风险**：`ray_count<=201`，组件数量固定；任何性能结论都要先测量再谈优化。

---

## 8. 非目标

- 不做 3D 腔体、真实光学面形、多层膜堆叠、锡滴等离子体辐射模型。
- 不接入真实机台参数或受控参数。
- 不宣称工程级、可流片、绝对精度。
- 不修改 PR0–PR5 已冻结的 C ABI 函数签名、场快照结构和既有命令语义。
