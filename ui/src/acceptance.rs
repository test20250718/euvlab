//! PR3-11：PR3 集成验收（仅测试模块）。
//!
//! 闭环：打开内核 + 队列 + 参数面板 -> 改参数 -> sweep -> 看图（aerial / 胶轮廓 /
//! Bossung）-> 导出 CSV/PNG 并逐值读回。UI 线程只 submit / poll / cancel，
//! poll 耗时与总耗时都设硬上限，证明界面不被计算阻塞。
//!
//! 本测试有真实 DLL 前置条件：未设置 EUV_DLL_PATH、路径不符或加载失败都直接
//! panic，不允许静默跳过。脚本会在带 DLL 的检查里显式设置该变量。

#![allow(dead_code)]

use crate::app::{JobKind, JobRequest, JobStatus, TaskQueue, WorkerEvent};
use crate::export::{
    bossung_csv, config_hash, export_filename, metrics_csv, sweep_csv, write_heatmap_png,
    write_text,
};
use crate::ffi::{EuvKernel, FieldSnapshot};
use crate::panels::device_view::COMPONENT_IDS;
use crate::panels::workbench_canvas::{
    if_position, offset_point, ray_body_alpha, stage_offset_text, tail_polyline, RAY_TAIL_FRACTION,
};
use crate::panels::{
    parse_device_view_json, parse_metrics_json, parse_scenario_json, parse_sweep_result_json,
    scenario_matches, BossungData, MetricsData, ParamsPanel, Scenario, TimelineView,
};
use crate::render::{cd_from_profile, rgba_from_field};
use crate::workbench::{
    animation_snapshot, format_signed_du, metric_snapshot, ray_totals, WorkbenchApp, WorkbenchState,
};
use serde_json::Value;
use std::fs::{self, File};
use std::path::{Path, PathBuf};
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

const EXPECTED_DLL: &str = "E:/my-works/euvlab/build_manual/euv.dll";
/// PR7-04 重生成的 v2 归档；UI / CLI / 测试共用同一份基线。
const DEVICE_VIEW_DEFAULT_FIXTURE: &str =
    include_str!("../../data/examples/cli_outputs/device_view_default.json");
const DEVICE_VIEW_SOURCE_DROP_FIXTURE: &str =
    include_str!("../../data/examples/cli_outputs/device_view_source_drop.json");
const LOOP_MARKER: &str = "PR3 ACCEPTANCE LOOP";
const SWEEP_BUDGET: Duration = Duration::from_secs(5);
const POLL_LIMIT: Duration = Duration::from_millis(100);

struct TempDirGuard(PathBuf);

impl TempDirGuard {
    fn new() -> Self {
        let nanos = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .map(|d| d.as_nanos())
            .unwrap_or(0);
        let path = std::env::temp_dir().join(format!(
            "euvlab_pr3_acceptance_{}_{}",
            std::process::id(),
            nanos
        ));
        match fs::create_dir_all(&path) {
            Ok(()) => Self(path),
            Err(e) => panic!("创建 PR3 验收临时目录失败：{}：{}", path.display(), e),
        }
    }
}

impl Drop for TempDirGuard {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

#[derive(Debug)]
struct PollTrace {
    costs: Vec<Duration>,
    total: Duration,
    events: Vec<WorkerEvent>,
}

impl PollTrace {
    fn max_cost(&self) -> Duration {
        self.costs.iter().copied().max().unwrap_or_default()
    }
}

fn is_terminal(status: &JobStatus) -> bool {
    matches!(
        status,
        JobStatus::Done | JobStatus::Failed(_) | JobStatus::Cancelled
    )
}

/// UI 线程口径的轮询：只排空事件，不等待内核；每次调用单独计时。
fn poll_until_terminal(
    queue: &mut TaskQueue,
    id: u64,
    label: &str,
    budget: Duration,
) -> PollTrace {
    let started = Instant::now();
    let mut costs = Vec::new();
    let mut events = Vec::new();
    loop {
        let before = Instant::now();
        let drained = queue.poll();
        let cost = before.elapsed();
        costs.push(cost);
        events.extend(drained);
        if cost >= POLL_LIMIT {
            panic!(
                "PR3 验收失败：{} 作业 id={} 的一次 poll 耗时 {:?}，UI 线程会被卡住（上限 < {:?}）",
                label, id, cost, POLL_LIMIT
            );
        }
        if is_terminal(queue.status()) {
            break;
        }
        if started.elapsed() >= budget {
            panic!(
                "PR3 验收失败：{} 作业 id={} 在 {:?} 内未到终态，状态={}",
                label,
                id,
                budget,
                queue.status()
            );
        }
        std::thread::sleep(Duration::from_millis(1));
    }
    PollTrace {
        costs,
        total: started.elapsed(),
        events,
    }
}

fn submit(queue: &mut TaskQueue, id: u64, kind: JobKind, json: String, label: &str) {
    match queue.submit(JobRequest { id, kind, json }) {
        Ok(()) => {}
        Err(e) => panic!("PR3 验收失败：提交 {} 作业失败：{}", label, e),
    }
}

fn require_done(events: &[WorkerEvent], id: u64, label: &str) -> String {
    for event in events {
        match event {
            WorkerEvent::Completed { id: got, json } if *got == id => return json.clone(),
            WorkerEvent::Failed { id: got, error } if *got == id => {
                panic!("PR3 验收失败：{} 作业 id={} 执行失败：{}", label, id, error)
            }
            WorkerEvent::Cancelled(got) if *got == id => {
                panic!("PR3 验收失败：{} 作业 id={} 被意外取消", label, id)
            }
            _ => {}
        }
    }
    panic!(
        "PR3 验收失败：{} 作业 id={} 未收到 Completed 事件，实际事件：{:?}",
        label, id, events
    );
}

fn require_cancelled(events: &[WorkerEvent], id: u64) {
    let ok = events
        .iter()
        .any(|event| matches!(event, WorkerEvent::Cancelled(got) if *got == id));
    assert!(
        ok,
        "PR3 验收失败：取消作业 id={} 未收到 Cancelled 事件，实际事件：{:?}",
        id, events
    );
}

fn parse_json(text: &str, label: &str) -> Value {
    match serde_json::from_str::<Value>(text) {
        Ok(value) => value,
        Err(e) => panic!("PR3 验收失败：{} 结果不是合法 JSON：{}", label, e),
    }
}

fn parse_f64(text: &str, label: &str) -> f64 {
    match text.parse::<f64>() {
        Ok(value) => value,
        Err(e) => panic!("PR3 验收失败：{} 读回的数值 '{}' 非法：{}", label, text, e),
    }
}

fn scenario_by_id<'a>(scenarios: &'a [Scenario], id: &str) -> &'a Scenario {
    match scenarios.iter().find(|item| item.id == id) {
        Some(scenario) => scenario,
        None => panic!("PR3 验收失败：内置场景中找不到 {}", id),
    }
}

/// 从 CSV 读回单个值并与 UI 数据结构逐值比较。
fn assert_csv_value(text: &str, row: usize, col: usize, expected: f64, label: &str) {
    let lines: Vec<&str> = text.trim_end().lines().collect();
    let line = match lines.get(row) {
        Some(line) => *line,
        None => panic!("PR3 验收失败：{} CSV 缺少第 {} 行：{}", label, row, text),
    };
    let cell = match line.split(',').nth(col) {
        Some(cell) => cell,
        None => panic!("PR3 验收失败：{} CSV 第 {} 行缺少第 {} 列", label, row, col),
    };
    let actual = parse_f64(cell, label);
    assert_eq!(
        actual, expected,
        "PR3 验收失败：{} CSV [{},{}] 与 UI 数据不一致：导出 {}，UI {}",
        label, row, col, actual, expected
    );
}

#[test]
fn acceptance_pr3_full_loop() {
    eprintln!("{} BEGIN", LOOP_MARKER);

    // ---- 前置：必须显式指向本仓库的 euv.dll，不做静默跳过 ----------------
    let raw = match std::env::var_os("EUV_DLL_PATH") {
        Some(value) if !value.is_empty() => value,
        _ => panic!(
            "PR3 集成验收失败：未设置 EUV_DLL_PATH。请设置 EUV_DLL_PATH={} 后重跑；本测试不允许静默跳过。",
            EXPECTED_DLL
        ),
    };
    let dll_path = PathBuf::from(&raw);
    let expected_path = Path::new(EXPECTED_DLL);
    if dll_path != expected_path {
        panic!(
            "PR3 集成验收失败：EUV_DLL_PATH 指向 '{}'，期望 '{}'。",
            dll_path.display(),
            expected_path.display()
        );
    }
    let kernel = match EuvKernel::load(&dll_path) {
        Ok(kernel) => kernel,
        Err(e) => panic!(
            "PR3 集成验收失败：无法加载内核 DLL '{}'：{}；请先运行 scripts\\build_msvc.ps1。",
            dll_path.display(),
            e
        ),
    };
    let version = match kernel.kernel_version() {
        Ok(version) => version,
        Err(e) => panic!("PR3 集成验收失败：读取内核版本失败：{}", e),
    };
    eprintln!("{} 内核版本={}", LOOP_MARKER, version);

    // ---- 打开：内核 + TaskQueue + 参数面板 -------------------------------
    let mut queue = TaskQueue::new(std::sync::Arc::new(kernel));
    let mut params = ParamsPanel::default();
    eprintln!("{} 打开：EuvKernel + TaskQueue + ParamsPanel OK", LOOP_MARKER);

    // ---- 改参数：导入 02_dose_sweep 场景并显式修改 dose ------------------
    let scenarios = match crate::panels::scenarios::load_builtin() {
        Ok(scenarios) => scenarios,
        Err(e) => panic!("PR3 验收失败：加载内置场景失败：{}", e),
    };
    let sweep_scenario = scenario_by_id(&scenarios, "02_dose_sweep");
    let bossung_scenario = scenario_by_id(&scenarios, "03_bossung");
    match params.import_config_json(sweep_scenario.config.to_string().as_str()) {
        Ok(()) => {}
        Err(e) => panic!("PR3 验收失败：导入场景 {} 配置失败：{}", sweep_scenario.id, e),
    }
    match params.validate() {
        Ok(()) => {}
        Err(errors) => panic!("PR3 验收失败：导入后的参数校验失败：{}", errors.join("；")),
    }
    match params.set_value("source.dose", 30.0) {
        Ok(()) => {}
        Err(e) => panic!("PR3 验收失败：set_value(source.dose, 30.0) 失败：{}", e),
    }
    match params.validate() {
        Ok(()) => {}
        Err(errors) => panic!("PR3 验收失败：改参数后校验失败：{}", errors.join("；")),
    }
    eprintln!("{} 改参数：导入 02_dose_sweep，source.dose=30.0", LOOP_MARKER);

    // ---- 扫描：场景端点 -> sweep 作业 -> 非阻塞 poll ----------------------
    let spec = match &sweep_scenario.sweep {
        Some(spec) => spec,
        None => panic!("PR3 验收失败：场景 02_dose_sweep 缺少 sweep 端点"),
    };
    let sweep_request = match crate::sweep_request_json(&params, spec) {
        Ok(json) => json,
        Err(e) => panic!("PR3 验收失败：构造 sweep 请求失败：{}", e),
    };
    let request_json = parse_json(&sweep_request, "sweep 请求");
    if request_json.get("cmd").and_then(Value::as_str) != Some("sweep") {
        panic!("PR3 验收失败：sweep 请求 cmd 字段错误：{}", sweep_request);
    }
    submit(&mut queue, 1, JobKind::Sweep, sweep_request, "sweep");
    let sweep_trace = poll_until_terminal(&mut queue, 1, "sweep", SWEEP_BUDGET);
    let sweep_json = require_done(&sweep_trace.events, 1, "sweep");
    if sweep_trace.total >= SWEEP_BUDGET {
        panic!(
            "PR3 验收失败：sweep 总耗时 {:?} 超过 {:?}",
            sweep_trace.total, SWEEP_BUDGET
        );
    }
    let mut sweep = match parse_sweep_result_json(&sweep_json) {
        Ok(sweep) => sweep,
        Err(e) => panic!("PR3 验收失败：解析 sweep 结果失败：{}", e),
    };
    // 用真实请求端点覆盖，避免依赖内核 envelope 是否回传 from/to。
    sweep.from = spec.from;
    sweep.to = spec.to;
    if let Err(e) = scenario_matches(sweep_scenario, None, Some(&sweep), None) {
        panic!("PR3 验收失败：{}", e);
    }
    let expected_cd = match sweep_scenario.expected.get("cd_nm").and_then(Value::as_array) {
        Some(values) => values,
        None => panic!("PR3 验收失败：场景 expected.cd_nm 缺失"),
    };
    if sweep.cd_nm.len() != 7 || expected_cd.len() != 7 {
        panic!(
            "PR3 验收失败：期望 7 个 CD，实际 sweep={}，expected={}",
            sweep.cd_nm.len(),
            expected_cd.len()
        );
    }
    for (index, (actual, expected)) in sweep.cd_nm.iter().zip(expected_cd.iter()).enumerate() {
        let expected = match expected.as_f64() {
            Some(value) => value,
            None => panic!("PR3 验收失败：expected.cd_nm[{}] 非数值", index),
        };
        if (actual - expected).abs() > 1e-4 {
            panic!(
                "PR3 验收失败：CD[{}] 与场景 expected 不一致：实际 {}，期望 {}",
                index, actual, expected
            );
        }
    }
    let cd_list = sweep
        .cd_nm
        .iter()
        .map(|v| format!("{:.8}", v))
        .collect::<Vec<_>>()
        .join(", ");
    eprintln!(
        "{} 扫描：7 CD=[{}] nm；总耗时 {:?}；poll 次数={}；poll 最大耗时 {:?}",
        LOOP_MARKER,
        cd_list,
        sweep_trace.total,
        sweep_trace.costs.len(),
        sweep_trace.max_cost()
    );

    // ---- 取消：提交慢作业后立即取消，确认状态回滚且旧结果清空 ------------
    // sweep 作业不产生场快照，因此"旧结果"指 sweep 的 last_result；
    // 该结果在 Cancelled 事件到达后必须被回滚清空。
    let had_old_result = queue.last_result().is_some();
    if !had_old_result {
        panic!("PR3 验收失败：取消前应有 sweep 结果");
    }
    let cancel_request = match params.simulate_request_json() {
        Ok(json) => json,
        Err(e) => panic!("PR3 验收失败：构造取消测试作业失败：{}", e),
    };
    submit(&mut queue, 2, JobKind::Simulate, cancel_request, "cancel 测试");
    queue.cancel();
    let cancel_trace = poll_until_terminal(&mut queue, 2, "cancel", SWEEP_BUDGET);
    require_cancelled(&cancel_trace.events, 2);
    if queue.last_result().is_some()
        || queue.field().is_some()
        || queue.resist_field().is_some()
    {
        panic!("PR3 验收失败：Cancelled 后旧结果/场快照未被清空");
    }
    eprintln!(
        "{} 取消：Cancelled 收到；旧结果(last_result/场快照)已清空；poll 最大耗时 {:?}",
        LOOP_MARKER,
        cancel_trace.max_cost()
    );

    // ---- 看图：simulate -> aerial / 胶轮廓 / CD 一致 ----------------------
    let simulate_request = match params.simulate_request_json() {
        Ok(json) => json,
        Err(e) => panic!("PR3 验收失败：构造 simulate 请求失败：{}", e),
    };
    submit(
        &mut queue,
        3,
        JobKind::Simulate,
        simulate_request,
        "simulate",
    );
    let simulate_trace = poll_until_terminal(&mut queue, 3, "simulate", SWEEP_BUDGET);
    let simulate_json = require_done(&simulate_trace.events, 3, "simulate");
    let metrics: MetricsData = match parse_metrics_json(&simulate_json) {
        Ok(metrics) => metrics,
        Err(e) => panic!("PR3 验收失败：解析 simulate 指标失败：{}", e),
    };
    let aerial: FieldSnapshot = match queue.field() {
        Some(snapshot) => snapshot.clone(),
        None => panic!("PR3 验收失败：TaskQueue 未保存 aerial 场快照"),
    };
    if aerial.width != 64 || aerial.height != 64 || aerial.data.len() != 4096 {
        panic!(
            "PR3 验收失败：aerial 尺寸应为 64x64/4096，实际 {}x{}/{}",
            aerial.width,
            aerial.height,
            aerial.data.len()
        );
    }
    let resist: FieldSnapshot = match queue.resist_field() {
        Some(snapshot) => snapshot.clone(),
        None => panic!("PR3 验收失败：TaskQueue 未保存胶轮廓快照"),
    };
    if resist.width != 64 || resist.height != 1 || resist.data.len() != 64 {
        panic!(
            "PR3 验收失败：胶轮廓应为 width=64/height=1/64 点，实际 {}x{}/{}",
            resist.width,
            resist.height,
            resist.data.len()
        );
    }
    let cd_from_ui = match cd_from_profile(&resist, 0.7) {
        Ok(cd) => cd,
        Err(e) => panic!("PR3 验收失败：UI 胶轮廓 CD 计算失败：{}", e),
    };
    let cd_diff = (cd_from_ui - metrics.cd_nm).abs();
    if cd_diff >= 0.05 {
        panic!(
            "PR3 验收失败：轮廓 CD ({}) 与 JSON result.metrics.cd_nm ({}) 差值 {} >= 0.05 nm",
            cd_from_ui, metrics.cd_nm, cd_diff
        );
    }
    let document = parse_json(&simulate_json, "simulate");
    let json_cd = document
        .get("result")
        .and_then(|v| v.get("metrics"))
        .and_then(|v| v.get("cd_nm"))
        .and_then(Value::as_f64)
        .unwrap_or(f64::NAN);
    if (json_cd - metrics.cd_nm).abs() > 1e-12 {
        panic!(
            "PR3 验收失败：JSON cd_nm ({}) 与 MetricsData.cd_nm ({}) 不一致",
            json_cd, metrics.cd_nm
        );
    }
    eprintln!(
        "{} 看图：aerial {}x{}/{} 点；resist {}x{}；轮廓 CD={:.8} nm，JSON cd_nm={:.8} nm，差值={:.8} nm",
        LOOP_MARKER,
        aerial.width,
        aerial.height,
        aerial.data.len(),
        resist.width,
        resist.height,
        cd_from_ui,
        metrics.cd_nm,
        cd_diff
    );

    // ---- 看图：process_window -> Bossung ---------------------------------
    let pw_request = match crate::process_window_request_json(&params) {
        Ok(json) => json,
        Err(e) => panic!("PR3 验收失败：构造 process_window 请求失败：{}", e),
    };
    submit(
        &mut queue,
        4,
        JobKind::ProcessWindow,
        pw_request,
        "process_window",
    );
    let pw_trace = poll_until_terminal(&mut queue, 4, "process_window", SWEEP_BUDGET);
    let pw_json = require_done(&pw_trace.events, 4, "process_window");
    let bossung: BossungData = match crate::panels::bossung::parse_result_json(&pw_json) {
        Ok(bossung) => bossung,
        Err(e) => panic!("PR3 验收失败：解析 Bossung 失败：{}", e),
    };
    if let Err(e) = scenario_matches(bossung_scenario, None, None, Some(&bossung)) {
        panic!("PR3 验收失败：{}", e);
    }
    if (bossung.dof_nm - 200.0).abs() > 1e-6 || (bossung.el_percent - 40.0).abs() > 1e-6 {
        panic!(
            "PR3 验收失败：期望 dof=200/el=40，实际 dof={}/el={}",
            bossung.dof_nm, bossung.el_percent
        );
    }
    eprintln!(
        "{} 看图：Bossung dof_nm={} el_percent={} doses={:?} defocus={:?}",
        LOOP_MARKER,
        bossung.dof_nm,
        bossung.el_percent,
        bossung.doses,
        bossung.defocus_nm
    );

    // ---- 导出：四个文件都带 config_hash，读回逐值一致 --------------------
    let temp = TempDirGuard::new();
    let hash = match config_hash(&params) {
        Ok(hash) => hash,
        Err(e) => panic!("PR3 验收失败：计算 config_hash 失败：{}", e),
    };
    let names = [
        export_filename(&hash, "metrics", "csv"),
        export_filename(&hash, "sweep", "csv"),
        export_filename(&hash, "bossung", "csv"),
        export_filename(&hash, "heatmap", "png"),
    ];
    for name in &names {
        if !name.contains(&hash) {
            panic!("PR3 验收失败：导出文件名 {} 不含 config_hash {}", name, hash);
        }
    }
    let metrics_path = temp.0.join(&names[0]);
    let sweep_path = temp.0.join(&names[1]);
    let bossung_path = temp.0.join(&names[2]);
    let png_path = temp.0.join(&names[3]);

    match write_text(
        &metrics_path,
        &metrics_csv(&metrics, &metrics.fidelity_level),
    ) {
        Ok(()) => {}
        Err(e) => panic!("PR3 验收失败：导出 metrics CSV 失败：{}", e),
    }
    match write_text(&sweep_path, &sweep_csv(&sweep)) {
        Ok(()) => {}
        Err(e) => panic!("PR3 验收失败：导出 sweep CSV 失败：{}", e),
    }
    match write_text(&bossung_path, &bossung_csv(&bossung)) {
        Ok(()) => {}
        Err(e) => panic!("PR3 验收失败：导出 Bossung CSV 失败：{}", e),
    }
    match write_heatmap_png(&png_path, &aerial) {
        Ok(()) => {}
        Err(e) => panic!("PR3 验收失败：导出热图 PNG 失败：{}", e),
    }

    let metrics_text = match fs::read_to_string(&metrics_path) {
        Ok(text) => text,
        Err(e) => panic!("PR3 验收失败：读回 metrics CSV 失败：{}", e),
    };
    for (row, value) in [metrics.cd_nm, metrics.nils, metrics.epe_nm, metrics.ler_3sigma_nm]
        .iter()
        .enumerate()
    {
        assert_csv_value(&metrics_text, row + 1, 1, *value, "metrics CSV");
    }
    let sweep_text = match fs::read_to_string(&sweep_path) {
        Ok(text) => text,
        Err(e) => panic!("PR3 验收失败：读回 sweep CSV 失败：{}", e),
    };
    for (index, cd) in sweep.cd_nm.iter().enumerate() {
        assert_csv_value(&sweep_text, index + 1, 1, sweep.axis_position(index), "sweep CSV 轴位置");
        assert_csv_value(&sweep_text, index + 1, 2, *cd, "sweep CSV CD");
    }
    let bossung_text = match fs::read_to_string(&bossung_path) {
        Ok(text) => text,
        Err(e) => panic!("PR3 验收失败：读回 Bossung CSV 失败：{}", e),
    };
    for (focus_index, focus) in bossung.defocus_nm.iter().enumerate() {
        assert_csv_value(&bossung_text, focus_index + 2, 0, *focus, "Bossung CSV 离焦");
        for (dose_index, cd) in bossung.cd_nm[focus_index].iter().enumerate() {
            assert_csv_value(
                &bossung_text,
                focus_index + 2,
                dose_index + 1,
                *cd,
                "Bossung CSV CD",
            );
        }
    }

    let png_file = match File::open(&png_path) {
        Ok(file) => file,
        Err(e) => panic!("PR3 验收失败：打开 PNG 失败：{}", e),
    };
    let decoder = png::Decoder::new(std::io::BufReader::new(png_file));
    let mut reader = match decoder.read_info() {
        Ok(reader) => reader,
        Err(e) => panic!("PR3 验收失败：PNG 解码头失败：{}", e),
    };
    let buffer_size = match reader.output_buffer_size() {
        Some(size) => size,
        None => panic!("PR3 验收失败：PNG 输出缓冲大小未知"),
    };
    let mut buffer = vec![0_u8; buffer_size];
    let info = match reader.next_frame(&mut buffer) {
        Ok(info) => info,
        Err(e) => panic!("PR3 验收失败：PNG 读取帧失败：{}", e),
    };
    if (info.width as i32, info.height as i32) != (aerial.width, aerial.height) {
        panic!(
            "PR3 验收失败：PNG 尺寸 {}x{} 与场快照 {}x{} 不一致",
            info.width, info.height, aerial.width, aerial.height
        );
    }
    let (expected_rgba, expected_width, expected_height) = match rgba_from_field(&aerial) {
        Ok(result) => result,
        Err(e) => panic!("PR3 验收失败：重建期望 RGBA 失败：{}", e),
    };
    if (expected_width as u32, expected_height as u32) != (info.width, info.height) {
        panic!("PR3 验收失败：RGBA 期望尺寸与 PNG 不一致");
    }
    if buffer[..info.buffer_size()] != expected_rgba[..] {
        panic!("PR3 验收失败：PNG 像素与界面热图 RGBA 不一致");
    }
    eprintln!(
        "{} 导出：config_hash={}；目录={}；文件={}；metrics/sweep/bossung CSV 逐值相等；PNG {}x{} 像素一致",
        LOOP_MARKER,
        hash,
        temp.0.display(),
        names.join(", "),
        info.width,
        info.height
    );
    let all_max = sweep_trace
        .max_cost()
        .max(cancel_trace.max_cost())
        .max(simulate_trace.max_cost())
        .max(pw_trace.max_cost());
    eprintln!(
        "{} DONE；UI 线程 poll 最大耗时={:?}（上限 < {:?}）；sweep 总耗时={:?}（上限 < {:?}）",
        LOOP_MARKER, all_max, POLL_LIMIT, sweep_trace.total, SWEEP_BUDGET
    );
}

/// PR5-06：真实 CLI 归档与内核/UI 解析的一致性。
/// 未设置 EUV_DLL_PATH 时直接跳过，避免无 DLL 的 cargo test 挂掉。
#[test]
fn timeline_replay_matches_cli_fixture() {
    let raw = match std::env::var_os("EUV_DLL_PATH") {
        Some(value) if !value.is_empty() => value,
        _ => {
            eprintln!("EUV_DLL_PATH 未设置，跳过 PR5-06 时间轴回放 fixture 验收");
            return;
        }
    };
    let fixture = include_str!("../../data/examples/cli_outputs/scenario_combined.json");
    let kernel = match EuvKernel::load(&PathBuf::from(raw)) {
        Ok(kernel) => kernel,
        Err(e) => panic!("PR5-06 验收失败：加载内核 DLL 失败：{}", e),
    };
    let session = match kernel.session() {
        Ok(session) => session,
        Err(e) => panic!("PR5-06 验收失败：创建会话失败：{}", e),
    };
    let live_json = match session.exec(r#"{"cmd":"scenario","fault":"combined"}"#) {
        Ok(json) => json,
        Err(e) => panic!("PR5-06 验收失败：执行 scenario 失败：{}", e),
    };
    let archived: Value = serde_json::from_str(fixture)
        .unwrap_or_else(|e| panic!("PR5-06 验收失败：CLI 归档不是合法 JSON：{}", e));
    let live: Value = serde_json::from_str(&live_json)
        .unwrap_or_else(|e| panic!("PR5-06 验收失败：内核结果不是合法 JSON：{}", e));
    for key in ["events", "samples", "timeline", "script"] {
        assert_eq!(
            archived["result"][key], live["result"][key],
            "PR5-06 验收失败：CLI 归档与内核结果的 {} 不一致",
            key
        );
    }

    let data = parse_scenario_json(&live_json)
        .unwrap_or_else(|e| panic!("PR5-06 验收失败：UI 解析内核结果失败：{}", e));
    assert_eq!(data.events.len(), 3, "combined 应有 3 个故障事件");
    let mut ids = data
        .events
        .iter()
        .map(|event| event.id.as_str())
        .collect::<Vec<_>>();
    ids.sort_unstable();
    assert_eq!(
        ids,
        vec!["contamination_spike", "source_drop", "stage_desync"],
        "事件 id 集合应为三个固定 tag"
    );
    let mut view = TimelineView::default();
    view.set_data(data);
    view.select_event(0);
    let expected = view.data.as_ref().unwrap().events[0].time;
    assert_eq!(
        view.current_time, expected,
        "点击事件 0 后 current_time 应等于该事件 time"
    );
    assert_eq!(view.selected_event, Some(0));
}

/// PR7-08：把一次真实 `euv_exec` 的 `device_view` 结果与 v2 CLI 归档逐字段比对。
/// 顶层 `notes` 由 CLI 包装层附加，不属于冻结 `result`，因此只比对 `ok` 与整个 `result`。
fn assert_device_view_matches_v2_fixture(live_json: &str, archived_json: &str, label: &str) {
    let live: Value = serde_json::from_str(live_json)
        .unwrap_or_else(|e| panic!("PR7-08 验收失败：{} 内核结果不是合法 JSON：{}", label, e));
    let archived: Value = serde_json::from_str(archived_json)
        .unwrap_or_else(|e| panic!("PR7-08 验收失败：{} CLI 归档不是合法 JSON：{}", label, e));
    assert_eq!(live["ok"], archived["ok"], "PR7-08 验收失败：{} 的 ok 不一致", label);

    let live_result = live["result"]
        .as_object()
        .unwrap_or_else(|| panic!("PR7-08 验收失败：{} 的 result 必须是对象", label));
    let archived_result = archived["result"]
        .as_object()
        .unwrap_or_else(|| panic!("PR7-08 验收失败：{} 归档的 result 必须是对象", label));

    // result 顶层字段逐项对齐，并确认没有缺失/新增字段。
    for key in [
        "status",
        "fidelity_level",
        "teaching_scale",
        "non_engineering_grade",
        "plane",
        "units",
        "time_tu",
        "seed",
        "fault",
        "components",
        "mapping",
        "rays",
        "hits",
        "metrics",
        "animation",
    ] {
        assert_eq!(
            live_result.get(key),
            archived_result.get(key),
            "PR7-08 验收失败：{} 的 result.{} 与 v2 归档不一致",
            label,
            key
        );
    }
    let mut live_keys: Vec<&str> = live_result.keys().map(String::as_str).collect();
    let mut archived_keys: Vec<&str> = archived_result.keys().map(String::as_str).collect();
    live_keys.sort_unstable();
    archived_keys.sort_unstable();
    assert_eq!(
        live_keys, archived_keys,
        "PR7-08 验收失败：{} 的 result 顶层字段集合与归档不一致",
        label
    );

    let live_components = live_result["components"]
        .as_array()
        .unwrap_or_else(|| panic!("PR7-08 验收失败：{} 的 components 必须是数组", label));
    let archived_components = archived_result["components"].as_array().unwrap();
    assert_eq!(live_components.len(), 10, "PR7-08 验收失败：组件数必须为 10");
    assert_eq!(live_components.len(), archived_components.len());
    fn component_ids(items: &[Value]) -> Vec<&str> {
        items
            .iter()
            .map(|item| item["id"].as_str().unwrap_or(""))
            .collect()
    }
    assert_eq!(component_ids(live_components), component_ids(archived_components));
    assert_eq!(component_ids(live_components), COMPONENT_IDS.to_vec());
    for (index, (component, archived_component)) in live_components
        .iter()
        .zip(archived_components.iter())
        .enumerate()
    {
        assert_eq!(
            component["points"], archived_component["points"],
            "PR7-08 验收失败：{} 的 components[{}].points 与归档不一致",
            label, index
        );
    }
    let collector = live_components
        .iter()
        .find(|component| component["id"].as_str() == Some("collector_mirror"))
        .unwrap_or_else(|| panic!("PR7-08 验收失败：{} 缺少 collector_mirror", label));
    assert_eq!(collector["points"].as_array().unwrap().len(), 15);

    let live_rays = live_result["rays"].as_array().unwrap();
    let archived_rays = archived_result["rays"].as_array().unwrap();
    assert_eq!(live_rays.len(), archived_rays.len());
    for (index, (ray, archived_ray)) in live_rays.iter().zip(archived_rays.iter()).enumerate() {
        assert_eq!(ray, archived_ray, "PR7-08 验收失败：{} 的 rays[{}] 不一致", label, index);
    }
    let center = live_rays
        .iter()
        .find(|ray| ray["id"].as_u64() == Some(10))
        .unwrap_or_else(|| panic!("PR7-08 验收失败：{} 缺少 ray #10 中心光线", label));
    let center_points = center["points"]
        .as_array()
        .unwrap_or_else(|| panic!("PR7-08 验收失败：中心光线的 points 必须是数组"));
    assert_eq!(center_points.len(), 8, "PR7-08 验收失败：中心光线应有 8 个点");

    // IF 只作为 waypoint：坐标来自 mapping，且写入中心光线 points[2]，不计入组件。
    let if_x = live_result["mapping"]["if_x_du"].as_f64().unwrap_or(f64::NAN);
    let if_z = live_result["mapping"]["if_z_du"].as_f64().unwrap_or(f64::NAN);
    assert_eq!((if_x, if_z), (-70.0, 0.0), "PR7-08 验收失败：IF 锚点应为 (-70,0)");
    assert_eq!(center_points[2][0].as_f64(), Some(if_x));
    assert_eq!(center_points[2][1].as_f64(), Some(if_z));

    assert_eq!(live_result["metrics"], archived_result["metrics"]);
    for key in [
        "droplet_z_du",
        "laser_phase",
        "laser_pulse_on",
        "stage_offset_x_du",
        "intensity_factor",
        "fault",
    ] {
        assert_eq!(
            live_result["animation"][key], archived_result["animation"][key],
            "PR7-08 验收失败：{} 的 animation.{} 不一致",
            label, key
        );
    }

    // UI 解析路径必须与 CLI 归档同源：同一份强类型数据逐字段相等。
    let live_data = parse_device_view_json(live_json)
        .unwrap_or_else(|e| panic!("PR7-08 验收失败：{} 的 UI 解析内核结果失败：{}", label, e));
    let archived_data = parse_device_view_json(archived_json)
        .unwrap_or_else(|e| panic!("PR7-08 验收失败：{} 的 UI 解析归档失败：{}", label, e));
    assert_eq!(live_data, archived_data, "PR7-08 验收失败：{} 的 UI 解析结果与归档不一致", label);
}

/// PR7-08：真实 DLL 调用 `euv_exec` 后与 v2 归档逐字段比对。
/// 未设置 EUV_DLL_PATH 时打印跳过并返回；`acceptance_pr3_full_loop` 仍保持硬前置，不受此影响。
#[test]
fn device_view_matches_cli_fixture() {
    let raw = match std::env::var_os("EUV_DLL_PATH") {
        Some(value) if !value.is_empty() => value,
        _ => {
            eprintln!("EUV_DLL_PATH 未设置，跳过 PR7-08 设备前视图 fixture 验收");
            return;
        }
    };
    let kernel = match EuvKernel::load(&PathBuf::from(raw)) {
        Ok(kernel) => kernel,
        Err(e) => panic!("PR7-08 验收失败：加载内核 DLL 失败：{}", e),
    };
    let session = match kernel.session() {
        Ok(session) => session,
        Err(e) => panic!("PR7-08 验收失败：创建会话失败：{}", e),
    };
    let live_json = match session.exec(
        r#"{"cmd":"device_view","config":{},"time_tu":0.0,"ray_count":21,"seed":1,"fault":"none"}"#,
    ) {
        Ok(json) => json,
        Err(e) => panic!("PR7-08 验收失败：执行 device_view 失败：{}", e),
    };
    assert_device_view_matches_v2_fixture(
        &live_json,
        DEVICE_VIEW_DEFAULT_FIXTURE,
        "device_view_default",
    );

    // 故障效果：source_drop 与同请求（time=1.25, seed=1）的 v2 归档同源，
    // 且强度因子与命中总强度都低于默认帧。
    let drop_json = match session.exec(
        r#"{"cmd":"device_view","config":{},"time_tu":1.25,"ray_count":21,"seed":1,"fault":"source_power_drop"}"#,
    ) {
        Ok(json) => json,
        Err(e) => panic!("PR7-08 验收失败：执行 source_power_drop 失败：{}", e),
    };
    assert_device_view_matches_v2_fixture(
        &drop_json,
        DEVICE_VIEW_SOURCE_DROP_FIXTURE,
        "device_view_source_drop",
    );

    let data = parse_device_view_json(&live_json)
        .unwrap_or_else(|e| panic!("PR7-08 验收失败：UI 解析内核结果失败：{}", e));
    let drop = parse_device_view_json(&drop_json)
        .unwrap_or_else(|e| panic!("PR7-08 验收失败：UI 解析故障结果失败：{}", e));
    assert_eq!(drop.animation.fault, "source_power_drop");
    assert!(drop.animation.intensity_factor < data.animation.intensity_factor);
    let total = |hits: &[crate::panels::DeviceHit]| -> f64 {
        hits.iter().map(|hit| hit.intensity).sum()
    };
    assert!(total(&drop.hits) < total(&data.hits), "PR7-08 验收失败：故障后命中总强度应下降");

    eprintln!("PR7-08 fixture 验收：10 组件 / 15 点收集镜 / 中心光线 8 点 / IF (-70,0) / metrics / animation 逐字段一致；故障强度下降");
}

/// PR7-08：v2 归档 → UI 解析 → 工作台指标 / 画布关键函数的端到端 fixture 测试。
/// 不依赖 DLL；展示值必须来自归档，而不是设计稿示意数字。
#[test]
fn workbench_v2_fixture_drives_displayed_values_and_canvas_geometry() {
    let archived: Value = serde_json::from_str(DEVICE_VIEW_DEFAULT_FIXTURE)
        .unwrap_or_else(|e| panic!("PR7-08 工作台 fixture 不是合法 JSON：{}", e));
    let result = &archived["result"];
    let data = parse_device_view_json(DEVICE_VIEW_DEFAULT_FIXTURE)
        .unwrap_or_else(|e| panic!("PR7-08 工作台 UI 解析归档失败：{}", e));

    // 右栏 2×2 指标卡：与归档字段逐项对应，并锁定用户可见格式。
    let snapshot = metric_snapshot(&data);
    let throughput = result["metrics"]["throughput"].as_f64().unwrap();
    let uniformity = result["metrics"]["uniformity"].as_f64().unwrap();
    let hit_count = result["metrics"]["hit_count"].as_u64().unwrap() as usize;
    let ray_count = result["metrics"]["ray_count"].as_u64().unwrap() as usize;
    let intensity = result["animation"]["intensity_factor"].as_f64().unwrap();
    let stage_offset = result["animation"]["stage_offset_x_du"].as_f64().unwrap();
    assert_eq!(data.metrics.throughput, throughput);
    assert_eq!(data.metrics.uniformity, uniformity);
    assert_eq!(data.metrics.hit_count, hit_count);
    assert_eq!(data.metrics.ray_count, ray_count);
    assert_eq!(snapshot.hit_rate, format!("{:.1}%", throughput * 100.0));
    assert_eq!(snapshot.hit_rate, "85.7%");
    assert_eq!(snapshot.ray_fraction, format!("{} / {} 条", hit_count, ray_count));
    assert_eq!(snapshot.ray_fraction, "18 / 21 条");
    assert_eq!(snapshot.hit_bar, throughput);
    assert_eq!(snapshot.uniformity, format!("{:.3}", uniformity));
    assert_eq!(snapshot.uniformity, "0.889");
    assert_eq!(snapshot.uniformity_bar, uniformity);
    assert_eq!(snapshot.intensity_factor, format!("{:.2}", intensity));
    assert_eq!(snapshot.intensity_factor, "1.00");
    assert_eq!(snapshot.stage_offset, format_signed_du(stage_offset));
    assert_eq!(snapshot.stage_offset, "+0.00 du");

    // 动画字段与光线去向也只从同一份 DeviceViewData 派生。
    let anim = animation_snapshot(&data);
    assert_eq!(anim.droplet_z, format!("{:.2} du", result["animation"]["droplet_z_du"].as_f64().unwrap()));
    assert_eq!(anim.droplet_z, "69.17 du");
    assert_eq!(anim.laser_phase, format!("{:.3}", result["animation"]["laser_phase"].as_f64().unwrap()));
    assert_eq!(anim.laser_phase, "0.009");
    assert_eq!(anim.laser_pulse, "开");
    assert_eq!(anim.fault, "无故障");
    let mut counts = (0_usize, 0_usize, 0_usize);
    for ray in result["rays"].as_array().unwrap() {
        match ray["terminated_reason"].as_str().unwrap_or("") {
            "wafer_hit" => counts.0 += 1,
            "mask_absorbed" => counts.1 += 1,
            "missed" => counts.2 += 1,
            _ => {}
        }
    }
    let totals = ray_totals(&data);
    assert_eq!((totals.wafer_hit, totals.mask_absorbed, totals.missed), counts);
    assert_eq!(totals.total, ray_count);

    // 画布中心光线 8 点逐点来自归档，points[2] 就是 IF waypoint。
    let wire_rays = result["rays"].as_array().unwrap();
    let wire_center = wire_rays
        .iter()
        .find(|ray| ray["id"].as_u64() == Some(10))
        .unwrap_or_else(|| panic!("PR7-08 工作台 fixture 缺少 ray #10"));
    let wire_points = wire_center["points"].as_array().unwrap();
    let center = data.rays.iter().find(|ray| ray.id == 10).unwrap();
    assert_eq!(center.points.len(), 8);
    assert_eq!(wire_points.len(), center.points.len());
    for (index, (point, wire)) in center.points.iter().zip(wire_points.iter()).enumerate() {
        assert_eq!(point.x, wire[0].as_f64().unwrap(), "中心光线 points[{}].x 不一致", index);
        assert_eq!(point.z, wire[1].as_f64().unwrap(), "中心光线 points[{}].z 不一致", index);
    }
    let if_point = if_position(&data);
    assert_eq!(if_point.x, result["mapping"]["if_x_du"].as_f64().unwrap());
    assert_eq!(if_point.z, result["mapping"]["if_z_du"].as_f64().unwrap());
    assert_eq!((if_point.x, if_point.z), (-70.0, 0.0));
    assert_eq!((center.points[2].x, center.points[2].z), (if_point.x, if_point.z));

    // 画布关键函数：标注 / 平移 / 28% 末端 / alpha 都吃内核实际值。
    assert_eq!(stage_offset_text(data.animation.stage_offset_x_du), "平台偏移 +0.00 du");
    let wafer = data.components.iter().find(|component| component.id == "wafer").unwrap();
    for point in &wafer.points {
        let shifted = offset_point(*point, data.animation.stage_offset_x_du);
        assert_eq!((shifted.x, shifted.z), (point.x, point.z));
    }
    let tail = tail_polyline(&center.points, RAY_TAIL_FRACTION);
    assert!(tail.len() >= 2);
    assert_eq!(
        (tail.last().unwrap().x, tail.last().unwrap().z),
        (center.points.last().unwrap().x, center.points.last().unwrap().z)
    );
    let alpha_full = ray_body_alpha(center.intensity, data.animation.intensity_factor);
    let alpha_half = ray_body_alpha(center.intensity, 0.5);
    assert!((alpha_half - alpha_full * 0.5).abs() < 1e-6, "亮度必须随内核 intensity_factor 线性缩放");

    // WorkbenchApp 消费同一份 DeviceViewData 后仍处于 Ready，指标不漂移。
    let mut app = WorkbenchApp::default();
    app.set_data(data);
    assert_eq!(app.state(), WorkbenchState::Ready);
    assert_eq!(metric_snapshot(app.device_data.as_ref().unwrap()), snapshot);
    eprintln!("PR7-08 工作台 fixture：85.7% / 0.889 / 1.00 / +0.00 du / 中心光线 8 点 / IF (-70,0) 全部与归档一致");
}
