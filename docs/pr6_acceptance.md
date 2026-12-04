# PR6 集成验收报告

> 验收口径：教学级 L0 / 非工程级。PR6 只提供 **2D 前视图 XZ** 教学示意；`du`（长度）与 `tu`（时间）均为抽象教学单位，不绑定 nm/m 或物理秒。不接真实机台参数与受控参数，不宣称工程级、可流片或绝对精度。

## 1. 验收执行

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\acceptance_pr6.ps1
```

脚本为 PowerShell 5.1 兼容、ASCII-only 源码（中文文件名由 Unicode 码点拼接），只向系统临时目录写暂存文件；不改 `core/`、`ui/`、`CMakeLists.txt`、Cargo 文件或任务卡。

## 2. 五项结果

| # | 项目 | 结果 | 实测证据 |
|---|---|---|---|
| 1 | C++ 全量构建与红线 | PASS | CMake 43/43、100% tests passed、build track DONE；手工轨 42 个 C++ 测试 + test_redlines，共 43 个可执行文件，`REDLINES: 7/7 PASS`；暂存的 `test_redlines.exe` 末行严格等于 `REDLINES: 7/7 PASS` |
| 2 | PR6 六个新单元测试全绿 | PASS | `test_device_contract`、`test_device_geometry`、`test_device_layout`、`test_device_ray_trace`、`test_device_timeline`、`test_device_view_command` 全部 exit 0，末行同时含 `all checks passed` 与 `teaching-scale L0 / non-engineering-grade` |
| 3 | CLI 可复现与归档一致 | PASS | `euvcli device-view` 两次 stdout 逐字节相同；换 `--seed 2` 输出不同；`device_view_default.json` 与 `device_view_source_drop.json` 均与 live 输出逐字节一致；两份可解析，`ray_count=21`、`plane=XZ`、`units=du`、`fidelity_level=teaching_v0.1`、10 组件；source_drop 的 `intensity_factor` 严格低于默认 |
| 4 | UI 面板与 CLI 一致 | PASS | 真实 DLL 下 `device_view_matches_cli_fixture` 实跑（打印 `PR6-08 fixture` 标记）并比对组件/光线/metrics/animation 与故障强度；`panels::device_view::tests` 10 项全过，含架构师补的诚实性红线对抗样例 |
| 5 | DoD 文件清单缺失 0 | PASS | 代码 10 + 测试 6 + 文档 12 + 演示产物 3，共 31 个文件全部存在，缺失 0 |

末行：`PR6 ACCEPTANCE: PASS`

## 3. 架构师独立复验记录

- **PR6-01~08 逐卡复验**：每卡均跑 CMake 与手工 MSVC 双轨，测试数从 38 递增到 43；所有新 `.cpp`/test 均纳入双轨构建系统。
- **关键几何修正（PR6-03）**：执行者初版掩模为固定竖直段，中心光线会被弹回照明侧。抽出 `make_reflective_segment()`，按参考入射/出射方向统一构造五个反射式元件，并补中心光线反射对抗断言。
- **关键机理修正（PR6-04）**：执行者初版用 `id % 11 == 5` 决定掩模吸收，不满足任务卡"吸收区间"。独立探针实测掩模命中线段参数 `s∈[0.450,0.548]`，改为几何吸收带 `s∈[0.545,0.555]`，补四条对抗断言；21→81 分箱方差仍下降，硬验收未放宽。
- **诚实性补强（PR6-08）**：发现 UI 解析未校验 `teaching_scale` / `non_engineering_grade` / `fidelity_level`，伪造结果会被接受却仍显示"教学级"声明。补上教学标记、三枚举终止原因与全部相对量 `[0,1]` 范围校验，并补三项对抗样例。
- **CLI 抽查（PR6-07）**：15 组错误参数退出码全符合；config 链路实测数组/越界 sigma/UTF-8 BOM 均由内核严格拒绝，合法 config 映射正确。

## 4. 如实登记的边界

- 只有 **2D 前视图 XZ**；没有 3D、没有 Y 轴参与，不是 L0 以上设备模型。
- `du` / `tu` 是教学抽象单位；`intensity` / `throughput` / `uniformity` / `intensity_factor` 都是相对量，不是真实 EUV 功率、产率或良率。
- 反射式镜面在 60 du 短镜面上采用"反射后朝下一元件中心 ±0.5° 限幅引导"的非物理教学示意；中心光线严格反射并穿过五个锚点。
- 故障是 PR6-05 的教学联动，不替代 PR5 统计模型；`seed` 抖动由自写位混合产生，无 `<random>`/时钟/全局状态。
- 薄掩模 M3D 措辞仍为 **MANUAL** 人工核对，未伪称自动 PASS；红线 7 报告中该条为 MANUAL 而非机器判定。
- **未人工点击 GUI**：验收通过 Rust 面板单测、真实 DLL fixture 与 CLI 归档一致性完成，未做人工鼠标操作截图或目视确认渲染效果。
- 播放期间每次完成事件会把 `time_tu` / `seed` / `fault` 回写为该帧结果取值，手动调参需先暂停。
- `--config` 文件内容原样嵌入请求，不剥离 UTF-8 BOM；带 BOM 的 JSON 由内核判为 malformed 并返回 exit 4。
- 客户数据不上传；所有新增映射参数均标注 `source=assumption`。

## 5. 结论

PR6 九张任务卡全部完成，五项集成验收全 PASS。设备级 2D 前视图（XZ）教学仿真已与既有数值内核、CLI、UI 打通；所有新增物理与几何实现均为自研，教学级 L0 / 非工程级标注贯穿代码、文档与响应。
