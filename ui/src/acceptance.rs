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
use crate::panels::{
    parse_device_view_json, parse_metrics_json, parse_scenario_json, parse_sweep_result_json,
    scenario_matches, BossungData, MetricsData, ParamsPanel, Scenario, TimelineView,
};
use crate::render::{cd_from_profile, rgba_from_field};
use serde_json::Value;
use std::fs::{self, File};
use std::path::{Path, PathBuf};
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

const EXPECTED_DLL: &str = "E:/my-works/euvlab/build_manual/euv.dll";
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

/// PR6-08：真实 CLI 归档与内核 `device_view` 结果的关键字段一致。
/// 未设置 EUV_DLL_PATH 时打印跳过并返回；不要求 notes 逐字节一致。
#[test]
fn device_view_matches_cli_fixture() {
    let raw = match std::env::var_os("EUV_DLL_PATH") {
        Some(value) if !value.is_empty() => value,
        _ => {
            eprintln!("EUV_DLL_PATH 未设置，跳过 PR6-08 设备前视图 fixture 验收");
            return;
        }
    };
    const DEFAULT_FIXTURE: &str = include_str!("../../data/examples/cli_outputs/device_view_default.json");
    const SOURCE_DROP_FIXTURE: &str =
        include_str!("../../data/examples/cli_outputs/device_view_source_drop.json");
    let kernel = match EuvKernel::load(&PathBuf::from(raw)) {
        Ok(kernel) => kernel,
        Err(e) => panic!("PR6-08 验收失败：加载内核 DLL 失败：{}", e),
    };
    let session = match kernel.session() {
        Ok(session) => session,
        Err(e) => panic!("PR6-08 验收失败：创建会话失败：{}", e),
    };
    let live_json = match session.exec(
        r#"{"cmd":"device_view","config":{},"time_tu":0.0,"ray_count":21,"seed":1,"fault":"none"}"#,
    ) {
        Ok(json) => json,
        Err(e) => panic!("PR6-08 验收失败：执行 device_view 失败：{}", e),
    };
    let archived: Value = serde_json::from_str(DEFAULT_FIXTURE)
        .unwrap_or_else(|e| panic!("PR6-08 验收失败：CLI 归档不是合法 JSON：{}", e));
    let live: Value = serde_json::from_str(&live_json)
        .unwrap_or_else(|e| panic!("PR6-08 验收失败：内核结果不是合法 JSON：{}", e));
    let archived_result = &archived["result"];
    let live_result = &live["result"];

    let ids = |value: &Value| -> Vec<String> {
        value["components"]
            .as_array()
            .expect("components 必须是数组")
            .iter()
            .map(|component| component["id"].as_str().unwrap_or("").to_string())
            .collect()
    };
    assert_eq!(live["ok"], archived["ok"], "PR6-08 验收失败：ok 不一致");
    assert_eq!(ids(live_result), ids(archived_result), "PR6-08 验收失败：组件集合不一致");
    assert_eq!(live_result["components"].as_array().unwrap().len(), 10);
    assert_eq!(
        live_result["rays"].as_array().unwrap().len(),
        archived_result["rays"].as_array().unwrap().len(),
        "PR6-08 验收失败：光线数量不一致"
    );
    assert_eq!(live_result["metrics"], archived_result["metrics"], "PR6-08 验收失败：metrics 不一致");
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
            "PR6-08 验收失败：animation.{} 不一致",
            key
        );
    }

    let data = parse_device_view_json(&live_json)
        .unwrap_or_else(|e| panic!("PR6-08 验收失败：UI 解析内核结果失败：{}", e));
    assert_eq!(data.components.len(), 10);
    assert_eq!(data.rays.len(), 21);
    assert_eq!(data.metrics.ray_count, 21);

    // 故障效果：source_power_drop 的 animation.fault / 强度因子 / 命中总强度均下降，
    // 且与同请求（time=1.25, seed=1）的 CLI 归档一致。
    let drop_json = match session.exec(
        r#"{"cmd":"device_view","config":{},"time_tu":1.25,"ray_count":21,"seed":1,"fault":"source_power_drop"}"#,
    ) {
        Ok(json) => json,
        Err(e) => panic!("PR6-08 验收失败：执行 source_power_drop 失败：{}", e),
    };
    let drop_archived: Value = serde_json::from_str(SOURCE_DROP_FIXTURE)
        .unwrap_or_else(|e| panic!("PR6-08 验收失败：故障 CLI 归档不是合法 JSON：{}", e));
    let drop_live: Value = serde_json::from_str(&drop_json)
        .unwrap_or_else(|e| panic!("PR6-08 验收失败：故障内核结果不是合法 JSON：{}", e));
    assert_eq!(
        drop_live["result"]["animation"],
        drop_archived["result"]["animation"],
        "PR6-08 验收失败：source_power_drop 动画字段与归档不一致"
    );
    assert_eq!(
        drop_live["result"]["metrics"],
        drop_archived["result"]["metrics"],
        "PR6-08 验收失败：source_power_drop 指标与归档不一致"
    );
    let drop = parse_device_view_json(&drop_json)
        .unwrap_or_else(|e| panic!("PR6-08 验收失败：UI 解析故障结果失败：{}", e));
    assert_eq!(drop.animation.fault, "source_power_drop");
    assert!(drop.animation.intensity_factor < data.animation.intensity_factor);
    let total = |hits: &[crate::panels::DeviceHit]| -> f64 {
        hits.iter().map(|hit| hit.intensity).sum()
    };
    assert!(total(&drop.hits) < total(&data.hits), "故障后命中总强度应下降");

    eprintln!("PR6-08 fixture 验收：10 组件 / 21 光线 / metrics 与 animation 关键字段一致；故障强度下降");
}
