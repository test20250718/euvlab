# PR6-08 · 设备 XZ 前视图 UI v0.1

> 固定声明：**2D 前视图 XZ / 教学单位 du·tu / 教学级 L0 · 非工程级**。`du`（长度）与 `tu`（时间）是抽象教学单位，不绑定 nm/m 或物理秒；不接真实机台参数，不声明物理精度等级，不作为工程判断依据。

## 1. 接线

- 面板源码：`ui/src/panels/device_view.rs`，由 `ui/src/panels/mod.rs` re-export。
- 作业类型：`JobKind::DeviceView`；请求经 `TaskQueue` 的单 worker 串行调用 C ABI `euv_exec`，UI 线程只 submit / poll。
- 该作业**没有场快照**，终态事件只更新面板数据；失败/取消清空数据并显示中文错误。播放时只在完成事件后按固定步长提交下一帧；暂停立即停止推进与提交。
- 请求与 CLI/测试共用同一路径：`{"cmd":"device_view","config":{},"time_tu":0.0,"ray_count":21,"seed":1,"fault":"none"}`。每次提交都是完整新请求，不复用已施加过 timeline 的状态。

## 2. 控件与画布

- 控件：`ray_count`（5–201）、`time_tu`（≥0）、`seed`（u32）、五个 `fault` 下拉；光线/标签/网格显示开关；“运行一次”“播放/暂停”“清除选中”。
- 绘制：组件按 `kind` 区分颜色与线宽（光源点、锡滴流、激光、镜面、掩模、晶圆、平台），按 **v2 拱形布局**锚点绘制（15 点椭圆收集镜、水平掩模/晶圆、闭合平台；见 `docs/device/layout_v2.md`），IF `(-70,0)` 以菱形标注但不计入 10 个组件、不参与拾取；光线按 `terminated_reason` 分色（`wafer_hit` 绿、`missed` 灰蓝、`mask_absorbed` 红），透明度按 `intensity`；命中点画黄色圆点。光源朝 −x 发射，路径为 `source→collector→IF waypoint→illumination→mask→M1→M2→wafer`。
- 坐标系：内核组件锚点 `x∈[-280,250]`、`z∈[-80,80]`，屏幕 y 向下，变换为 `screen_x = origin.x + x*scale`、`screen_y = origin.y - z*scale`；因此 `z` 越大越靠上，不会上下颠倒。`missed` 光线的有限外推点可越出该窗口（顶点范围 `x[-280,400]/z[-160,160]`，保持有限）；缩放 clamp 到 `[0.25, 8.0]`，拖动平移画布。
- 主界面默认启动即 PR7-05 工作台外壳（顶栏 / 左参数 / 中央画布 / 右指标 / 底时间轴），两档布局均不出现纵向长列表或折叠面板。旧长列表整体包在 `ScrollArea::vertical()` 中，仅当调试开关 `EUVLAB_SHOW_LEGACY=1` 时显示；旧路径中普通滚轮滚动页面、Ctrl+滚轮用于画布缩放的门控保持不变。
- 交互：点击命中点或光线顶点，屏幕距离阈值 6 px 内取最近点，显示 `ray_id / component / x / z / intensity`；未收到结果时显示提示，不画空图冒充成功。
- 网格标注 du 刻度（x 每 50 du、z 每 20 du），面板常驻显示固定教学级声明。

## 3. 解析

`parse_device_view_json(&str) -> Result<DeviceViewData, String>` 用 `serde_json` 强类型 struct 解析，校验 `ok=true`、`result` 对象、必需字段与类型、有限数值、固定 10 个组件 id 顺序、`metrics.ray_count/hit_count` 与实际数组长度一致。`points` 同时兼容 CLI 归档的 `[x,z]` 数组与 `{x,z}` 对象；`hits` 兼容扁平 `x/z` 与嵌套 `point`。缺字段/类型错返回可读中文错误。

**诚实性红线**：面板常驻显示"教学级 L0 / 非工程级"，因此解析额外拒绝自相矛盾或伪造的响应：`fidelity_level` 必须恰为 `teaching_v0.1`、`teaching_scale` 与 `non_engineering_grade` 必须同时为 `true`、`plane/units` 必须为 `XZ/du`；`terminated_reason` 只能是 `wafer_hit|missed|mask_absorbed`；`rays[].intensity`、`hits[].intensity`、`metrics.throughput/uniformity`、`animation.intensity_factor` 必须在 `[0,1]`。任一条件不满足即返回可读中文错误，不把非教学级数据包装成教学级声明展示。

## 4. 验证

- 面板单测 11 项：真实 CLI 归档解析、错误路径、z 轴方向、缩放 clamp、命中点选择、播放/暂停状态机、故障枚举到请求 JSON 的映射、Ctrl 滚轮门控；架构师补 3 项对抗样例（诚实性字段与相对量越界、请求构造非法 fault/config/NaN、播放时间上下界 clamp）。
- 无 DLL 的 `cargo test` 需用 `-- --skip acceptance_pr3_full_loop` 排除该固有前置失败用例；该用例按 PR3 契约"不允许静默跳过"，必须在设置 `EUV_DLL_PATH` 的带 DLL 轮次执行。
- 验收测试 `ui/src/acceptance.rs::device_view_matches_cli_fixture`：未设置 `EUV_DLL_PATH` 时打印跳过；设置后用真实 DLL 调用 `device_view`，与 `device_view_default.json` / `device_view_source_drop.json` 比对组件、光线、metrics、animation 关键字段和故障强度效果，不要求 notes 逐字节相同。
- 双轨 C++ 构建/测试与 Rust 有/无 DLL 两轮 `cargo test` 均通过；本卡未提交 git，由架构师统一复验与提交。

## 5. 边界

- 只提供 2D XZ 前视图教学示意；`intensity` / `throughput` / `uniformity` 是相对量，不是真实 EUV 功率、良率或产出。
- 五个故障来自 PR6-05 教学联动，不替代 PR5 故障统计模型；不接受控参数，不声称可流片或绝对精度。
- 后台队列为单 worker；同一句柄并发 `euv_exec` 未串行化的已知边界在本面板不触发，但仍不为同一请求复用已施加 timeline 的内核状态。
- 播放中每次完成事件会把 `time_tu` / `seed` / `fault` 回写为**该帧结果**的取值，以便按固定步长推进；因此在播放期间手动改这三个控件可能被下一帧结果覆盖。需要手动调参时请先按"暂停"再修改。

## 6. PR7-05 工作台外壳、令牌与三字族

### 6.1 首屏与接线

- `ui/src/main.rs` 启动直接构造 `workbench::WorkbenchApp` 并渲染工作台；旧长列表/折叠面板代码与 `TaskQueue`、CLI/C ABI 能力全部保留，仅由 `EUVLAB_SHOW_LEGACY=1` 显式开启。
- 顶栏运行/播放按钮只产生动作，**真正的 `device_view` 提交继续走 `submit_device_view_job`**；`WorkerEvent::Completed` 同时更新旧 `DeviceViewPanel` 与工作台的 `device_data`，播放推进由工作台 `Playback` 优先、旧面板路径保留。改参数只改本地值，点运行或播放步进才提交。
- 顶栏角标固定原文：`2D 前视图 XZ / 教学单位 du·tu / 教学级 L0 · 非工程级`；画布页脚三行固定可见；`2D` 是非按钮小胶囊，不提供 3D 死按钮。

### 6.2 两档布局实测

| 窗口 | 顶栏 | 左栏 | 中央画布 | 右栏 | 底栏 | 画布头/页脚 | 绘图区 |
|---|---|---|---|---|---|---|---|
| 1920×1080 | 1896×56 | 272×920 | 1312×920（68.3% 宽 / 85.2% 高） | 288×920 | 1896×56 | 44 / 64 | 1312×812 |
| 1366×768 | 1346×52 | 208×628 | 906×628（66.3% 宽 / 81.8% 高） | 216×628 | 1346×52 | 40 / 64 | 906×524 |

外边距 / 间距分别为 12/12 与 10/8，均按规划 §5.1 落地；两档画布宽 ≥60%、高 ≥55%。

### 6.3 1366 左栏高度实测

- 手工测量：标题 52 + 5 组标题 80 + 6 行参数 252 + seed 步进 26 + 故障 5 行 120 + 4 组间距 40 = **564 px**，面板可用高度 628 px，余量 64 px。
- 降级顺序按设计稿 §3.2：隐藏 min/max 刻度、隐藏恢复默认按钮、参数行高 42、组间距 10；**未先加滚动条**，也未裁掉故障组。
- 运行期由 `WorkbenchApp::last_left_content_h` 记录 egui 实际光标高度；`left_content_estimate(LAYOUT_1366)` 的固定值 564 px 由单测守护。

### 6.4 令牌与三字族

- `docs/design/design_tokens.json` 已补 `beam: "#A9CBE8"`；`ui/src/theme.rs` 把全部颜色令牌逐项转为 `egui::Color32`，并集中两档布局、字号 10/11/12/13/16/22、圆角与描边常量。
- `apply_style(ctx)` 只设置背景 `bg`、面板 `surface`、描边 `border`、控件圆角与选中色 `primary`，不改交互行为。
- 三字族：Regular=`msyh.ttc` index 0、Bold=`msyhbd.ttc` index 0、Mono=`consola.ttf`；中文最小 12 px。路径缺失时按等线/黑体/宋体逐项降级，仍缺失则保留 egui 默认字体并打印提示，不 panic。

### 6.5 验证与基线登记

- 本卡新增 13 项 Rust 单测（theme 5 项 + workbench 8 项）；全套 `cargo test -- --skip acceptance_pr3_full_loop` 为 **91 passed / 0 failed / 1 filtered**，`cargo build` 成功，未新增依赖。
- 执行中发现既有基线冲突：PR7-04 已把归档更新到 v2 光源锚点 `(-176,0)`，但 `panels/device_view.rs` 的单测仍断言旧链式 `(-220,0)`。仅修正该测试断言以匹配 v2 归档，**未改绘图逻辑**，在此如实登记。

## 7. PR7-06 画布绘制 v2 与交互

### 7.1 实现选择

- **choice = 新模块**：`ui/src/panels/workbench_canvas.rs` 负责画布绘制/交互/三态，`ui/src/workbench.rs` 的 `draw_canvas` 只保留外壳背景、画布头左侧标题、固定页脚三行，并把绘图区委托给 `CanvasState::ui`。
- 保留 `panels/device_view.rs` 的强类型解析 `parse_device_view_json` / `DeviceViewData`、拾取 `pick_nearest`、缩放 `clamp_scale` 与坐标变换 `world_to_screen` 基础设施；旧长列表面板只在 `EUVLAB_SHOW_LEGACY=1` 时使用，不再是首屏画布。
- 全部组件锚点从 `components[].points` 读取，不在 UI 侧硬编码设计稿坐标；IF 从 `mapping.if_x_du/if_z_du` 读取，缺失时按契约默认 `(-70,0)`，不参与拾取、不计入 10 个组件。

### 7.2 绘制内容

- 10 组件：15 点椭圆收集镜折线 + 背面短刻线 + 中心孔光圈；水平掩模（6px 紫线 + 吸收齿，齿位取 `mask_absorbed` 光线真实落点）；水平晶圆（浅绿胶层 + 衬底刻线）；闭合平台框（6% 填充 + 四角括号）；照明镜/M1/M2（背面刻线，照明额外 7 条 facet）；点光源（琥珀点 + 两圈同心环，亮度随 `intensity_factor`）；锡滴流（虚线 + 液滴 + 当前液滴环）；驱动激光（沿内核 `points`，在收集镜孔后绘制以表达穿孔）。
- 光线：主体 `C_BEAM` 1.5px，`alpha = (0.27 + 0.42 × intensity) × animation.intensity_factor`；末端 28% 按世界弧长截取，命中绿 / 吸收红，alpha 同样乘 `intensity_factor`；`missed` 整条灰虚线；命中点琥珀点，吸收点红 ×。故障折扣没有硬编码 `×0.42/×0.62`，仅使用单条光线强度→alpha 的形状系数。
- 平台失同步：平台/晶圆按 `animation.stage_offset_x_du` 平移，标称位置画灰色虚线幽灵，胶囊标注 `平台偏移 {:+.2} du`（带符号、取内核实际值，如 `+1.85 du`）。
- 坐标纸：竖线每 50 du / 横线每 20 du，100/40 du 加深；刻度数字 10px mono；右下角按当前 scale 画 `50 du` 比例尺；`x=95` 光轴虚线；缩放/平移不改变 du 语义。
- 标签：20px 近黑胶囊 + 12px 中文 + 组件色圆点 + 1px 引线；1366 档按 `掩模 > 光源/收集镜 > 照明/晶圆 > POB > 平台/激光 > 锡滴` 优先级做碰撞隐藏，隐藏仅不画文字，拾取候选不受影响。
- 画布头：光线/标签/网格三个开关 + `− / 百分比 / + / 适应` 缩放组；1920 显示双色图例，1366 隐藏图例（由右栏承担）。

### 7.3 交互与三态

- 相机：`screen_x = cx + (x−mx)·s`、`screen_y = cy − (z−mz)·s`，z 越大越靠上；fit 窗口 `x[-292,212]/z[-86,98]`（仅给标签留余量）；缩放 clamp `[0.25,8]`，Ctrl+滚轮以指针为锚，普通滚轮不缩放；拖拽平移，双击/“适应”复位。
- 拾取：点击 6px 内最近光线顶点/命中点，`Pick { ray_id, component, x, z, intensity }` 存在 `WorkbenchApp.canvas`，经 `WorkbenchApp::picked()` 供 PR7-07 右栏回读；右栏已给出最小可读回读与“清除”；Esc 清除。IF 菱形不进候选。
- 快捷键：空格播放/暂停、R 运行一次，均用 `input.key_pressed`；任一控件/输入框聚焦时不触发，避免打字误提交。播放完成事件按 `DEFAULT_STEP_TU=0.25` 推进，复用 `submit_device_view_job` 的单 worker 路径；工作台本地参数经 `config_value()` 映射为内核 `source.*/optics.*/resist.peb.diffusion_nm` 字段后随请求提交。
- 三态：空态保留坐标纸并显示“尚未运行 / 点『运行』生成光路”；计算中保留上帧 + 顶部 2px 往返进度条 + “正在重算光路…”；错误态顶部 36px 错误条 `device_view 失败：<可读原因>` + “重试”，保留上帧并在右上角标“旧结果”。页脚三行原文固定可见且不被缩放/滚动影响。

### 7.4 验证

- 新增 `panels/workbench_canvas.rs` 单测 13 项：z 方向不翻转、x 不翻转、缩放 clamp、6px 拾取、IF 从 mapping 读取、末端 28% 弧长、对抗样例（见下）、带符号偏移文案、1366 碰撞隐藏、页脚红线原文、错误前缀去重、进度条围栏、归档 10 组件/8 点光线；另在工作台补 2 项（config 映射、回读状态）。
- **对抗样例**：构造 `animation.intensity_factor=0.5` 与 `animation.stage_offset_x_du=1.85`，直接断言 `ray_body_alpha` / `ray_tail_alpha` 的乘子为 0.5、`stage_offset_text` 为 `平台偏移 +1.85 du` 且不含 `12.0`、几何平移 `55 → 56.85`。界面不会写着 `+12.0 du` 而数据是 `1.85`。
- 带真实 DLL 的完整轮次：`EUV_DLL_PATH=E:/my-works/euvlab/build_manual/euv.dll`，`CARGO_TARGET_DIR` 指向系统临时目录；C ABI / `device_view` 字段语义 / 组件 id / 故障枚举均未改，未新增 Rust 依赖，未提交 git。

## 8. PR7-07 右栏指标、动画、回读与状态

### 8.1 右栏（1920 / 1366）

- 标题 `实时指标` + 右侧 `seed N` mono 胶囊；seed 取 `DeviceViewData.seed`，空态回退本地控件值。
- 2×2 指标卡（1920 124×112 / 1366 92×88）：标签 12px、数值 22px（1366 为 20px）mono、单位/副行 12px、命中率与均匀度带 3px 比例条。
  - 命中率 = `metrics.throughput` 百分比，副行 `hit_count / ray_count 条`；均匀度 = `metrics.uniformity` 保留 3 位，副行 `0.00–1.00`。
  - 强度因子 = `animation.intensity_factor` 保留 2 位 + 教学百分比，副行 `相对亮度`；hover tooltip 固定为 `教学相对值，非功率/反射率`。
  - 平台偏移 = `animation.stage_offset_x_du` 带符号保留 2 位（如 `+1.85 du`），副行 `X 方向`；负数显示 `-`，零附近不写 `-0.00`。
- 光线去向：6px 堆叠条按 `rays[].terminated_reason` 在客户端统计三类数量，下面 3 行图例 + 数字；与画布同一份 `DeviceViewData`，数量随配置/故障变化。
- 动画字段：锡滴 Z = `animation.droplet_z_du`，激光相位 = `animation.laser_phase`，`激光脉冲` 胶囊读 `laser_pulse_on`，`当前故障` 胶囊只显示中文文案（由冻结五枚举映射），不暴露枚举名。
- 选中回读：空态两行提示；有 `Pick` 时显示 `ray #id · component`、`x/z du`、`intensity`，数据来自 `WorkbenchApp::picked()`（PR7-06 画布拾取），“清除”按钮调用 `canvas.clear_picked()`；Esc 由画布侧同步清除。
- 仅 1920 显示三段运行信息（内核就绪/队列空闲/本次条数与耗时）与底部 `teaching_v0.1 · 2D XZ`；耗时是提交→完成的客户端量测，明确标注，不冒充内核耗时，不入归档。1366 隐藏这两块。

### 8.2 底栏与时间轴

- 30px 自绘圆形播放钮与文字播放状态；`时间 {:.2} tu`；滑轨 0–10 tu、11 个 1 tu 刻度、12px 拇指、两端 `0` / `10 tu`。
- 播放时按 `DEFAULT_STEP_TU=0.25` 推进，滑轨上限扩到 `max(10, time+2)`；超过 10 tu 回到 0。拖动滑轨只改本地值并标脏，点运行/播放步进才提交。
- 右侧故障胶囊的圆点颜色按设计稿 §8 编码（灰/琥珀/琥珀/紫/红），文案为中文；操作提示 1920 为完整串、1366 缩短为 `Ctrl+滚轮缩放`。

### 8.3 动效与三态

- 指标数值变化时记录 `ctx.input().time`，150ms 内从 muted 插值到目标色；只插颜色，不滚动数字。时间倒退或超出窗口直接给终值，避免边界闪烁。
- `WorkbenchApp::needs_continuous_repaint()` 仅在播放/作业在途为真；静态时主循环不再每 50ms 请求重绘，淡入剩余时间由右栏按需 `request_repaint_after`。
- 三态由 `WorkbenchApp::state()` 统一给出，与画布一致：空态提示尚未运行、计算中提示正在重算并保留上一帧、错误态保留上一帧并标 `旧结果`，不静默回退。错误文案画布与右栏共用 `format_device_view_error` 前缀，不重复。

### 8.4 验证与对抗样例

- 本卡新增 9 项 Rust 单测：指标格式化、五故障中文映射、三态与错误保留旧帧、回读四字段、150ms 淡入边界、光线去向统计、时间轴范围与步进、运行信息来源、红线/tooltip 文案。
- **对抗样例**：构造 `animation.intensity_factor=0.5` 与 `animation.stage_offset_x_du=1.85`，断言右栏格式化为 `0.50` + `50%`、`+1.85 du`，且不含 `0.733` / `12.0`；与 PR7-06 画布侧对抗样例同源同值。
- 带真实 DLL 全套 `cargo test`：114 passed / 0 failed / 0 filtered；未新增依赖，未改构建系统 / 内核 / C ABI / PR7-06 画布绘制核心；未提交 git。

## 9. PR7-08 UI 测试与 fixture 适配

### 9.1 测试清单

| 用例 | 前置 | 覆盖 |
|---|---|---|
| `acceptance::device_view_matches_cli_fixture` | 需 `EUV_DLL_PATH` | 真实 DLL `euv_exec` 的 `device_view` 默认帧与 `source_power_drop` 帧，逐字段对齐 v2 归档 |
| `acceptance::workbench_v2_fixture_drives_displayed_values_and_canvas_geometry` | 无 DLL | v2 归档 → `parse_device_view_json` → `DeviceViewData` → 右栏指标 / 画布关键函数端到端 |
| `workbench::tests::*` / `panels::workbench_canvas::tests::*` / `panels::device_view::tests::*` | 无 DLL | 两档布局、1366 高度、令牌与红线文案、坐标变换、拾取、IF mapping、三态与指标格式 |

- 真实 DLL fixture 比对：`ok` 与整个 `result` 逐字段比对（顶层字段集合也校验，不新增/缺失）；显式校验 10 个冻结组件 id 顺序、15 点收集镜折线、中心光线 `ray #10` 的 8 个点、IF waypoint（`points[2] = mapping.if_x_du/if_z_du = (-70,0)`）、`metrics`、`animation` 全字段；再用 `parse_device_view_json` 解析 live 与归档，断言两份 `DeviceViewData` 相等，证明 UI 解析路径与 CLI 同源。顶层 `notes` 是 CLI 包装层文字，不属于冻结 `result`，不参与比对（复用 PR7-04 的逐字节一致结论）。
- 工作台端到端：命中率 `85.7%`、副行 `18 / 21 条`、均匀度 `0.889`、强度因子 `1.00`、平台偏移 `+0.00 du`、锡滴 Z `69.17 du`、激光相位 `0.009`、脉冲 `开`、故障 `无故障`、光线去向 `18/1/2` 全部从归档字段派生；画布侧校验 `if_position` = `(-70,0)`、中心光线 8 点逐点一致、`stage_offset_text` / `offset_point` 使用内核实际偏移、`tail_polyline` 取同一条 8 点光线的 28% 末端、`ray_body_alpha` 随 `intensity_factor` 线性缩放。未改 PR7-06/07 的绘制与指标核心逻辑。
- 无 DLL 时：`device_view_matches_cli_fixture` 打印 `EUV_DLL_PATH 未设置，跳过 PR7-08 设备前视图 fixture 验收` 并返回；工作台 fixture 与其余单测照常执行。`acceptance_pr3_full_loop` 仍是硬前置，不在无 DLL 轮次冒充通过。

### 9.2 两档布局验证方式

- 1920×1080 与 1366×768 由 `regions_for_window` 的纯函数单测校验：顶栏/左栏/画布/右栏/底栏、画布头与页脚高度均按冻结尺寸断言；`canvas_occupies_required_width_and_height` 同时校验画布宽 ≥60%、高 ≥55%。这是布局计算值验证，不是像素级截图比对。
- 1366 左栏内容高度：`left_content_estimate(LAYOUT_1366) = 564 px`，小于左栏可用高度 628 px（余量 64 px）；PR7-05 已按设计稿 §3.2 手工测算并记录该值，运行期再由 `WorkbenchApp::last_left_content_h` 记录 egui 实际光标高度。该 564 px 是布局计算值，**不是截图逐像素量测**。
- 红线文案继续由自动测试兜底：顶栏角标原文、画布页脚三行原文、`contains_forbidden_phrase` 与 tooltip「教学相对值，非功率/反射率」均在单测中断言。

### 9.3 真实 DLL fixture 命令与结果

```bash
export PATH="$HOME/.cargo/bin:$PATH"
export EUV_DLL_PATH=E:/my-works/euvlab/build_manual/euv.dll
export CARGO_TARGET_DIR=/tmp/euvlab_pr78_target   # 系统临时目录，不写仓库 target
cargo test --manifest-path E:/my-works/euvlab/ui/Cargo.toml --offline
```

无 DLL 轮次（PR3 硬前置用例按既有规则显式排除）：

```bash
cargo test --manifest-path E:/my-works/euvlab/ui/Cargo.toml --offline -- --skip acceptance_pr3_full_loop
```

- 真实 DLL 全量：**115 passed / 0 failed / 0 filtered**（基线 114，本卡新增 1 项）；两份 v2 归档与 live `result` 逐字段一致。
- 无 DLL + 跳过 PR3：**114 passed / 0 failed / 1 filtered**；PR7-08 fixture 打印跳过并 pass，其他测试不受影响。
- 未新增 Rust 依赖；未改构建系统、内核源码、C ABI、PR7-06/07 绘制与指标核心；未提交 git。

### 9.4 测试边界

- 本卡**未人工点击 GUI**：交互项由既有 egui 状态机/纯函数单测覆盖，人工点击保留给 PR7-09 的 MANUAL 项。
- 1366 左栏 564 px 与两档区域尺寸均为布局计算值，非像素级截图比对；字体渲染差异不在本卡断言范围。
- 只验证 2D XZ 教学数据链路；无 3D、不接真实机台参数、不声明物理精度等级；`du/tu` 是教学单位；故障数值由内核 `animation` 驱动，UI 不自行编造。
