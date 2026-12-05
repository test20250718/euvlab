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
