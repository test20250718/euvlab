# ADR-18：教学布局 v2 变更说明（PR7-01 契约冻结）

> 日期：2026-12-05
> 状态：冻结（PR7-01 · 纯契约卡，不含任何代码改动）
> 依据：`EUV虚拟系统-光路工作台规划-v0.1.md` §2 / §3 / §4，`任务卡-光路工作台-v0.1.md` §0 / §2 / PR7-01，
> `docs/design/EUV光路工作台-视觉设计-v1.0.md` §6.2 / 附录 A
> 教学级 L0 / 非工程级：本文只冻结教学示意布局的几何基线版本，不声明任何精度等级，不接真实机台参数。

## 1. 变更来源与范围

- `device_view` 命令的 v1 教学布局（`docs/device/layout_v0.1.md`）是**左到右链式**剖面：光源在左、依次折向收集镜 / 照明镜 / 掩模 / 投影镜组 / 晶圆。
- 本 ADR 决定把 `device_view` 的教学布局从 **v1 链式**升级为 **v2 NXE 式拱形剖面**：光源与收集镜在左、椭圆收集镜汇聚到中间焦点 IF、照明镜在上、反射式掩模在顶、投影镜组 M1/M2 竖直向下、晶圆与平台在下。
- 变更理由：用户核心诉求是"看到设备与真实路线的光路"（规划 §1）；视觉设计 v1.0 附录 A 的锚点与椭圆焦点关系自洽（见 `docs/device/layout_v2.md` §3）。
- 本 ADR **只冻结契约，不落地实现**：不写几何、不写追迹、不改测试、不改构建系统，也不重新生成归档。实现由 PR7-02（布局）/ PR7-03（追迹）/ PR7-04（fixtures）分批完成。
- 核心实现全部自研；参考项目仅用于通用架构思路，未复制代码、文件、着色器或数据结构定义。

## 2. 冻结边界：接口与枚举不变

以下各项在布局 v2 中**逐字不变**，任何修改都必须另开 ADR 并由架构师批准：

| 项 | 冻结内容 |
|---|---|
| C ABI | `core/include/euv/api.h` 的 7 个函数签名 `euv_create / euv_destroy / euv_exec / euv_field / euv_cancel / euv_last_error / euv_version` 全部不变；不新增 C ABI 函数，不让 C++ 类型或异常跨越 C ABI |
| 场结构 | `EuvField` 及其 `data / width / height / dx_nm / dy_nm` 字段不变；`device_view` 不调用 `euv_field`，不改变其语义 |
| 命令协议 | `{"cmd":"device_view", ...}` 的命令名、请求字段集合、响应字段集合不变；GUI / CLI / 测试共用 `euv_exec` 一条路径 |
| 组件 id（10） | `point_source / droplet_stream / laser_beam / collector_mirror / illumination_mirror / mask / projection_mirror_1 / projection_mirror_2 / wafer / stage` 恒为 10 个，顺序不变 |
| kind 枚举 | `point_source / droplet_stream / laser_beam / mirror_polyline / mask_segment / wafer_segment / stage` 不变 |
| 故障枚举（5） | `none / source_power_drop / stage_desync / contamination_spike / combined` 不变 |
| 终止原因 | `wafer_hit / missed / mask_absorbed` 三枚举不变 |
| 请求字段 | `cmd / config / time_tu / ray_count / seed / fault` 的类型、约束与默认值不变 |
| 响应顶层字段 | `status / fidelity_level / teaching_scale / non_engineering_grade / plane / units / time_tu / seed / fault / components / mapping / rays / hits / metrics / animation` 集合不变（只读元数据只加在 `mapping` 内，不加顶层字段） |
| 固定标记 | `fidelity_level="teaching_v0.1"`、`plane="XZ"`、`units="du"`、`teaching_scale=true`、`non_engineering_grade=true` 不变 |
| 单位 | 长度 `du`、时间 `tu` 均为教学抽象单位，不绑定 nm / m / 秒；intensity 为 `[0,1]` 教学相对值 |
| CLI 退出码 | `0` 成功 / `2` usage / `3` 输入文件 / `4` 内核错误，语义不变 |

## 3. 有意变更：几何基线更新（不是回归）

布局 v2 改变的是**几何输出内容**，不是接口契约。下列变化是预期结果，须在 PR7-04 同批更新黄金断言与归档，并在报告中登记为"几何基线有意更新"：

- `components[].points`：10 个组件的坐标按 `docs/device/layout_v2.md` 的锚点重排；收集镜由折线改为 15 点椭圆弧、掩模与晶圆改为水平线段、平台改为闭合框。
- `rays[].points`：光线路径按 `source → collector → IF waypoint → illumination → mask → M1 → M2 → wafer` 重排，新增 IF waypoint 顶点；发射方向由朝 +x 改为朝 −x 的有限扇面。
- `hits` 分布：命中 / 吸收 / 未收集三类数量与坐标随新几何改变；分布以内核实际输出为准，不为凑数伪造。
- 指标数值：`throughput / uniformity` 等随命中分布变化，数值仍是教学相对量。
- 两份 CLI 归档：`data/examples/cli_outputs/device_view_default.json` 与 `device_view_source_drop.json` 用 v2 真实 CLI 输出重新生成，逐字节可复现。
- 视觉设计 v1.0 的示例数字（§5.4 / 附录 C）同步改为内核返回值或改为"以内核返回为准"。

上述变化**不是**接口回归，也不是静默放宽验收：`device_view` 的字段语义与命令行为保持一致。

## 4. IF 语义：不算第 11 个组件

- IF（`(-70,0)`）**不计入** `components[]`，组件 id 恒为 10 个；不参与渲染层拾取，不产生 `hits` 条目。
- IF 只承担两个角色：
  1. **追迹 waypoint**：收集镜反射后的光线经过 IF 邻域，IF 点写入 `rays[].points`，但 `bounces` 不增加（它不是镜面反射）。
  2. **画布标注**：视觉层以菱形标记 + "IF 中间焦点"标签绘制，标签可隐藏、隐藏后仍不影响拾取其他组件。
- 不因为引入 IF 而新增组件 id、kind 枚举或响应顶层字段。

## 5. 新增只读元数据

- `mapping` 内新增三个只读元数据字段：`if_x_du`、`if_z_du`、`collector_foci_du`。
- 三者统一标注 `source = "assumption"`、`fidelity_level = "teaching_v0.1"`，属教学假设推导，不是标定结果，不接真实机台参数。
- **不新增响应顶层字段**：三个字段只出现在 `mapping` 内，`components` / `rays` / `hits` / `metrics` / `animation` 的结构不变。

## 6. 诚实性与精度话术

- 布局 v2 仍是**教学简化**：它是 NXE 式拱形剖面的一部分教学抽象，不宣称真实机台几何、尺寸或倍率，也不进行严格物理追迹。
- 光学引导是"镜面反射 + 指向下一元件中心"的教学近似（mask 一跳的引导角上限可放宽到 40°，其他跳保持小角度），不是光线在光学面上的严格求解。
- 数值话术一律用中文写清边界：intensity 是"教学相对值，非功率 / 反射率"；`du / tu` 是教学抽象单位；`4×` / `6 镜` / `NA 0.33` 只作真实路线说明文字，不参与计算。
- 全界面与文档遵守诚实性红线，禁用肯定式话术（即"真实机台尺寸""真实功率""工程级精度""可流片""绝对精度""真值"等表述不得作为对本项目输出的描述）。

## 7. 本卡影响范围（无代码）

- 本卡只交付本文档与 `docs/device/layout_v2.md`；**不改**任何源码、测试、构建系统（`CMakeLists.txt` / `scripts/build_msvc.ps1`）、fixtures 或已有文档。
- 焦点 / 锚点的自动化断言**不在本卡落地**：旧链式布局下这些断言必然失败，故随 PR7-02 布局实现一并加入 `test_device_layout.cpp`。
- 执行者不提交 git；由架构师独立复验后再提交。

## 8. 后续卡片边界

- PR7-02：按冻结锚点实现拱形布局，写焦点 / 锚点断言，更新 `docs/device/layout_v2.md` 的实现锚点记录。
- PR7-03：实现朝 −x 发射与 IF waypoint，写追迹断言与 `docs/device/ray_trace_v2.md`。
- PR7-04：重新生成两份归档、同步黄金断言与设计稿示例数字，登记"几何基线有意更新"。
- 任何对本文冻结边界的修改都必须另开 ADR 并由架构师批准。
