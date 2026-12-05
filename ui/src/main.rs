//! EUV Lab: Rust / eframe 入口。
//!
//! PR0-08 的 DLL 路径解析与错误展示保持不变；PR3-03 在此接入后台任务队列：
//! UI 线程只提交作业、轮询事件、取消，实际 kernel.exec 在 worker 线程执行。
//! PR3-04 接入参数面板：提交 simulate / process-window 前统一校验并克隆请求字符串，
//! 避免同时可变借用 params 与 task_queue。PR3-05 接入 aerial 热图：每帧读取队列中的
//! 可选场快照，由 HeatmapView 自行判断是否需要重建纹理。PR3-06 接入胶轮廓与 CD。
//! PR3-07 接入 Bossung 面板：解析 process-window 结果并支持点击回写参数。
//! PR3-08 接入指标卡片：simulate 终态事件解析四项指标，固定展示教学级提示。

mod app;
mod export;
mod ffi;
mod panels;
mod render;
mod theme;
mod workbench;

#[cfg(test)]
mod acceptance;

use app::{JobKind, JobRequest, TaskQueue, WorkerEvent};
use eframe::egui;
use panels::{
    device_view_request_json, parse_device_view_json, parse_fit_compare_json, parse_metrics_json,
    parse_result_json, parse_scenario_json, parse_sweep_result_json, scenario_matches,
    BossungData, BossungView, DeviceViewAction, DeviceViewControls, DeviceViewPanel, FitCompareData,
    FitCompareView, MetricsData, MetricsView, ParamsPanel, ScenarioPanel, SweepResult, SweepSpec,
    TimelineView,
};
use ffi::EuvKernel;
use render::{HeatmapView, ProfileView};
use std::cell::RefCell;
use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::rc::Rc;
use std::sync::Arc;

/// PR7-05：保留原入口名，内部扩展为三字族注册并统一应用设计令牌样式。
/// 只读取系统字体文件，不打包第三方字体，也不上传任何客户数据。
fn install_chinese_font(ctx: &egui::Context) {
    theme::install_fonts(ctx);
    theme::apply_style(ctx);
}

fn main() -> eframe::Result<()> {
    let dll_path = resolve_dll_path();

    // 保留 Arc<EuvKernel>：worker 线程与 UI 的 cancel() 共享同一内核实例。
    // 加载失败时 kernel 为 None，TaskQueue 也为 None，UI 禁用按钮并显示原因。
    let (kernel_status, kernel): (Result<String, String>, Option<Arc<EuvKernel>>) =
        match EuvKernel::load(&dll_path) {
            Ok(kernel) => {
                let status = match kernel.kernel_version() {
                    Ok(version) => Ok(version),
                    Err(e) => Err(e),
                };
                (status, Some(Arc::new(kernel)))
            }
            Err(e) => (Err(e), None),
        };

    let task_queue = kernel.map(TaskQueue::new);

    // PR7-05：首屏即工作台；旧长列表仅可由调试开关显式开启。
    let show_legacy = std::env::var("EUVLAB_SHOW_LEGACY")
        .map(|value| value == "1")
        .unwrap_or(false);
    let mut workbench = workbench::WorkbenchApp::default();
    workbench.set_kernel_status(&kernel_status);

    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_title("EUV 光路工作台 · 教学级 L0")
            .with_inner_size([1920.0, 1080.0]),
        ..Default::default()
    };

    eframe::run_native(
        "EUV Lab",
        options,
        Box::new(move |cc| {
            install_chinese_font(&cc.egui_ctx);
            Ok(Box::new(EuvLabApp {
                dll_path,
                kernel_status,
                show_legacy,
                workbench,
                task_queue,
                next_job_id: 1,
                submit_error: None,
                params: ParamsPanel::new(),
                heatmap: HeatmapView::default(),
                profile: ProfileView::default(),
                bossung: None,
                bossung_view: BossungView::default(),
                bossung_error: None,
                bossung_writeback: None,
                process_window_jobs: HashSet::new(),
                metrics: None,
                metrics_view: MetricsView::default(),
                metrics_error: None,
                simulate_jobs: HashSet::new(),
                scenarios: ScenarioPanel::new(),
                sweep: None,
                sweep_jobs: HashSet::new(),
                sweep_ranges: HashMap::new(),
                export_dir: "exports".to_string(),
                export_status: None,
                fit_compare: None,
                fit_compare_csv: String::new(),
                fit_compare_error: None,
                fit_compare_view: FitCompareView::default(),
                fit_jobs: HashSet::new(),
                timeline: TimelineView::default(),
                scenario_jobs: HashSet::new(),
                device_view: DeviceViewPanel::default(),
                device_view_jobs: HashSet::new(),
            }))
        }),
    )
}

struct EuvLabApp {
    dll_path: PathBuf,
    kernel_status: Result<String, String>,
    /// 调试开关：默认 false，首屏必须是工作台。
    show_legacy: bool,
    /// PR7-05 工作台外壳；作业提交仍复用本文件的 submit_device_view_job。
    workbench: workbench::WorkbenchApp,
    task_queue: Option<TaskQueue>,
    next_job_id: u64,
    submit_error: Option<String>,
    params: ParamsPanel,
    heatmap: HeatmapView,
    profile: ProfileView,
    bossung: Option<BossungData>,
    bossung_view: BossungView,
    bossung_error: Option<String>,
    bossung_writeback: Option<Result<String, String>>,
    // 只把 process-window 作业的终态事件用于 Bossung 状态更新。
    process_window_jobs: HashSet<u64>,
    // 只把 simulate 作业的终态事件用于指标卡片状态更新。
    metrics: Option<MetricsData>,
    metrics_view: MetricsView,
    metrics_error: Option<String>,
    simulate_jobs: HashSet<u64>,
    // PR3-09：内置引导场景与 sweep 结果状态。
    scenarios: ScenarioPanel,
    sweep: Option<SweepResult>,
    sweep_jobs: HashSet<u64>,
    // PR3-10：记录每次 sweep 作业请求中的真实轴端点，供 CSV 还原 axis_position。
    sweep_ranges: HashMap<u64, (f64, f64)>,
    export_dir: String,
    export_status: Option<Result<String, String>>,
    // PR4-02：实测 vs 预测；fit_jobs 只跟踪本面板提交的作业终态。
    fit_compare: Option<FitCompareData>,
    fit_compare_csv: String,
    fit_compare_error: Option<String>,
    fit_compare_view: FitCompareView,
    fit_jobs: HashSet<u64>,
    // PR5-06：时间轴回放面板与它提交的 scenario 作业 id。
    timeline: TimelineView,
    scenario_jobs: HashSet<u64>,
    // PR6-08：设备 XZ 前视图面板与它提交的 device_view 作业 id。
    device_view: DeviceViewPanel,
    device_view_jobs: HashSet<u64>,
}

impl eframe::App for EuvLabApp {
    fn update(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        // 每帧排空 worker 事件；用带延迟的重绘避免空闲时 CPU 空转，
        // 同时保证后台事件在约 50 ms 内反映到界面。
        let events = match self.task_queue.as_mut() {
            Some(queue) => queue.poll(),
            None => Vec::new(),
        };
        // Completed 事件携带的 json 就是该作业写入 TaskQueue 的最近结果快照。
        // 先消费事件再取场引用，避免同时持有队列的可变借用与不可变引用。
        for event in events {
            match event {
                WorkerEvent::Completed { id, json } if self.process_window_jobs.remove(&id) => {
                    match parse_result_json(&json) {
                        Ok(data) => {
                            self.bossung = Some(data);
                            self.bossung_error = None;
                        }
                        // 解析失败保留旧数据与其余状态，只显示错误。
                        Err(e) => {
                            self.bossung_error = Some(format!("Bossung 结果解析失败：{}", e));
                        }
                    }
                }
                WorkerEvent::Failed { id, error } if self.process_window_jobs.remove(&id) => {
                    self.bossung = None;
                    self.bossung_error = Some(format!("process-window 作业失败：{}", error));
                    self.bossung_writeback = None;
                }
                WorkerEvent::Cancelled(id) if self.process_window_jobs.remove(&id) => {
                    self.bossung = None;
                    self.bossung_error =
                        Some("process-window 已取消，Bossung 数据已清空。".to_string());
                    self.bossung_writeback = None;
                }
                // PR3-08：simulate 的成功结果替换指标卡片；解析失败保留旧数据并显示错误。
                WorkerEvent::Completed { id, json } if self.simulate_jobs.remove(&id) => {
                    match parse_metrics_json(&json) {
                        Ok(data) => {
                            self.metrics = Some(data);
                            self.metrics_error = None;
                        }
                        Err(e) => {
                            self.metrics_error = Some(format!("指标结果解析失败：{}", e));
                        }
                    }
                }
                WorkerEvent::Failed { id, error } if self.simulate_jobs.remove(&id) => {
                    self.metrics = None;
                    self.metrics_error = Some(format!("simulate 作业失败：{}", error));
                }
                WorkerEvent::Cancelled(id) if self.simulate_jobs.remove(&id) => {
                    self.metrics = None;
                    self.metrics_error = Some("simulate 已取消，指标数据已清空。".to_string());
                }
                // PR3-09：sweep 作业终态只更新扫描复现数据；失败/取消清空。
                WorkerEvent::Completed { id, json } if self.sweep_jobs.remove(&id) => {
                    match parse_sweep_result_json(&json) {
                        Ok(mut data) => {
                            // 用提交时的真实请求端点覆盖内核 envelope 缺省值。
                            if let Some((from, to)) = self.sweep_ranges.remove(&id) {
                                data.from = from;
                                data.to = to;
                            }
                            self.sweep = Some(data);
                        }
                        Err(e) => {
                            self.sweep = None;
                            self.sweep_ranges.remove(&id);
                            self.submit_error = Some(format!("扫描结果解析失败：{}", e));
                        }
                    }
                }
                WorkerEvent::Failed { id, error } if self.sweep_jobs.remove(&id) => {
                    self.sweep = None;
                    self.sweep_ranges.remove(&id);
                    self.submit_error = Some(format!("sweep 作业失败：{}", error));
                }
                WorkerEvent::Cancelled(id) if self.sweep_jobs.remove(&id) => {
                    self.sweep = None;
                    self.sweep_ranges.remove(&id);
                    self.submit_error = Some("sweep 已取消，扫描数据已清空。".to_string());
                }
                // PR4-02：fit_compare 终态只更新实测 vs 预测面板；失败/取消清空。
                WorkerEvent::Completed { id, json } if self.fit_jobs.remove(&id) => {
                    match parse_fit_compare_json(&json) {
                        Ok(data) => {
                            self.fit_compare = Some(data);
                            self.fit_compare_error = None;
                        }
                        Err(e) => {
                            self.fit_compare = None;
                            self.fit_compare_error =
                                Some(format!("fit_compare 结果解析失败：{}", e));
                        }
                    }
                }
                WorkerEvent::Failed { id, error } if self.fit_jobs.remove(&id) => {
                    self.fit_compare = None;
                    self.fit_compare_error = Some(format!("fit_compare 作业失败：{}", error));
                }
                WorkerEvent::Cancelled(id) if self.fit_jobs.remove(&id) => {
                    self.fit_compare = None;
                    self.fit_compare_error =
                        Some("fit_compare 已取消，对比数据已清空。".to_string());
                }
                // PR5-06：scenario 的终态只更新时间轴回放面板，不取场快照。
                WorkerEvent::Completed { id, json } if self.scenario_jobs.remove(&id) => {
                    match parse_scenario_json(&json) {
                        Ok(data) => self.timeline.set_data(data),
                        Err(e) => {
                            self.timeline.load_error =
                                Some(format!("回放结果解析失败：{}", e));
                        }
                    }
                }
                WorkerEvent::Failed { id, error } if self.scenario_jobs.remove(&id) => {
                    self.timeline.load_error =
                        Some(format!("scenario 回放作业失败：{}", error));
                }
                WorkerEvent::Cancelled(id) if self.scenario_jobs.remove(&id) => {
                    self.timeline.load_error =
                        Some("scenario 回放已取消。".to_string());
                }
                // PR6-08/PR7-05：device_view 终态同时更新旧面板与工作台；无场快照。
                // 播放中完成后按固定步长提交下一帧；暂停时不进入 take_next。
                WorkerEvent::Completed { id, json } if self.device_view_jobs.remove(&id) => {
                    match parse_device_view_json(&json) {
                        Ok(data) => {
                            self.device_view.set_data(data.clone());
                            self.workbench.set_data(data);
                        }
                        Err(e) => {
                            let message = format!("设备视图结果解析失败：{}", e);
                            self.device_view.set_error(message.clone());
                            self.workbench.set_error(message);
                        }
                    }
                    // 工作台优先；旧面板播放路径保留，避免破坏既有 device_view 作业语义。
                    let workbench_waiting = self.workbench.playback.waiting;
                    let next = self
                        .workbench
                        .take_next_playback()
                        .or_else(|| {
                            if self.workbench.playback.playing {
                                None
                            } else {
                                self.device_view.take_next_playback()
                            }
                        });
                    if let Some(next) = next {
                        let from_workbench = workbench_waiting;
                        let config = self.workbench.config_value();
                        match submit_device_view_job(
                            &mut self.task_queue,
                            &mut self.next_job_id,
                            &mut self.submit_error,
                            &mut self.device_view_jobs,
                            &next,
                            Some(&config),
                        ) {
                            Ok(()) => {
                                if from_workbench {
                                    self.workbench.mark_submitted();
                                } else {
                                    self.device_view.note_submitted();
                                }
                            }
                            Err(e) => {
                                let message = format!("播放提交失败：{}", e);
                                self.device_view.set_error(message.clone());
                                self.workbench.set_error(message);
                            }
                        }
                    }
                }
                WorkerEvent::Failed { id, error } if self.device_view_jobs.remove(&id) => {
                    self.device_view.pause();
                    self.device_view.set_error(format!("device_view 作业失败：{}", error.clone()));
                    self.workbench.set_error(format!("device_view 作业失败：{}", error));
                }
                WorkerEvent::Cancelled(id) if self.device_view_jobs.remove(&id) => {
                    self.device_view.pause();
                    self.device_view
                        .set_error("device_view 已取消，设备视图数据已清空。".to_string());
                    self.workbench.set_error("device_view 已取消。".to_string());
                }
                _ => {}
            }
        }

        // PR7-05：首屏直接渲染工作台外壳。旧长列表保留在 show_legacy 分支里。
        if !self.show_legacy {
            // PR7-07：只有播放/作业在途需要轮询；静态时停重绘，150ms 淡入由右栏按需请求。
            if self.workbench.needs_continuous_repaint() {
                ctx.request_repaint_after(std::time::Duration::from_millis(50));
            }
            let action = self.workbench.ui(ctx);
            if action.any() {
                let controls = self.workbench.controls.clone();
                let config = self.workbench.config_value();
                match submit_device_view_job(
                    &mut self.task_queue,
                    &mut self.next_job_id,
                    &mut self.submit_error,
                    &mut self.device_view_jobs,
                    &controls,
                    Some(&config),
                ) {
                    Ok(()) => {
                        self.workbench.mark_submitted();
                        self.device_view.clear_error();
                    }
                    Err(e) => {
                        let message = format!("提交 device_view 失败：{}", e);
                        self.workbench.set_error(message.clone());
                        self.device_view.set_error(message);
                    }
                }
            }
            return;
        }

        // field() 只返回引用；这里克隆一份供本帧 UI 使用，避免与队列可变借用冲突。
        let field_snapshot = self
            .task_queue
            .as_ref()
            .and_then(|queue| queue.field())
            .cloned();
        // PR3-06：胶轮廓 / aerial 行快照与内核报告 CD，全部来自同一作业结果。
        let resist_snapshot = self
            .task_queue
            .as_ref()
            .and_then(|queue| queue.resist_field())
            .cloned();
        let aerial_row_snapshot = self
            .task_queue
            .as_ref()
            .and_then(|queue| queue.aerial_row_field())
            .cloned();
        // PR4-02：fit_compare 的共享剂量轴场快照；先 clone 再进 UI 闭包，避开借用冲突。
        let fit_field_snapshot = self
            .task_queue
            .as_ref()
            .and_then(|queue| queue.fit_field())
            .cloned();
        let reported_cd_nm = self
            .task_queue
            .as_ref()
            .and_then(|queue| queue.last_result())
            .and_then(|json| {
                let document: serde_json::Value = serde_json::from_str(json).ok()?;
                document["result"]["metrics"]["cd_nm"].as_f64()
            });
        let threshold = self.params.value("resist.develop.threshold").unwrap_or(0.7);
        // PR3-09：只为当前选中场景计算复现结论；尚无对应结果时传 None，面板显示"尚未运行"。
        let verification = match self.scenarios.selected_scenario() {
            Some(scenario) => {
                let metrics = if scenario.command == "simulate" {
                    self.metrics.as_ref()
                } else {
                    None
                };
                let sweep = if scenario.command == "sweep" {
                    self.sweep.as_ref()
                } else {
                    None
                };
                let bossung = if scenario.command == "process_window" {
                    self.bossung.as_ref()
                } else {
                    None
                };
                if metrics.is_none() && sweep.is_none() && bossung.is_none() {
                    None
                } else {
                    Some(scenario_matches(scenario, metrics, sweep, bossung))
                }
            }
            None => None,
        };
        ctx.request_repaint_after(std::time::Duration::from_millis(50));

        egui::CentralPanel::default().show(ctx, |ui| {
            // 面板较多，整体放入可滚动区域，避免下方内容超出窗口后看不到。
            // 按住 Ctrl 时停用页面滚动，让设备视图画布可用 Ctrl+滚轮缩放。
            let page_scroll_enabled = !ui.input(|input| input.modifiers.ctrl);
            egui::ScrollArea::vertical()
                .auto_shrink([false, false])
                .enable_scrolling(page_scroll_enabled)
                .show(ui, |ui| {
            ui.heading("EUV Lab — 后台任务队列 (PR3-03)");
            ui.separator();

            ui.label(format!("内核 DLL：{}", self.dll_path.display()));
            match &self.kernel_status {
                Ok(version) => {
                    ui.colored_label(
                        egui::Color32::from_rgb(40, 150, 70),
                        format!("内核版本：{}", version),
                    );
                }
                Err(err) => {
                    ui.colored_label(
                        egui::Color32::from_rgb(200, 60, 60),
                        format!("内核加载失败：{}", err),
                    );
                    ui.label("请设置环境变量 EUV_DLL_PATH 指向 euv.dll，或将 DLL 放到上述路径。");
                }
            }

            ui.separator();
            {
                // PR3-09：场景面板在参数面板之前展开，新用户无需改代码即可一键运行。
                // 两个回调共用 Rc<RefCell<_>> 暂存提示与参数借用，避免同时持有同一可变借用。
                let scenario_message = Rc::new(RefCell::new(None::<String>));
                let apply_message = Rc::clone(&scenario_message);
                let run_message = Rc::clone(&scenario_message);
                {
                    let params_cell = Rc::new(RefCell::new(&mut self.params));
                    let apply_params = Rc::clone(&params_cell);
                    let run_params = Rc::clone(&params_cell);
                    let panel = &mut self.scenarios;
                    let task_queue = &mut self.task_queue;
                    let next_job_id = &mut self.next_job_id;
                    let submit_error = &mut self.submit_error;
                    let simulate_jobs = &mut self.simulate_jobs;
                    let sweep_jobs = &mut self.sweep_jobs;
                    let sweep_ranges = &mut self.sweep_ranges;
                    let process_window_jobs = &mut self.process_window_jobs;

                    ui.collapsing("引导场景（PR3-09）", |ui| {
                        panel.ui(
                            ui,
                            &mut |scenario| {
                                let mut guard = apply_params.borrow_mut();
                                let params = &mut **guard;
                                let message = match params
                                    .import_config_json(&scenario.config.to_string())
                                {
                                    Ok(()) => {
                                        format!("已应用场景「{}」的参数。", scenario.title)
                                    }
                                    Err(error) => format!("应用参数失败：{}", error),
                                };
                                *apply_message.borrow_mut() = Some(message);
                            },
                            &mut |scenario| {
                                let mut guard = run_params.borrow_mut();
                                let params = &mut **guard;
                                let message = if task_queue.is_none() {
                                    "内核 DLL 加载失败，无法运行场景。".to_string()
                                } else {
                                    // 一键运行先导入场景配置，保证未手动点"应用参数"也能复现。
                                    match params.import_config_json(&scenario.config.to_string()) {
                                        Err(error) => format!("场景参数导入失败：{}", error),
                                        Ok(()) => match scenario.command.as_str() {
                                            "simulate" => submit_scenario_job(
                                                task_queue,
                                                next_job_id,
                                                submit_error,
                                                simulate_jobs,
                                                JobKind::Simulate,
                                                params.simulate_request_json(),
                                                "已提交 simulate 场景",
                                            ),
                                            "sweep" => match scenario.sweep.as_ref() {
                                                Some(spec) => submit_sweep_scenario_job(
                                                    task_queue,
                                                    next_job_id,
                                                    submit_error,
                                                    sweep_jobs,
                                                    sweep_ranges,
                                                    spec,
                                                    sweep_request_json(params, spec),
                                                ),
                                                None => "场景缺少 sweep 参数，未提交。".to_string(),
                                            },
                                            "process_window" => submit_scenario_job(
                                                task_queue,
                                                next_job_id,
                                                submit_error,
                                                process_window_jobs,
                                                JobKind::ProcessWindow,
                                                process_window_request_json(params),
                                                "已提交 process-window 场景",
                                            ),
                                            other => {
                                                format!("未知场景命令：{}，未提交。", other)
                                            }
                                        },
                                    }
                                };
                                *run_message.borrow_mut() = Some(message);
                            },
                            verification,
                        );
                    });
                }
                let message = scenario_message.borrow_mut().take();
                if let Some(message) = message {
                    self.scenarios.set_message(Some(message));
                }
            }

            ui.separator();
            ui.collapsing("参数面板（PR3-04）", |ui| {
                self.params.ui(ui);
            });

            ui.separator();
            ui.heading("任务");
            match self.task_queue.as_mut() {
                Some(queue) => {
                    if ui.button("运行 version").clicked() {
                        let job = JobRequest {
                            id: self.next_job_id,
                            kind: JobKind::Simulate,
                            json: "{\"cmd\":\"version\"}".to_string(),
                        };
                        self.next_job_id = self.next_job_id.wrapping_add(1);
                        match queue.submit(job) {
                            Ok(()) => self.submit_error = None,
                            Err(e) => self.submit_error = Some(e),
                        }
                    }
                    if ui.button("运行 simulate").clicked() {
                        match self.params.validate() {
                            Err(errors) => {
                                self.submit_error = Some(format!(
                                    "参数校验失败，未提交：{}",
                                    errors.join("；")
                                ));
                            }
                            Ok(()) => {
                                // 先克隆请求字符串，避免同时可变借用 params 与 task_queue。
                                match self.params.simulate_request_json() {
                                    Ok(json) => {
                                        let id = self.next_job_id;
                                        self.next_job_id = self.next_job_id.wrapping_add(1);
                                        let job = JobRequest {
                                            id,
                                            kind: JobKind::Simulate,
                                            json,
                                        };
                                        // 只有提交成功才登记 id；终态事件按 id 更新指标卡片。
                                        match queue.submit(job) {
                                            Ok(()) => {
                                                self.submit_error = None;
                                                self.simulate_jobs.insert(id);
                                                self.metrics_error = None;
                                            }
                                            Err(e) => self.submit_error = Some(e),
                                        }
                                    }
                                    Err(e) => self.submit_error = Some(e),
                                }
                            }
                        }
                    }
                    if ui.button("运行 process-window").clicked() {
                        match process_window_request_json(&self.params) {
                            Ok(json) => {
                                let id = self.next_job_id;
                                self.next_job_id = self.next_job_id.wrapping_add(1);
                                self.process_window_jobs.insert(id);
                                let job = JobRequest {
                                    id,
                                    kind: JobKind::ProcessWindow,
                                    json,
                                };
                                match queue.submit(job) {
                                    Ok(()) => {
                                        self.submit_error = None;
                                        self.bossung_error = None;
                                    }
                                    Err(e) => {
                                        self.process_window_jobs.remove(&id);
                                        self.submit_error = Some(e);
                                    }
                                }
                            }
                            Err(e) => self.submit_error = Some(e),
                        }
                    }
                    if ui.button("取消").clicked() {
                        queue.cancel();
                        self.submit_error = None;
                    }
                    ui.label(format!("任务状态：{}", queue.status()));
                    match queue.last_result() {
                        Some(json) => {
                            ui.label(format!("最近结果：{}", json));
                        }
                        None => {
                            ui.label("最近结果：（无）");
                        }
                    }
                }
                None => {
                    ui.add_enabled(false, egui::Button::new("运行 version"));
                    ui.add_enabled(false, egui::Button::new("运行 simulate"));
                    ui.add_enabled(false, egui::Button::new("运行 process-window"));
                    ui.add_enabled(false, egui::Button::new("取消"));
                    ui.label("任务队列不可用：内核 DLL 加载失败，按钮已禁用。");
                }
            }

            ui.separator();
            ui.collapsing("Aerial 热图（PR3-05）", |ui| {
                self.heatmap.ui(ctx, ui, field_snapshot.as_ref());
            });

            ui.separator();
            ui.collapsing("胶轮廓与 CD（PR3-06）", |ui| {
                self.profile.ui(
                    ui,
                    resist_snapshot.as_ref(),
                    aerial_row_snapshot.as_ref(),
                    threshold,
                    reported_cd_nm,
                );
            });

            ui.separator();
            {
                let bossung = self.bossung.as_ref();
                let bossung_view = &mut self.bossung_view;
                let params = &mut self.params;
                let bossung_error = &self.bossung_error;
                let writeback = &mut self.bossung_writeback;
                ui.collapsing("Bossung 工艺窗口", |ui| {
                    if let Some(err) = bossung_error {
                        ui.colored_label(egui::Color32::from_rgb(200, 60, 60), err);
                    }
                    bossung_view.ui(ui, bossung, &mut |dose, focus| {
                        *writeback = Some(
                            params
                                .set_value("source.dose", dose)
                                .and_then(|_| params.set_value("optics.defocus", focus))
                                .map(|_| {
                                    format!("已回写 dose={:.4} / defocus={:.4}", dose, focus)
                                })
                                .map_err(|e| format!("回写参数失败：{}", e)),
                        );
                    });
                    match &*writeback {
                        Some(Ok(message)) => {
                            ui.colored_label(egui::Color32::from_rgb(40, 150, 70), message);
                        }
                        Some(Err(message)) => {
                            ui.colored_label(egui::Color32::from_rgb(200, 60, 60), message);
                        }
                        None => {}
                    }
                });
            }

            ui.separator();
            {
                // PR4-02：分字段借用，TextEdit 的可变借用不与队列提交/面板绘制冲突。
                let task_queue = &mut self.task_queue;
                let next_job_id = &mut self.next_job_id;
                let submit_error = &mut self.submit_error;
                let fit_jobs = &mut self.fit_jobs;
                let csv_text = &mut self.fit_compare_csv;
                let fit_error = &mut self.fit_compare_error;
                let params = &self.params;
                let data = self.fit_compare.as_ref();
                let view = &mut self.fit_compare_view;
                let fit_field = fit_field_snapshot.as_ref();
                ui.collapsing("实测 vs 预测（PR4-02）", |ui| {
                    if let Some(err) = fit_error.as_ref() {
                        ui.colored_label(egui::Color32::from_rgb(200, 60, 60), err);
                    }
                    ui.label("粘贴 PR4-01 量测 CSV（教学级 L0；source 写 synthetic_test 表示合成数据）：");
                    let text_width = ui.available_width().max(320.0);
                    ui.add_sized(
                        [text_width, 120.0],
                        egui::TextEdit::multiline(csv_text)
                            .desired_rows(6)
                            .hint_text(
                                "dose_mJ_cm2,defocus_nm,cd_nm,cd_sigma_nm,sample_count,source\n...",
                            ),
                    );
                    let enabled = task_queue.is_some();
                    if ui.add_enabled(enabled, egui::Button::new("提交对比")).clicked() {
                        match fit_compare_request_json(params, csv_text.as_str()) {
                            Ok(json) => {
                                let id = *next_job_id;
                                *next_job_id = next_job_id.wrapping_add(1);
                                let job = JobRequest {
                                    id,
                                    kind: JobKind::FitCompare,
                                    json,
                                };
                                let queue = match task_queue.as_mut() {
                                    Some(queue) => queue,
                                    None => {
                                        *fit_error =
                                            Some("内核 DLL 加载失败，无法提交对比。".to_string());
                                        return;
                                    }
                                };
                                match queue.submit(job) {
                                    Ok(()) => {
                                        fit_jobs.insert(id);
                                        *fit_error = None;
                                        *submit_error = None;
                                    }
                                    Err(e) => {
                                        *fit_error = Some(format!("提交 fit_compare 失败：{}", e));
                                        *submit_error = Some(e);
                                    }
                                }
                            }
                            Err(e) => {
                                *fit_error = Some(format!("构造 fit_compare 请求失败：{}", e));
                            }
                        }
                    }
                    view.ui(ui, data, fit_field);
                });
            }

            ui.separator();
            {
                // PR5-06：与 fit_compare 面板相同，先拆开不相交字段再进闭包。
                let timeline = &mut self.timeline;
                let task_queue = &mut self.task_queue;
                let next_job_id = &mut self.next_job_id;
                let scenario_jobs = &mut self.scenario_jobs;
                let submit_error = &mut self.submit_error;
                let mut submit = |json: &str| -> Result<(), String> {
                    let id = *next_job_id;
                    *next_job_id = next_job_id.wrapping_add(1);
                    let queue = match task_queue.as_mut() {
                        Some(queue) => queue,
                        None => return Err("内核 DLL 加载失败，无法提交回放。".to_string()),
                    };
                    let job = JobRequest {
                        id,
                        kind: JobKind::Scenario,
                        json: json.to_string(),
                    };
                    match queue.submit(job) {
                        Ok(()) => {
                            scenario_jobs.insert(id);
                            *submit_error = None;
                            Ok(())
                        }
                        Err(e) => {
                            *submit_error = Some(e.clone());
                            Err(e)
                        }
                    }
                };
                ui.collapsing("时间轴回放（PR5-06）", |ui| timeline.ui(ui, &mut submit));
            }

            ui.separator();
            {
                // PR6-08：面板只返回按钮动作，提交在闭包外完成，避开面板与队列的双重借用。
                let action = {
                    let panel = &mut self.device_view;
                    let mut action = DeviceViewAction::None;
                    ui.collapsing("设备前视图（PR6-08）", |ui| {
                        action = panel.ui(ui);
                    });
                    action
                };
                if action != DeviceViewAction::None {
                    let controls = self.device_view.controls.clone();
                    match submit_device_view_job(
                        &mut self.task_queue,
                        &mut self.next_job_id,
                        &mut self.submit_error,
                        &mut self.device_view_jobs,
                        &controls,
                        None,
                    ) {
                        Ok(()) => {
                            self.device_view.note_submitted();
                            self.device_view.clear_error();
                        }
                        Err(e) => self
                            .device_view
                            .set_error(format!("提交 device_view 失败：{}", e)),
                    }
                }
            }

            ui.separator();
            {
                // 先各自借出不相交的字段，再进闭包绘制，避免与 queue 的可变借用冲突。
                let metrics = self.metrics.as_ref();
                let params = &self.params;
                let metrics_view = &mut self.metrics_view;
                let metrics_error = &self.metrics_error;
                ui.collapsing("指标（PR3-08）", |ui| {
                    if let Some(err) = metrics_error {
                        ui.colored_label(egui::Color32::from_rgb(200, 60, 60), err);
                    }
                    metrics_view.ui(ui, metrics, params);
                });
            }

            ui.separator();
            {
                // PR3-10：导出区只读当前 UI 数据，不重新调用内核。
                let dir = &mut self.export_dir;
                let status = &mut self.export_status;
                let params = &self.params;
                let metrics = self.metrics.as_ref();
                let sweep = self.sweep.as_ref();
                let bossung = self.bossung.as_ref();
                let field = field_snapshot.as_ref();
                ui.collapsing("导出（PR3-10）", |ui| {
                    export::ui(ui, dir, status, params, metrics, sweep, bossung, field);
                });
            }

            if let Some(err) = &self.submit_error {
                ui.colored_label(
                    egui::Color32::from_rgb(200, 60, 60),
                    format!("提交失败：{}", err),
                );
            }

            ui.separator();
            ui.label("长任务在 worker 线程执行；取消是队列级/协作式，不强制中断 C 调用。");
                });
        });
    }
}

/// 先校验参数，再用参数面板导出的 config 组装 process-window 请求。
/// 不修改 params.rs：to_config_json() 已提供与内核同 schema 的 config。
fn process_window_request_json(params: &ParamsPanel) -> Result<String, String> {
    params
        .validate()
        .map_err(|errors| format!("参数校验失败：{}", errors.join("；")))?;
    let config_text = params.to_config_json()?;
    let config: serde_json::Value = serde_json::from_str(&config_text)
        .map_err(|e| format!("配置解析失败：{}", e))?;
    let request = serde_json::json!({
        "cmd": "process_window",
        "config": config,
    });
    serde_json::to_string(&request).map_err(|e| format!("请求序列化失败：{}", e))
}

/// PR4-02：用当前参数 config + 粘贴的 CSV 组装 fit_compare 请求。
fn fit_compare_request_json(params: &ParamsPanel, measurements: &str) -> Result<String, String> {
    params
        .validate()
        .map_err(|errors| format!("参数校验失败：{}", errors.join("；")))?;
    let config_text = params.to_config_json()?;
    let config: serde_json::Value = serde_json::from_str(&config_text)
        .map_err(|e| format!("配置解析失败：{}", e))?;
    let request = serde_json::json!({
        "cmd": "fit_compare",
        "config": config,
        "measurements": measurements,
    });
    serde_json::to_string(&request).map_err(|e| format!("请求序列化失败：{}", e))
}

/// PR3-09：用参数面板当前 config 组装 sweep 请求。
fn sweep_request_json(params: &ParamsPanel, sweep: &SweepSpec) -> Result<String, String> {
    params
        .validate()
        .map_err(|errors| format!("参数校验失败：{}", errors.join("；")))?;
    let config_text = params.to_config_json()?;
    let config: serde_json::Value = serde_json::from_str(&config_text)
        .map_err(|e| format!("配置解析失败：{}", e))?;
    let request = serde_json::json!({
        "cmd": "sweep",
        "config": config,
        "axis": sweep.axis,
        "from": sweep.from,
        "to": sweep.to,
        "steps": sweep.steps,
    });
    serde_json::to_string(&request).map_err(|e| format!("请求序列化失败：{}", e))
}

/// PR3-09：提交场景作业并登记终态事件要消费的 id。
fn submit_scenario_job(
    task_queue: &mut Option<TaskQueue>,
    next_job_id: &mut u64,
    submit_error: &mut Option<String>,
    jobs: &mut HashSet<u64>,
    kind: JobKind,
    request: Result<String, String>,
    success: &str,
) -> String {
    let json = match request {
        Ok(json) => json,
        Err(error) => {
            *submit_error = Some(error.clone());
            return format!("提交失败：{}", error);
        }
    };
    let queue = match task_queue {
        Some(queue) => queue,
        None => return "内核 DLL 加载失败，无法运行场景。".to_string(),
    };
    let id = *next_job_id;
    *next_job_id = next_job_id.wrapping_add(1);
    match queue.submit(JobRequest { id, kind, json }) {
        Ok(()) => {
            *submit_error = None;
            jobs.insert(id);
            format!("{}（作业 {}）", success, id)
        }
        Err(error) => {
            *submit_error = Some(error.clone());
            format!("提交失败：{}", error)
        }
    }
}

/// PR6-08：提交一次完整 device_view 请求；每次都新建作业，不复用已施加时序的内核状态。
fn submit_device_view_job(
    task_queue: &mut Option<TaskQueue>,
    next_job_id: &mut u64,
    submit_error: &mut Option<String>,
    jobs: &mut HashSet<u64>,
    controls: &DeviceViewControls,
    config: Option<&serde_json::Value>,
) -> Result<(), String> {
    let json = device_view_request_json(controls, config)?;
    let queue = match task_queue {
        Some(queue) => queue,
        None => {
            let error = "内核 DLL 加载失败，无法提交 device_view。".to_string();
            *submit_error = Some(error.clone());
            return Err(error);
        }
    };
    let id = *next_job_id;
    *next_job_id = next_job_id.wrapping_add(1);
    match queue.submit(JobRequest {
        id,
        kind: JobKind::DeviceView,
        json,
    }) {
        Ok(()) => {
            *submit_error = None;
            jobs.insert(id);
            Ok(())
        }
        Err(error) => {
            *submit_error = Some(error.clone());
            Err(error)
        }
    }
}

/// PR3-10：提交 sweep 场景时同时记录请求端点，导出 CSV 时用它还原真实轴位置。
fn submit_sweep_scenario_job(
    task_queue: &mut Option<TaskQueue>,
    next_job_id: &mut u64,
    submit_error: &mut Option<String>,
    sweep_jobs: &mut HashSet<u64>,
    sweep_ranges: &mut HashMap<u64, (f64, f64)>,
    spec: &SweepSpec,
    request: Result<String, String>,
) -> String {
    let json = match request {
        Ok(json) => json,
        Err(error) => {
            *submit_error = Some(error.clone());
            return format!("提交失败：{}", error);
        }
    };
    let queue = match task_queue {
        Some(queue) => queue,
        None => return "内核 DLL 加载失败，无法运行场景。".to_string(),
    };
    let id = *next_job_id;
    *next_job_id = next_job_id.wrapping_add(1);
    match queue.submit(JobRequest {
        id,
        kind: JobKind::Sweep,
        json,
    }) {
        Ok(()) => {
            *submit_error = None;
            sweep_jobs.insert(id);
            sweep_ranges.insert(id, (spec.from, spec.to));
            format!("已提交 sweep 场景（作业 {}）", id)
        }
        Err(error) => {
            *submit_error = Some(error.clone());
            format!("提交失败：{}", error)
        }
    }
}

/// DLL lookup order: `EUV_DLL_PATH` > same directory as the executable >
/// `../core/build/euv.dll` relative to the `ui` crate manifest directory.
/// An explicitly set but missing path is returned as-is so the UI reports the
/// exact path the user provided.
fn resolve_dll_path() -> PathBuf {
    if let Some(value) = std::env::var_os("EUV_DLL_PATH") {
        if !value.is_empty() {
            return PathBuf::from(value);
        }
    }

    if let Ok(exe) = std::env::current_exe() {
        if let Some(dir) = exe.parent() {
            let beside_exe = dir.join("euv.dll");
            if beside_exe.is_file() {
                return beside_exe;
            }
        }
    }

    // Manifest dir is `.../ui`; `../core/build/euv.dll` is the C++ build output.
    Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("..")
        .join("core")
        .join("build")
        .join("euv.dll")
}
