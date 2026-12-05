//! PR7-05：启动即工作台的外壳（顶栏 / 左参数 / 中央画布占位 / 右指标占位 / 底时间轴）。
//!
//! 本卡只做骨架与两档布局；画布绘制由 PR7-06 填，指标与时间轴细节由 PR7-07 填。
//! 不修改 `panels/device_view.rs` 的绘图逻辑；作业提交继续走 main.rs 的
//! `submit_device_view_job` 与 `WorkerEvent::Completed` 路径。

#![allow(dead_code)]

use crate::panels::device_view::{
    fault_index, DeviceViewControls, DeviceViewData, Pick, Playback, DEFAULT_STEP_TU,
};
use crate::panels::workbench_canvas::{format_device_view_error, CanvasAction, CanvasState};
use crate::theme;
use eframe::egui;
use serde_json::json;
use std::time::Instant;

/// 顶栏/底栏按钮产生的动作；真正的 `euv_exec` 由 main.rs 提交。
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct WorkbenchAction {
    pub run: bool,
    pub play_start: bool,
}

impl WorkbenchAction {
    pub fn any(&self) -> bool {
        self.run || self.play_start
    }
}

/// 五选一故障的中文 UI 文案；枚举顺序与冻结契约一致。
pub const FAULT_LABELS: [&str; 5] = [
    "无故障",
    "光源功率跌落",
    "平台失同步",
    "污染突增",
    "组合故障",
];

pub fn fault_label(index: usize) -> &'static str {
    FAULT_LABELS.get(index).copied().unwrap_or(FAULT_LABELS[0])
}

/// 教学参数为本地值；运行/播放步进才提交，保持既有提交语义。
pub const SIGMA_RANGE: (f64, f64) = (0.0, 1.0);
pub const DOSE_RANGE: (f64, f64) = (1.0, 100.0);
pub const NA_RANGE: (f64, f64) = (0.1, 0.6);
pub const DEFOCUS_RANGE: (f64, f64) = (-200.0, 200.0);
pub const PEB_RANGE: (f64, f64) = (0.0, 30.0);
pub const RAY_COUNT_RANGE: (usize, usize) = (5, 201);
pub const TIMELINE_RANGE: (f64, f64) = (0.0, 10.0);

/// PR7-07：指标数值切换的 150ms 颜色淡入；只插颜色，不滚动数字。
pub const FADE_DURATION_MS: f64 = 150.0;
pub const INTENSITY_TOOLTIP: &str = "教学相对值，非功率/反射率";
pub const OLD_RESULT_LABEL: &str = "旧结果";
pub const EMPTY_PICK_LINES: [&str; 2] = [
    "点击光线顶点或命中点",
    "读取 ray_id / 分量 / 坐标 / 强度",
];
pub const TECH_LINE: &str = "teaching_v0.1 · 2D XZ";

/// 工作台上层状态；画布三态由同一份状态驱动（PR7-06 §6.9）。
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum WorkbenchState {
    Empty,
    Computing,
    Error,
    Ready,
}

/// 故障胶囊颜色按设计稿 §8 编码；文案只用中文，不暴露枚举。
pub fn fault_color(index: usize) -> egui::Color32 {
    match index {
        1 | 2 => theme::C_WARN,
        3 => theme::C_VIZ_MASK,
        4 => theme::C_DANGER,
        _ => theme::C_TEXT_MUTED,
    }
}

pub fn fault_chinese(wire: &str) -> &'static str {
    fault_label(fault_index(wire))
}

/// 右栏 2×2 指标卡的可测格式化结果；全部由 `DeviceViewData` 派生。
#[derive(Debug, Clone, PartialEq)]
pub struct MetricSnapshot {
    pub hit_rate: String,
    pub ray_fraction: String,
    pub hit_bar: f64,
    pub uniformity: String,
    pub uniformity_range: String,
    pub uniformity_bar: f64,
    pub intensity_factor: String,
    pub intensity_percent: String,
    pub stage_offset: String,
}

impl MetricSnapshot {
    fn empty() -> Self {
        Self {
            hit_rate: "--".to_string(),
            ray_fraction: "-- / -- 条".to_string(),
            hit_bar: 0.0,
            uniformity: "--".to_string(),
            uniformity_range: "0.00–1.00".to_string(),
            uniformity_bar: 0.0,
            intensity_factor: "--".to_string(),
            intensity_percent: "--".to_string(),
            stage_offset: "-- du".to_string(),
        }
    }

    fn signature(&self) -> String {
        format!(
            "{}|{}|{}|{}|{}|{}|{}|{}",
            self.hit_rate,
            self.ray_fraction,
            self.uniformity,
            self.intensity_factor,
            self.intensity_percent,
            self.stage_offset,
            self.hit_bar,
            self.uniformity_bar
        )
    }
}

pub fn format_percent(value: f64) -> String {
    format!("{:.1}%", value * 100.0)
}

pub fn format_intensity_percent(value: f64) -> String {
    format!("{:.0}%", value * 100.0)
}

/// 带符号的教学长度；规避 -0.00 的误导显示。
pub fn format_signed_du(value: f64) -> String {
    let normalized = if value.abs() < 0.005 { 0.0 } else { value };
    format!("{:+.2} du", normalized)
}

pub fn metric_snapshot(data: &DeviceViewData) -> MetricSnapshot {
    let metrics = &data.metrics;
    let animation = &data.animation;
    MetricSnapshot {
        hit_rate: format_percent(metrics.throughput),
        ray_fraction: format!("{} / {} 条", metrics.hit_count, metrics.ray_count),
        hit_bar: metrics.throughput.clamp(0.0, 1.0),
        uniformity: format!("{:.3}", metrics.uniformity),
        uniformity_range: "0.00–1.00".to_string(),
        uniformity_bar: metrics.uniformity.clamp(0.0, 1.0),
        intensity_factor: format!("{:.2}", animation.intensity_factor),
        intensity_percent: format_intensity_percent(animation.intensity_factor),
        stage_offset: format_signed_du(animation.stage_offset_x_du),
    }
}

/// 光线去向三类数量按 `rays[].terminated_reason` 统计，与画布同源。
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct RayTotals {
    pub wafer_hit: usize,
    pub mask_absorbed: usize,
    pub missed: usize,
    pub total: usize,
}

pub fn ray_totals(data: &DeviceViewData) -> RayTotals {
    let mut totals = RayTotals {
        total: data.rays.len(),
        ..RayTotals::default()
    };
    for ray in &data.rays {
        match ray.terminated_reason.as_str() {
            "wafer_hit" => totals.wafer_hit += 1,
            "mask_absorbed" => totals.mask_absorbed += 1,
            "missed" => totals.missed += 1,
            _ => {}
        }
    }
    totals
}

#[derive(Debug, Clone, PartialEq)]
pub struct AnimationSnapshot {
    pub droplet_z: String,
    pub laser_phase: String,
    pub laser_pulse: &'static str,
    pub fault: &'static str,
    pub fault_index: usize,
    pub intensity_factor: f64,
}

pub fn animation_snapshot(data: &DeviceViewData) -> AnimationSnapshot {
    let animation = &data.animation;
    AnimationSnapshot {
        droplet_z: format!("{:.2} du", animation.droplet_z_du),
        laser_phase: format!("{:.3}", animation.laser_phase),
        laser_pulse: if animation.laser_pulse_on { "开" } else { "关" },
        fault: fault_chinese(&animation.fault),
        fault_index: fault_index(&animation.fault),
        intensity_factor: animation.intensity_factor,
    }
}

#[derive(Debug, Clone, PartialEq)]
pub struct PickReadback {
    pub id_component: String,
    pub x: String,
    pub z: String,
    pub intensity: String,
}

pub fn format_pick(pick: &Pick) -> PickReadback {
    PickReadback {
        id_component: format!("ray #{} · {}", pick.ray_id, pick.component),
        x: format!("x {:.2} du", pick.x),
        z: format!("z {:.2} du", pick.z),
        intensity: format!("intensity {:.4}", pick.intensity),
    }
}

/// 当前时间大于 10 tu 时滑轨扩到 `time + 2`，播放结束再回到 10。
pub fn timeline_upper(playing: bool, time_tu: f64) -> f64 {
    if playing {
        10.0_f64.max(time_tu + 2.0)
    } else {
        10.0
    }
}

/// 时间倒退时直接给终值，避免 150ms 淡入边界出现闪烁。
pub fn fade_progress(now: f64, start: Option<f64>) -> f32 {
    match start {
        Some(s) if now.is_finite() && s.is_finite() && now >= s => {
            ((now - s) * 1000.0 / FADE_DURATION_MS).clamp(0.0, 1.0) as f32
        }
        _ => 1.0,
    }
}

pub fn fade_color(now: f64, start: Option<f64>, from: egui::Color32, to: egui::Color32) -> egui::Color32 {
    theme::mix_color(from, to, fade_progress(now, start))
}

pub fn run_info(data: &DeviceViewData, kernel_ok: bool, in_flight: bool, elapsed_ms: Option<f64>) -> [String; 3] {
    let elapsed = match elapsed_ms {
        Some(ms) => format!("{:.1} ms（客户端量测）", ms),
        None => "-- ms（客户端量测）".to_string(),
    };
    [
        format!("内核 {}", if kernel_ok { "已就绪" } else { "不可用" }),
        format!("队列 {}", if in_flight { "在途" } else { "空闲" }),
        format!("本次 {} 条 · {}", data.metrics.ray_count, elapsed),
    ]
}

pub fn technical_line(data: Option<&DeviceViewData>) -> String {
    match data {
        Some(data) => format!("{} · 2D {}", data.fidelity_level, data.plane),
        None => TECH_LINE.to_string(),
    }
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct RegionRects {
    pub top: egui::Rect,
    pub left: egui::Rect,
    pub canvas: egui::Rect,
    pub right: egui::Rect,
    pub bottom: egui::Rect,
    pub canvas_header: egui::Rect,
    pub canvas_drawing: egui::Rect,
    pub canvas_footer: egui::Rect,
}

impl RegionRects {
    fn translate(self, delta: egui::Pos2) -> Self {
        Self {
            top: self.top.translate(delta.to_vec2()),
            left: self.left.translate(delta.to_vec2()),
            canvas: self.canvas.translate(delta.to_vec2()),
            right: self.right.translate(delta.to_vec2()),
            bottom: self.bottom.translate(delta.to_vec2()),
            canvas_header: self.canvas_header.translate(delta.to_vec2()),
            canvas_drawing: self.canvas_drawing.translate(delta.to_vec2()),
            canvas_footer: self.canvas_footer.translate(delta.to_vec2()),
        }
    }
}

/// 按窗口尺寸计算两档区域；均为设计稿 §3.1 / §3.2 的冻结尺寸。
pub fn regions_for_window(width: f32, height: f32) -> RegionRects {
    let t = theme::layout_for_width(width);
    let m = t.margin;
    let top = egui::Rect::from_min_size(egui::pos2(m, m), egui::vec2(width - 2.0 * m, t.top_h));
    let middle_y = m + t.top_h + t.gap;
    let middle_h = height - 2.0 * m - t.top_h - t.bottom_h - 2.0 * t.gap;
    let left = egui::Rect::from_min_size(
        egui::pos2(m, middle_y),
        egui::vec2(t.left_w, middle_h),
    );
    let canvas_x = m + t.left_w + t.gap;
    let canvas_w = width - 2.0 * m - t.left_w - t.right_w - 2.0 * t.gap;
    let canvas = egui::Rect::from_min_size(
        egui::pos2(canvas_x, middle_y),
        egui::vec2(canvas_w, middle_h),
    );
    let right = egui::Rect::from_min_size(
        egui::pos2(canvas_x + canvas_w + t.gap, middle_y),
        egui::vec2(t.right_w, middle_h),
    );
    let bottom = egui::Rect::from_min_size(
        egui::pos2(m, height - m - t.bottom_h),
        egui::vec2(width - 2.0 * m, t.bottom_h),
    );
    let canvas_header = egui::Rect::from_min_size(
        canvas.min,
        egui::vec2(canvas_w, t.canvas_header_h),
    );
    let canvas_footer = egui::Rect::from_min_size(
        egui::pos2(canvas.min.x, canvas.bottom() - t.canvas_footer_h),
        egui::vec2(canvas_w, t.canvas_footer_h),
    );
    let canvas_drawing = egui::Rect::from_min_size(
        egui::pos2(canvas.min.x, canvas_header.bottom()),
        egui::vec2(canvas_w, canvas_footer.min.y - canvas_header.bottom()),
    );
    RegionRects {
        top,
        left,
        canvas,
        right,
        bottom,
        canvas_header,
        canvas_drawing,
        canvas_footer,
    }
}

/// 1366 左栏内容高度的手工测量公式（隐藏 min/max 与恢复按钮后）。
/// 运行期用 `WorkbenchApp::last_left_content_h` 记录 egui 实际光标高度。
pub fn left_content_estimate(layout: theme::LayoutTokens) -> f32 {
    let compact = layout == theme::LAYOUT_1366;
    let group_header_h = if compact { 16.0 } else { 18.0 };
    let radio_h = if compact { 24.0 } else { 26.0 };
    let title_h = 20.0 + 16.0 + layout.group_gap;
    let headers = 5.0 * group_header_h;
    let slider_rows = 6.0 * layout.row_h; // sigma / dose / na / defocus / PEB / ray_count
    let ticks = if compact { 0.0 } else { 6.0 * 10.0 };
    let seed_row = 26.0;
    let fault_rows = 5.0 * radio_h;
    let group_gaps = 4.0 * layout.group_gap;
    let restore = if compact { 0.0 } else { 32.0 + layout.group_gap };
    title_h + headers + slider_rows + ticks + seed_row + fault_rows + group_gaps + restore
}

/// 工作台状态。PR7-06/07 将在此结构上接入画布、指标与错误三态。
pub struct WorkbenchApp {
    /// 复用现有 device_view 控件；改参数只改本地值。
    pub controls: DeviceViewControls,
    /// 复用现有播放状态机；完成事件后由 main.rs 推进下一帧。
    pub playback: Playback,
    /// 顶栏内核状态显示串（版本或可读错误）。
    pub kernel_status: String,
    pub kernel_status_ok: bool,
    /// PR7-06 画布数据（保留上一帧用于计算中/错误态）。
    pub device_data: Option<DeviceViewData>,
    pub error: Option<String>,
    pub job_in_flight: bool,
    pub params_dirty: bool,
    pub last_left_content_h: f32,
    /// PR7-06 画布相机、显示开关与拾取状态；PR7-07 通过 `picked()` 消费。
    pub canvas: CanvasState,
    /// PR7-07 指标淡入：签名变化时记下 `ctx.input().time`，只插颜色不滚数字。
    pub metric_signature: Option<String>,
    pub metric_fade_start: Option<f64>,
    /// 客户端量测的提交→完成耗时；不写归档、不冒充内核耗时。
    pub last_run_start: Option<Instant>,
    pub last_elapsed_ms: Option<f64>,
    // 本地教学参数：DeviceViewControls 没有对应字段，PR7-06 提交 config 时使用。
    pub source_sigma: f64,
    pub source_dose: f64,
    pub optics_na: f64,
    pub optics_defocus: f64,
    pub resist_peb: f64,
}

impl Default for WorkbenchApp {
    fn default() -> Self {
        Self {
            controls: DeviceViewControls::default(),
            playback: Playback::default(),
            kernel_status: "内核状态未初始化".to_string(),
            kernel_status_ok: false,
            device_data: None,
            error: None,
            job_in_flight: false,
            params_dirty: false,
            last_left_content_h: 0.0,
            canvas: CanvasState::default(),
            metric_signature: None,
            metric_fade_start: None,
            last_run_start: None,
            last_elapsed_ms: None,
            source_sigma: 0.70,
            source_dose: 30.0,
            optics_na: 0.33,
            optics_defocus: 0.0,
            resist_peb: 5.0,
        }
    }
}

impl WorkbenchApp {
    pub fn set_kernel_status(&mut self, status: &Result<String, String>) {
        match status {
            Ok(version) => {
                self.kernel_status = format!("内核就绪 · {}", version);
                self.kernel_status_ok = true;
            }
            Err(error) => {
                self.kernel_status = format!("内核不可用：{}", error);
                self.kernel_status_ok = false;
            }
        }
    }

    pub fn set_data(&mut self, data: DeviceViewData) {
        self.controls.fault = fault_index(&data.animation.fault);
        self.controls.time_tu = data.time_tu;
        self.controls.seed = data.seed;
        if let Some(started) = self.last_run_start.take() {
            self.last_elapsed_ms = Some(started.elapsed().as_secs_f64() * 1000.0);
        }
        self.device_data = Some(data);
        self.error = None;
        self.job_in_flight = false;
    }

    /// 错误态保留上一帧；不静默回退，也不清空已有 device_data。
    pub fn set_error(&mut self, error: String) {
        self.error = Some(error);
        self.job_in_flight = false;
        self.playback.pause();
    }

    pub fn mark_submitted(&mut self) {
        self.job_in_flight = true;
        self.params_dirty = false;
        self.last_run_start = Some(Instant::now());
        self.playback.note_submitted();
    }

    /// 三态由工作台状态统一驱动，与 PR7-06 画布覆盖层一致。
    pub fn state(&self) -> WorkbenchState {
        if self.error.is_some() {
            WorkbenchState::Error
        } else if self.job_in_flight {
            WorkbenchState::Computing
        } else if self.device_data.is_none() {
            WorkbenchState::Empty
        } else {
            WorkbenchState::Ready
        }
    }

    /// 播放/作业在途时才需要 50ms 轮询；其余瞬时动画由右栏按需请求重绘。
    pub fn needs_continuous_repaint(&self) -> bool {
        self.playback.playing || self.job_in_flight
    }

    /// 完成事件后推进 0.25 tu；超过 10 tu 回到时间轴起点。
    pub fn take_next_playback(&mut self) -> Option<DeviceViewControls> {
        let mut next = self.playback.take_next(&mut self.controls, DEFAULT_STEP_TU)?;
        if next.time_tu > TIMELINE_RANGE.1 {
            next.time_tu = TIMELINE_RANGE.0;
            self.controls.time_tu = TIMELINE_RANGE.0;
        }
        Some(next)
    }

    /// 统一的播放切换：只有从暂停进入播放且无在途作业时才需要提交首帧。
    fn toggle_playback(&mut self) -> bool {
        let playing = self.playback.toggle();
        playing && !self.playback.waiting && !self.job_in_flight
    }

    /// PR7-07 通过这里读取拾取回读；IF 标注不进拾取候选。
    pub fn picked(&self) -> Option<&Pick> {
        self.canvas.picked()
    }

    /// 左栏本地参数映射为内核 `device_view` 的 config；只含冻结 schema 的五个已知字段。
    pub fn config_value(&self) -> serde_json::Value {
        json!({
            "source": {
                "sigma": self.source_sigma,
                "dose": self.source_dose,
            },
            "optics": {
                "na": self.optics_na,
                "defocus": self.optics_defocus,
            },
            "resist": {
                "peb": {
                    "diffusion_nm": self.resist_peb,
                }
            }
        })
    }

    pub fn ui(&mut self, ctx: &egui::Context) -> WorkbenchAction {
        let screen = ctx.screen_rect();
        let layout = theme::layout_for_width(screen.width());
        let regions = regions_for_window(screen.width(), screen.height()).translate(screen.min);
        let mut action = WorkbenchAction::default();

        // 空格 / R 快捷键：输入框或任一控件聚焦时不抢按键。
        let focused = ctx.memory(|memory| memory.focused().is_some());
        let (space, run_key) = ctx.input(|input| {
            (
                input.key_pressed(egui::Key::Space),
                input.key_pressed(egui::Key::R),
            )
        });
        if !focused {
            if space {
                action.play_start |= self.toggle_playback();
            }
            if run_key && !self.job_in_flight {
                action.run = true;
            }
        }

        egui::CentralPanel::default()
            .frame(egui::Frame::NONE.fill(theme::C_BG))
            .show(ctx, |ui| {
                action.run |= self.draw_top_bar(ui, regions.top, layout);
                self.draw_left_panel(ui, regions.left, layout);
                action.run |= self.draw_canvas(ui, regions);
                self.draw_right_panel(ui, regions.right, layout);
                action.play_start |= self.draw_bottom_bar(ui, regions.bottom, layout);
                action
            })
            .inner
    }

    fn draw_top_bar(
        &mut self,
        ui: &mut egui::Ui,
        rect: egui::Rect,
        t: theme::LayoutTokens,
    ) -> bool {
        draw_frame(ui, rect, theme::C_SURFACE, theme::C_BORDER, theme::RADIUS_PANEL);
        let compact = t == theme::LAYOUT_1366;
        let pad = t.panel_pad;
        let cy = rect.center().y;
        
        // 自绘标识：圆环 + 中心点 + 四向短刻线。
        let logo = egui::pos2(rect.min.x + pad + 9.0, cy);
        ui.painter().circle_stroke(logo, 9.0, egui::Stroke::new(1.5_f32, theme::C_PRIMARY));
        ui.painter().circle_filled(logo, 2.2, theme::C_PRIMARY);
        let arm = 12.0;
        for delta in [
            egui::vec2(arm, 0.0),
            egui::vec2(-arm, 0.0),
            egui::vec2(0.0, arm),
            egui::vec2(0.0, -arm),
        ] {
            ui.painter().line_segment(
                [logo + delta * 0.65, logo + delta],
                egui::Stroke::new(1.0_f32, theme::C_BORDER_STRONG),
            );
        }

        let title_x = rect.min.x + pad + 28.0;
        ui.painter().text(
            egui::pos2(title_x, rect.min.y + (if compact { 17.0 } else { 19.0 })),
            egui::Align2::LEFT_CENTER,
            "EUV 光路工作台",
            bold_font(theme::FONT_HEADING),
            theme::C_TEXT,
        );
        ui.painter().text(
            egui::pos2(title_x, rect.min.y + (if compact { 36.0 } else { 40.0 })),
            egui::Align2::LEFT_CENTER,
            "教学级 EUV 虚拟系统",
            egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
            theme::C_TEXT_MUTED,
        );

        let ctl_h = if compact { 28.0 } else { 30.0 };
        let ctl_y = cy - ctl_h * 0.5;
        let scene_w = if compact { 132.0 } else { 150.0 };
        let run_w = if compact { 76.0 } else { 84.0 };
        let status_w = if compact { 96.0 } else { 132.0 };
        let scene_x = rect.right()
            - pad
            - status_w
            - t.gap
            - run_w
            - t.gap
            - run_w
            - t.gap
            - scene_w;
        let badge_x = title_x + 190.0;
        let badge_w = (scene_x - t.gap - badge_x).max(120.0);
        let badge_rect = egui::Rect::from_min_size(
            egui::pos2(badge_x, cy - 12.0),
            egui::vec2(badge_w, 24.0),
        );
        ui.painter().rect_filled(
            badge_rect,
            egui::CornerRadius::same(theme::RADIUS_XS),
            theme::mix_color(theme::C_SURFACE, theme::C_PRIMARY, 0.05),
        );
        ui.painter().rect_stroke(
            badge_rect,
            egui::CornerRadius::same(theme::RADIUS_XS),
            egui::Stroke::new(theme::STROKE_BORDER, theme::C_BORDER_STRONG),
            egui::StrokeKind::Inside,
        );
        ui.painter().rect_stroke(
            egui::Rect::from_min_size(
                egui::pos2(badge_x + 6.0, cy - 3.5),
                egui::vec2(7.0, 7.0),
            ),
            egui::CornerRadius::ZERO,
            egui::Stroke::new(1.0_f32, theme::C_PRIMARY),
            egui::StrokeKind::Inside,
        );
        ui.painter().text(
            egui::pos2(badge_x + 18.0, cy),
            egui::Align2::LEFT_CENTER,
            theme::BADGE_2D,
            egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
            theme::C_TEXT_SECONDARY,
        );

        // 场景选择：只读占位，PR7-06 接线。
        let scene_rect = egui::Rect::from_min_size(
            egui::pos2(scene_x, ctl_y),
            egui::vec2(scene_w, ctl_h),
        );
        let mut scene_ui = child_ui(ui, scene_rect, egui::Layout::left_to_right(egui::Align::Center));
        egui::ComboBox::from_id_salt("workbench_scene_placeholder")
            .selected_text("默认光路")
            .width(scene_w)
            .show_ui(&mut scene_ui, |ui| {
                ui.label("默认光路（只读占位，PR7-06 接线）");
            });

        let run_x = scene_x + scene_w + t.gap;
        let run_rect = egui::Rect::from_min_size(egui::pos2(run_x, ctl_y), egui::vec2(run_w, ctl_h));
        let mut run_ui = child_ui(ui, run_rect, egui::Layout::left_to_right(egui::Align::Center));
        let run_enabled = !self.job_in_flight && self.kernel_status_ok;
        let run = run_ui
            .add_enabled(
                run_enabled,
                egui::Button::new(
                    egui::RichText::new(if self.job_in_flight { "计算中" } else { "运行" })
                        .color(theme::C_ON_PRIMARY),
                )
                .fill(theme::C_PRIMARY)
                .stroke(egui::Stroke::new(theme::STROKE_BORDER, theme::C_PRIMARY))
                .min_size(egui::vec2(run_w, ctl_h)),
            )
            .clicked();
        if self.params_dirty && run_enabled {
            ui.painter().circle_filled(
                egui::pos2(run_rect.min.x + 5.0, run_rect.center().y),
                2.0,
                theme::C_PRIMARY,
            );
        }

        let play_x = run_x + run_w + t.gap;
        let play_rect = egui::Rect::from_min_size(egui::pos2(play_x, ctl_y), egui::vec2(run_w, ctl_h));
        let mut play_ui = child_ui(ui, play_rect, egui::Layout::left_to_right(egui::Align::Center));
        let play_label = if self.playback.playing { "暂停" } else { "播放" };
        let play_clicked = play_ui
            .add(
                egui::Button::new(play_label)
                    .fill(theme::C_SURFACE_ALT)
                    .stroke(egui::Stroke::new(theme::STROKE_BORDER, theme::C_BORDER_STRONG))
                    .min_size(egui::vec2(run_w, ctl_h)),
            )
            .clicked();
        let mut play_start = false;
        if play_clicked {
            play_start = self.toggle_playback();
        }

        // 内核状态点：失败变红，运行中变琥珀，就绪为绿色。
        let status_x = play_x + run_w + t.gap;
        let status_color = if !self.kernel_status_ok {
            theme::C_DANGER
        } else if self.job_in_flight {
            theme::C_WARN
        } else {
            theme::C_SUCCESS
        };
        ui.painter().circle_filled(
            egui::pos2(status_x + 4.0, cy),
            3.2,
            status_color,
        );
        let status_text: String = self.kernel_status.chars().take(18).collect();
        ui.painter().text(
            egui::pos2(status_x + 12.0, cy),
            egui::Align2::LEFT_CENTER,
            status_text,
            egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
            theme::C_TEXT_MUTED,
        );
        run || play_start
    }

    fn draw_left_panel(&mut self, ui: &mut egui::Ui, rect: egui::Rect, t: theme::LayoutTokens) {
        draw_frame(ui, rect, theme::C_SURFACE, theme::C_BORDER, theme::RADIUS_PANEL);
        let compact = t == theme::LAYOUT_1366;
        let inner = rect.expand(-t.panel_pad);
        let mut ui = child_ui(ui, inner, egui::Layout::top_down(egui::Align::LEFT));

        ui.label(bold_text("参数", theme::FONT_TITLE, theme::C_TEXT));
        ui.label(
            egui::RichText::new("改动后点『运行』提交")
                .size(theme::FONT_BODY)
                .color(theme::C_TEXT_MUTED),
        );
        ui.add_space(t.group_gap);

        group_header(&mut ui, "光源");
        f64_slider(
            &mut ui,
            "sigma 部分相干",
            &mut self.source_sigma,
            SIGMA_RANGE,
            2,
            compact,
            &mut self.params_dirty,
        );
        f64_slider(
            &mut ui,
            "dose 剂量",
            &mut self.source_dose,
            DOSE_RANGE,
            1,
            compact,
            &mut self.params_dirty,
        );
        ui.add_space(t.group_gap);

        group_header(&mut ui, "光学");
        f64_slider(
            &mut ui,
            "NA 数值孔径",
            &mut self.optics_na,
            NA_RANGE,
            2,
            compact,
            &mut self.params_dirty,
        );
        f64_slider(
            &mut ui,
            "离焦 defocus",
            &mut self.optics_defocus,
            DEFOCUS_RANGE,
            1,
            compact,
            &mut self.params_dirty,
        );
        ui.add_space(t.group_gap);

        group_header(&mut ui, "胶");
        f64_slider(
            &mut ui,
            "PEB 扩散 nm",
            &mut self.resist_peb,
            PEB_RANGE,
            1,
            compact,
            &mut self.params_dirty,
        );
        ui.add_space(t.group_gap);

        group_header(&mut ui, "采样");
        let before = self.controls.ray_count;
        let changed = ui
            .add(
                egui::Slider::new(&mut self.controls.ray_count, RAY_COUNT_RANGE.0..=RAY_COUNT_RANGE.1)
                    .text("光线数"),
            )
            .changed();
        self.params_dirty |= changed && before != self.controls.ray_count;
        if !compact {
            tick_label(&mut ui, &format!("{} ─── {}", RAY_COUNT_RANGE.0, RAY_COUNT_RANGE.1));
        }
        ui.horizontal(|ui| {
            ui.label(body_label("seed 随机种子"));
            if ui.button("−").clicked() {
                self.controls.seed = self.controls.seed.saturating_sub(1);
                self.params_dirty = true;
            }
            let changed = ui
                .add(egui::DragValue::new(&mut self.controls.seed).speed(1.0))
                .changed();
            self.params_dirty |= changed;
            if ui.button("+").clicked() {
                self.controls.seed = self.controls.seed.saturating_add(1);
                self.params_dirty = true;
            }
        });
        ui.add_space(t.group_gap);

        group_header(&mut ui, "故障");
        for (index, label) in FAULT_LABELS.iter().enumerate() {
            let changed = ui
                .radio_value(
                    &mut self.controls.fault,
                    index,
                    egui::RichText::new(*label).size(theme::FONT_BODY),
                )
                .changed();
            self.params_dirty |= changed;
        }
        if !compact {
            ui.add_space(t.group_gap);
            if ui
                .add(
                    egui::Button::new("恢复场景默认")
                        .min_size(egui::vec2(ui.available_width(), 32.0)),
                )
                .clicked()
            {
                self.reset_params();
            }
        }
        self.last_left_content_h = ui.cursor().max.y - inner.min.y;
    }

    fn draw_canvas(&mut self, ui: &mut egui::Ui, r: RegionRects) -> bool {
        let painter = ui.painter();
        draw_frame(
            ui,
            r.canvas,
            theme::C_SURFACE,
            theme::C_BORDER,
            theme::RADIUS_PANEL,
        );
        painter.rect_filled(r.canvas_header, egui::CornerRadius::ZERO, theme::C_SURFACE);
        painter.rect_filled(r.canvas_drawing, egui::CornerRadius::ZERO, theme::C_SURFACE_SUNKEN);
        painter.rect_filled(r.canvas_footer, egui::CornerRadius::ZERO, theme::C_SURFACE);
        painter.line_segment(
            [
                egui::pos2(r.canvas_header.min.x, r.canvas_header.bottom()),
                egui::pos2(r.canvas_header.right(), r.canvas_header.bottom()),
            ],
            egui::Stroke::new(theme::STROKE_DIVIDER, theme::C_DIVIDER),
        );
        painter.line_segment(
            [
                egui::pos2(r.canvas_footer.min.x, r.canvas_footer.min.y),
                egui::pos2(r.canvas_footer.right(), r.canvas_footer.min.y),
            ],
            egui::Stroke::new(theme::STROKE_DIVIDER, theme::C_DIVIDER),
        );

        let hc = r.canvas_header.center().y;
        painter.text(
            egui::pos2(r.canvas_header.min.x + 16.0, hc),
            egui::Align2::LEFT_CENTER,
            "XZ 前视光路",
            bold_font(theme::FONT_TITLE),
            theme::C_TEXT,
        );
        let pill_2d = egui::Rect::from_min_size(
            egui::pos2(r.canvas_header.min.x + 108.0, hc - 9.0),
            egui::vec2(30.0, 18.0),
        );
        painter.rect_stroke(
            pill_2d,
            egui::CornerRadius::same(theme::RADIUS_XS),
            egui::Stroke::new(theme::STROKE_BORDER, theme::C_BORDER_STRONG),
            egui::StrokeKind::Inside,
        );
        painter.text(
            pill_2d.center(),
            egui::Align2::CENTER_CENTER,
            "2D",
            egui::FontId::new(theme::FONT_MICRO, egui::FontFamily::Monospace),
            theme::C_TEXT_SECONDARY,
        );
        painter.text(
            egui::pos2(r.canvas_header.min.x + 146.0, hc),
            egui::Align2::LEFT_CENTER,
            "教学示意",
            egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
            theme::C_TEXT_MUTED,
        );

        for (index, line) in theme::CANVAS_FOOTER_LINES.iter().enumerate() {
            painter.text(
                egui::pos2(r.canvas_footer.min.x + 16.0, r.canvas_footer.min.y + 13.0 + 18.0 * index as f32),
                egui::Align2::LEFT_CENTER,
                *line,
                egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
                if index == 0 {
                    theme::C_TEXT_SECONDARY
                } else {
                    theme::C_TEXT_MUTED
                },
            );
        }

        // PR7-06：把绘图区交给独立画布模块；数据/错误/在途状态全部来自工作台状态。
        let compact = r.canvas.width() < 1100.0;
        let data = self.device_data.as_ref();
        let error = self.error.as_deref();
        let in_flight = self.job_in_flight;
        let canvas = &mut self.canvas;
        let controls = &mut self.controls;
        let action: CanvasAction = canvas.ui(
            ui,
            r.canvas_header,
            r.canvas_drawing,
            controls,
            data,
            error,
            in_flight,
            compact,
        );

        let hint = if compact {
            "拖拽平移 · Ctrl+滚轮缩放 · 点击回读"
        } else {
            "拖拽平移 · Ctrl+滚轮缩放 · 点击光线顶点/命中点回读"
        };
        ui.painter().text(
            egui::pos2(r.canvas_drawing.left() + 10.0, r.canvas_drawing.bottom() - 8.0),
            egui::Align2::LEFT_CENTER,
            hint,
            egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
            theme::C_TEXT_MUTED,
        );
        action.run
    }

    fn draw_right_panel(&mut self, ui: &mut egui::Ui, rect: egui::Rect, t: theme::LayoutTokens) {
        draw_frame(ui, rect, theme::C_SURFACE, theme::C_BORDER, theme::RADIUS_PANEL);
        let compact = t == theme::LAYOUT_1366;
        let inner = rect.expand(-t.panel_pad);
        let painter = ui.painter().clone();
        let now = ui.ctx().input(|input| input.time);
        let data = self.device_data.as_ref();
        let state = self.state();

        // 标题 + seed 胶囊：seed 取内核回读，空态回退到本地控件值。
        let seed = data.map(|d| d.seed).unwrap_or(self.controls.seed);
        painter.text(
            egui::pos2(inner.min.x, inner.min.y + 9.0),
            egui::Align2::LEFT_CENTER,
            "实时指标",
            bold_font(theme::FONT_TITLE),
            theme::C_TEXT,
        );
        draw_capsule(
            &painter,
            egui::Rect::from_min_size(
                egui::pos2(inner.right() - 58.0, inner.min.y),
                egui::vec2(58.0, 18.0),
            ),
            &format!("seed {}", seed),
            theme::C_SURFACE_ALT,
            theme::C_TEXT_SECONDARY,
            theme::C_BORDER_STRONG,
            theme::FONT_MICRO,
        );

        // 三态文字与画布一致；错误态保留上一帧并标『旧结果』。
        let state_y = inner.min.y + 32.0;
        match state {
            WorkbenchState::Empty => {
                painter.text(
                    egui::pos2(inner.min.x, state_y),
                    egui::Align2::LEFT_CENTER,
                    "尚未运行 · 点『运行』生成光路",
                    body_font(),
                    theme::C_TEXT_MUTED,
                );
            }
            WorkbenchState::Computing => {
                painter.text(
                    egui::pos2(inner.min.x, state_y),
                    egui::Align2::LEFT_CENTER,
                    "正在重算光路…（保留上一帧）",
                    body_font(),
                    theme::C_WARN,
                );
            }
            WorkbenchState::Error => {
                let reason = self
                    .error
                    .as_deref()
                    .map(format_device_view_error)
                    .unwrap_or_default();
                let short: String = reason.chars().take(18).collect();
                painter.text(
                    egui::pos2(inner.min.x, state_y),
                    egui::Align2::LEFT_CENTER,
                    short,
                    body_font(),
                    theme::C_DANGER,
                );
                draw_capsule(
                    &painter,
                    egui::Rect::from_min_size(
                        egui::pos2(inner.right() - 50.0, state_y - 9.0),
                        egui::vec2(50.0, 18.0),
                    ),
                    OLD_RESULT_LABEL,
                    theme::mix_color(theme::C_SURFACE, theme::C_WARN, 0.12),
                    theme::C_WARN,
                    theme::C_WARN,
                    theme::FONT_MICRO,
                );
            }
            WorkbenchState::Ready => {
                painter.text(
                    egui::pos2(inner.min.x, state_y),
                    egui::Align2::LEFT_CENTER,
                    "数值来自内核最新回读",
                    body_font(),
                    theme::C_TEXT_MUTED,
                );
            }
        }

        // 指标签名变化才重置淡入起点；静态时 fade_progress 到 1 后不再重绘。
        let snapshot = data.map(metric_snapshot).unwrap_or_else(MetricSnapshot::empty);
        let signature = snapshot.signature();
        if self.metric_signature.as_deref() != Some(signature.as_str()) {
            self.metric_signature = Some(signature);
            self.metric_fade_start = Some(now);
        }
        let fade = fade_progress(now, self.metric_fade_start);
        if fade < 1.0 {
            let remain = ((1.0 - fade) * FADE_DURATION_MS as f32).ceil() as u64 + 16;
            ui.ctx().request_repaint_after(std::time::Duration::from_millis(remain));
        }
        let value_color = fade_color(now, self.metric_fade_start, theme::C_TEXT_MUTED, theme::C_TEXT);

        let card_h = if compact { 88.0 } else { 112.0 };
        let card_w = (inner.width() - t.card_gap) * 0.5;
        let cards_y = inner.min.y + 50.0;
        let cards = [
            ("命中率", snapshot.hit_rate.as_str(), "", snapshot.ray_fraction.as_str(), Some(snapshot.hit_bar)),
            ("均匀度", snapshot.uniformity.as_str(), "", snapshot.uniformity_range.as_str(), Some(snapshot.uniformity_bar)),
            ("强度因子", snapshot.intensity_factor.as_str(), snapshot.intensity_percent.as_str(), "相对亮度", None),
            ("平台偏移", snapshot.stage_offset.as_str(), "", "X 方向", None),
        ];
        for (index, (label, value, unit, caption, bar)) in cards.iter().enumerate() {
            let row = index / 2;
            let col = index % 2;
            let card_rect = egui::Rect::from_min_size(
                egui::pos2(inner.min.x + col as f32 * (card_w + t.card_gap), cards_y + row as f32 * (card_h + t.card_gap)),
                egui::vec2(card_w, card_h),
            );
            draw_metric_card(&painter, card_rect, label, value, unit, caption, *bar, value_color, compact);
            if *label == "强度因子" {
                ui.interact(card_rect, egui::Id::new("metric_intensity_tooltip"), egui::Sense::hover())
                    .on_hover_text(INTENSITY_TOOLTIP);
            }
        }

        let ray_y = cards_y + 2.0 * card_h + t.card_gap + 14.0;
        let totals = data.map(ray_totals).unwrap_or_default();
        draw_ray_distribution(&painter, inner.min.x, inner.width(), ray_y, &totals);

        let anim_y = ray_y + 104.0;
        draw_animation(&painter, inner.min.x, inner.width(), anim_y, data.map(animation_snapshot));

        let read_y = anim_y + if compact { 106.0 } else { 122.0 };
        let picked = self.picked().cloned();
        if draw_pick_readback(ui, inner.min.x, inner.width(), read_y, picked.as_ref(), compact) {
            self.canvas.clear_picked();
        }

        // 1920 才展示运行信息与技术行；1366 隐藏，不为它们压缩上方内容。
        if !compact {
            let info = data
                .map(|d| run_info(d, self.kernel_status_ok, self.job_in_flight, self.last_elapsed_ms))
                .unwrap_or_else(|| {
                    [
                        format!("内核 {}", if self.kernel_status_ok { "已就绪" } else { "不可用" }),
                        format!("队列 {}", if self.job_in_flight { "在途" } else { "空闲" }),
                        "本次 -- 条 · -- ms（客户端量测）".to_string(),
                    ]
                });
            let info_y = inner.max.y - 56.0;
            for (index, line) in info.iter().enumerate() {
                painter.text(
                    egui::pos2(inner.min.x, info_y + index as f32 * 17.0),
                    egui::Align2::LEFT_CENTER,
                    line,
                    body_font(),
                    theme::C_TEXT_MUTED,
                );
            }
            painter.text(
                egui::pos2(inner.min.x, inner.max.y - 4.0),
                egui::Align2::LEFT_CENTER,
                technical_line(data),
                egui::FontId::new(theme::FONT_MICRO, egui::FontFamily::Monospace),
                theme::C_TEXT_MUTED,
            );
        }
    }

    fn draw_bottom_bar(
        &mut self,
        ui: &mut egui::Ui,
        rect: egui::Rect,
        t: theme::LayoutTokens,
    ) -> bool {
        draw_frame(ui, rect, theme::C_SURFACE, theme::C_BORDER, theme::RADIUS_PANEL);
        let compact = t == theme::LAYOUT_1366;
        let inner = rect.expand(-t.panel_pad);
        let painter = ui.painter();
        let cy = rect.center().y;

        // 左侧：30px 自绘播放圆钮 + 文字播放状态。
        let play_center = egui::pos2(inner.min.x + 15.0, cy);
        let play_hit = egui::Rect::from_center_size(play_center, egui::vec2(30.0, 30.0));
        let mut play_start = false;
        if ui
            .interact(play_hit, egui::Id::new("workbench_bottom_play"), egui::Sense::click())
            .clicked()
        {
            play_start = self.toggle_playback();
        }
        painter.circle_filled(play_center, 15.0, theme::C_PRIMARY);
        if self.playback.playing {
            for dx in [-4.0, 4.0] {
                painter.line_segment(
                    [
                        egui::pos2(play_center.x + dx, play_center.y - 5.0),
                        egui::pos2(play_center.x + dx, play_center.y + 5.0),
                    ],
                    egui::Stroke::new(2.5_f32, theme::C_ON_PRIMARY),
                );
            }
        } else {
            painter.add(egui::Shape::convex_polygon(
                vec![
                    egui::pos2(play_center.x - 4.0, play_center.y - 6.0),
                    egui::pos2(play_center.x - 4.0, play_center.y + 6.0),
                    egui::pos2(play_center.x + 6.0, play_center.y),
                ],
                theme::C_ON_PRIMARY,
                egui::epaint::PathStroke::NONE,
            ));
        }
        let mut x = inner.min.x + 40.0;
        painter.text(
            egui::pos2(x, cy),
            egui::Align2::LEFT_CENTER,
            if self.playback.playing { "播放中" } else { "已暂停" },
            body_font(),
            theme::C_TEXT_SECONDARY,
        );
        x += 56.0;
        painter.text(
            egui::pos2(x, cy),
            egui::Align2::LEFT_CENTER,
            "时间",
            body_font(),
            theme::C_TEXT_MUTED,
        );
        x += 36.0;
        painter.text(
            egui::pos2(x, cy),
            egui::Align2::LEFT_CENTER,
            format!("{:.2}", self.controls.time_tu),
            egui::FontId::new(theme::FONT_TITLE, egui::FontFamily::Monospace),
            theme::C_TEXT,
        );
        x += 52.0;
        painter.text(
            egui::pos2(x, cy),
            egui::Align2::LEFT_CENTER,
            "tu",
            egui::FontId::new(theme::FONT_MICRO, egui::FontFamily::Monospace),
            theme::C_TEXT_MUTED,
        );

        // 时间轴：0–10 tu，11 个 1 tu 刻度；播放时范围扩到 max(10, time+2)。
        let hint = if compact { "Ctrl+滚轮缩放" } else { "拖拽平移 · Ctrl+滚轮缩放 · 点击回读" };
        let fault_w = 152.0;
        let track_x = x + 22.0;
        let track_right = inner.right() - fault_w - 24.0 - hint.chars().count() as f32 * 7.0 - 2.0 * t.gap;
        let track_w = (track_right - track_x).max(80.0);
        let track = egui::Rect::from_min_size(egui::pos2(track_x, cy - 2.0), egui::vec2(track_w, 4.0));
        let upper = timeline_upper(self.playback.playing, self.controls.time_tu);
        let ratio = (self.controls.time_tu / upper).clamp(0.0, 1.0) as f32;
        let response = ui.interact(
            track.expand(6.0),
            egui::Id::new("workbench_timeline_slider"),
            egui::Sense::click_and_drag(),
        );
        if response.clicked() || response.dragged() {
            if let Some(pointer) = ui.ctx().pointer_interact_pos() {
                let picked = ((pointer.x - track.min.x) / track.width()).clamp(0.0, 1.0) as f64;
                let value = ((picked * upper * 100.0).round() / 100.0).min(upper);
                if (value - self.controls.time_tu).abs() > 1e-6 {
                    self.controls.time_tu = value;
                    self.params_dirty = true;
                }
            }
        }
        painter.rect_filled(track, egui::CornerRadius::same(theme::RADIUS_XS), theme::C_BORDER);
        painter.rect_filled(
            egui::Rect::from_min_size(track.min, egui::vec2(track_w * ratio, 4.0)),
            egui::CornerRadius::same(theme::RADIUS_XS),
            theme::C_PRIMARY,
        );
        for tick in 0..=10 {
            let tick_x = track.min.x + tick as f32 / 10.0 * track_w;
            painter.line_segment(
                [egui::pos2(tick_x, cy - 5.0), egui::pos2(tick_x, cy + 5.0)],
                egui::Stroke::new(theme::STROKE_BORDER, theme::C_BORDER_STRONG),
            );
        }
        painter.circle_filled(
            egui::pos2(track.min.x + track_w * ratio, cy),
            6.0,
            theme::C_PRIMARY,
        );
        painter.text(
            egui::pos2(track.min.x, cy + 12.0),
            egui::Align2::LEFT_CENTER,
            "0",
            egui::FontId::new(theme::FONT_MICRO, egui::FontFamily::Monospace),
            theme::C_TEXT_MUTED,
        );
        painter.text(
            egui::pos2(track.min.x + track_w, cy + 12.0),
            egui::Align2::RIGHT_CENTER,
            "10 tu",
            egui::FontId::new(theme::FONT_MICRO, egui::FontFamily::Monospace),
            theme::C_TEXT_MUTED,
        );

        // 右侧：故障胶囊（圆点颜色随故障）与操作提示。
        let fault_rect = egui::Rect::from_min_size(
            egui::pos2(inner.right() - 24.0 - hint.chars().count() as f32 * 7.0 - fault_w - t.gap, cy - 10.0),
            egui::vec2(fault_w, 20.0),
        );
        let fault = self.controls.fault;
        let color = fault_color(fault);
        painter.rect_filled(fault_rect, egui::CornerRadius::same(theme::RADIUS_XS), theme::C_SURFACE_ALT);
        painter.rect_stroke(
            fault_rect,
            egui::CornerRadius::same(theme::RADIUS_XS),
            egui::Stroke::new(theme::STROKE_BORDER, color),
            egui::StrokeKind::Inside,
        );
        painter.circle_filled(egui::pos2(fault_rect.min.x + 11.0, cy), 3.5, color);
        painter.text(
            egui::pos2(fault_rect.min.x + 20.0, cy),
            egui::Align2::LEFT_CENTER,
            format!("故障：{}", fault_label(fault)),
            body_font(),
            theme::C_TEXT_SECONDARY,
        );
        painter.text(
            egui::pos2(inner.right(), cy),
            egui::Align2::RIGHT_CENTER,
            hint,
            body_font(),
            theme::C_TEXT_MUTED,
        );
        play_start
    }

    fn reset_params(&mut self) {
        self.source_sigma = 0.70;
        self.source_dose = 30.0;
        self.optics_na = 0.33;
        self.optics_defocus = 0.0;
        self.resist_peb = 5.0;
        self.controls.ray_count = DeviceViewControls::default().ray_count;
        self.controls.seed = DeviceViewControls::default().seed;
        self.controls.fault = 0;
        self.params_dirty = true;
    }
}

fn body_label(text: &str) -> egui::RichText {
    egui::RichText::new(text)
        .size(theme::FONT_BODY)
        .color(theme::C_TEXT_SECONDARY)
}

fn bold_font(size: f32) -> egui::FontId {
    egui::FontId::new(size, egui::FontFamily::Name(theme::FONT_FAMILY_BOLD.into()))
}

fn bold_text(text: &str, size: f32, color: egui::Color32) -> egui::RichText {
    egui::RichText::new(text).font(bold_font(size)).color(color)
}

fn child_ui<'a>(
    ui: &'a mut egui::Ui,
    rect: egui::Rect,
    layout: egui::Layout,
) -> egui::Ui {
    ui.new_child(egui::UiBuilder::new().max_rect(rect).layout(layout))
}

fn draw_frame(ui: &egui::Ui, rect: egui::Rect, fill: egui::Color32, stroke: egui::Color32, radius: u8) {
    let painter = ui.painter();
    painter.rect_filled(rect, egui::CornerRadius::same(radius), fill);
    painter.rect_stroke(
        rect,
        egui::CornerRadius::same(radius),
        egui::Stroke::new(theme::STROKE_BORDER, stroke),
        egui::StrokeKind::Inside,
    );
}

fn group_header(ui: &mut egui::Ui, title: &str) {
    ui.horizontal(|ui| {
        let bar = ui
            .allocate_exact_size(egui::vec2(2.0, 11.0), egui::Sense::hover())
            .0;
        ui.painter().rect_filled(bar, egui::CornerRadius::ZERO, theme::C_PRIMARY);
        ui.label(body_label(title));
    });
    ui.add_space(2.0);
}

fn tick_label(ui: &mut egui::Ui, text: &str) {
    ui.label(
        egui::RichText::new(text)
            .size(theme::FONT_MICRO)
            .font(egui::FontId::new(theme::FONT_MICRO, egui::FontFamily::Monospace))
            .color(theme::C_TEXT_MUTED),
    );
}

fn f64_slider(
    ui: &mut egui::Ui,
    label: &str,
    value: &mut f64,
    range: (f64, f64),
    decimals: usize,
    compact: bool,
    dirty: &mut bool,
) {
    let before = *value;
    let changed = ui
        .add(egui::Slider::new(value, range.0..=range.1).text(label))
        .changed();
    *dirty |= changed && before != *value;
    if !compact {
        tick_label(
            ui,
            &format!("{:.*} ─── {:.*}", decimals, range.0, decimals, range.1),
        );
    }
}

// ---------------------------------------------------------------------------
// PR7-07 右栏绘制小工具：仅消费内核回读与令牌，不含任何示意数值。
// ---------------------------------------------------------------------------

fn body_font() -> egui::FontId {
    egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional)
}

fn draw_capsule(
    painter: &egui::Painter,
    rect: egui::Rect,
    text: &str,
    fill: egui::Color32,
    text_color: egui::Color32,
    stroke: egui::Color32,
    font_size: f32,
) {
    painter.rect_filled(rect, egui::CornerRadius::same(theme::RADIUS_XS), fill);
    painter.rect_stroke(
        rect,
        egui::CornerRadius::same(theme::RADIUS_XS),
        egui::Stroke::new(theme::STROKE_BORDER, stroke),
        egui::StrokeKind::Inside,
    );
    painter.text(
        rect.center(),
        egui::Align2::CENTER_CENTER,
        text,
        egui::FontId::new(font_size, egui::FontFamily::Monospace),
        text_color,
    );
}

fn draw_metric_card(
    painter: &egui::Painter,
    rect: egui::Rect,
    label: &str,
    value: &str,
    unit: &str,
    caption: &str,
    bar: Option<f64>,
    value_color: egui::Color32,
    compact: bool,
) {
    painter.rect_filled(rect, egui::CornerRadius::same(theme::RADIUS_CARD), theme::C_SURFACE_ALT);
    painter.rect_stroke(
        rect,
        egui::CornerRadius::same(theme::RADIUS_CARD),
        egui::Stroke::new(theme::STROKE_BORDER, theme::C_BORDER),
        egui::StrokeKind::Inside,
    );
    painter.text(
        egui::pos2(rect.min.x + 8.0, rect.min.y + (if compact { 13.0 } else { 16.0 })),
        egui::Align2::LEFT_CENTER,
        label,
        body_font(),
        theme::C_TEXT_MUTED,
    );
    let value_size = if compact { theme::FONT_METRIC - 2.0 } else { theme::FONT_METRIC };
    let value_y = rect.min.y + if compact { 40.0 } else { 51.0 };
    let value_x = rect.min.x + 8.0;
    painter.text(
        egui::pos2(value_x, value_y),
        egui::Align2::LEFT_CENTER,
        value,
        egui::FontId::new(value_size, egui::FontFamily::Monospace),
        value_color,
    );
    if !unit.is_empty() {
        let advance = value.chars().count() as f32 * value_size * 0.62;
        painter.text(
            egui::pos2(value_x + advance + 4.0, value_y),
            egui::Align2::LEFT_CENTER,
            unit,
            egui::FontId::new(theme::FONT_MICRO, egui::FontFamily::Monospace),
            theme::C_TEXT_SECONDARY,
        );
    }
    painter.text(
        egui::pos2(rect.min.x + 8.0, rect.min.y + if compact { 64.0 } else { 80.0 }),
        egui::Align2::LEFT_CENTER,
        caption,
        body_font(),
        theme::C_TEXT_MUTED,
    );
    if let Some(ratio) = bar {
        let track = egui::Rect::from_min_size(
            egui::pos2(rect.min.x + 8.0, rect.max.y - 6.0),
            egui::vec2(rect.width() - 16.0, 3.0),
        );
        painter.rect_filled(track, egui::CornerRadius::ZERO, theme::C_BORDER);
        painter.rect_filled(
            egui::Rect::from_min_size(track.min, egui::vec2(track.width() * ratio.clamp(0.0, 1.0) as f32, 3.0)),
            egui::CornerRadius::ZERO,
            theme::C_PRIMARY,
        );
    }
}

fn draw_ray_distribution(painter: &egui::Painter, x: f32, width: f32, y: f32, totals: &RayTotals) {
    painter.text(
        egui::pos2(x, y + 8.0),
        egui::Align2::LEFT_CENTER,
        "光线去向",
        bold_font(theme::FONT_TITLE),
        theme::C_TEXT,
    );
    let bar = egui::Rect::from_min_size(egui::pos2(x, y + 20.0), egui::vec2(width, 6.0));
    painter.rect_filled(bar, egui::CornerRadius::ZERO, theme::C_BORDER);
    let entries = [
        (totals.wafer_hit, theme::C_RAY_HIT, "晶圆命中"),
        (totals.mask_absorbed, theme::C_RAY_ABSORBED, "掩模吸收"),
        (totals.missed, theme::C_RAY_MISSED, "未收集"),
    ];
    let mut cursor = bar.min.x;
    for (count, color, _) in entries {
        if totals.total == 0 {
            break;
        }
        let w = bar.width() * count as f32 / totals.total as f32;
        if w > 0.0 {
            painter.rect_filled(
                egui::Rect::from_min_size(egui::pos2(cursor, bar.min.y), egui::vec2(w, 6.0)),
                egui::CornerRadius::ZERO,
                color,
            );
            cursor += w;
        }
    }
    for (index, (count, color, label)) in entries.iter().enumerate() {
        let row_y = y + 40.0 + index as f32 * 18.0;
        painter.rect_filled(
            egui::Rect::from_min_size(egui::pos2(x, row_y - 2.0), egui::vec2(10.0, 4.0)),
            egui::CornerRadius::ZERO,
            *color,
        );
        painter.text(
            egui::pos2(x + 16.0, row_y),
            egui::Align2::LEFT_CENTER,
            *label,
            body_font(),
            theme::C_TEXT_SECONDARY,
        );
        painter.text(
            egui::pos2(x + width, row_y),
            egui::Align2::RIGHT_CENTER,
            count.to_string(),
            egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Monospace),
            theme::C_TEXT,
        );
    }
}

fn draw_animation(
    painter: &egui::Painter,
    x: f32,
    width: f32,
    y: f32,
    anim: Option<AnimationSnapshot>,
) {
    painter.text(
        egui::pos2(x, y + 8.0),
        egui::Align2::LEFT_CENTER,
        "动画",
        bold_font(theme::FONT_TITLE),
        theme::C_TEXT,
    );
    let rows = [
        ("锡滴 Z", anim.as_ref().map(|a| a.droplet_z.as_str()).unwrap_or("--")),
        ("激光相位", anim.as_ref().map(|a| a.laser_phase.as_str()).unwrap_or("--")),
    ];
    for (index, (label, value)) in rows.iter().enumerate() {
        let row_y = y + 30.0 + index as f32 * 18.0;
        painter.text(egui::pos2(x, row_y), egui::Align2::LEFT_CENTER, *label, body_font(), theme::C_TEXT_MUTED);
        painter.text(
            egui::pos2(x + width, row_y),
            egui::Align2::RIGHT_CENTER,
            *value,
            egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Monospace),
            theme::C_TEXT_SECONDARY,
        );
    }
    let pulse = anim.as_ref().map(|a| a.laser_pulse).unwrap_or("--");
    let pulse_y = y + 66.0;
    painter.text(egui::pos2(x, pulse_y), egui::Align2::LEFT_CENTER, "激光脉冲", body_font(), theme::C_TEXT_MUTED);
    draw_capsule(
        painter,
        egui::Rect::from_min_size(egui::pos2(x + width - 46.0, pulse_y - 9.0), egui::vec2(46.0, 18.0)),
        pulse,
        theme::C_SURFACE_ALT,
        theme::C_TEXT_SECONDARY,
        theme::C_BORDER_STRONG,
        theme::FONT_BODY,
    );
    let fault = anim.as_ref().map(|a| a.fault).unwrap_or("--");
    let fault_index = anim.as_ref().map(|a| a.fault_index).unwrap_or(0);
    let fault_y = y + 88.0;
    painter.text(egui::pos2(x, fault_y), egui::Align2::LEFT_CENTER, "当前故障", body_font(), theme::C_TEXT_MUTED);
    draw_capsule(
        painter,
        egui::Rect::from_min_size(egui::pos2(x + width - 86.0, fault_y - 9.0), egui::vec2(86.0, 18.0)),
        fault,
        theme::mix_color(theme::C_SURFACE, fault_color(fault_index), 0.10),
        fault_color(fault_index),
        fault_color(fault_index),
        theme::FONT_BODY,
    );
}

fn draw_pick_readback(
    ui: &mut egui::Ui,
    x: f32,
    _width: f32,
    y: f32,
    picked: Option<&Pick>,
    compact: bool,
) -> bool {
    let painter = ui.painter();
    painter.text(
        egui::pos2(x, y + 8.0),
        egui::Align2::LEFT_CENTER,
        "选中回读",
        bold_font(theme::FONT_TITLE),
        theme::C_TEXT,
    );
    match picked {
        Some(pick) => {
            let text = format_pick(pick);
            for (index, (line, color)) in [
                (text.id_component.as_str(), theme::C_PRIMARY),
                (text.x.as_str(), theme::C_TEXT_SECONDARY),
                (text.z.as_str(), theme::C_TEXT_SECONDARY),
                (text.intensity.as_str(), theme::C_TEXT_SECONDARY),
            ]
            .iter()
            .enumerate()
            {
                painter.text(
                    egui::pos2(x, y + 30.0 + index as f32 * 17.0),
                    egui::Align2::LEFT_CENTER,
                    *line,
                    body_font(),
                    *color,
                );
            }
            let button = egui::Rect::from_min_size(
                egui::pos2(x, y + 104.0),
                egui::vec2(64.0, if compact { 22.0 } else { 26.0 }),
            );
            ui.put(button, egui::Button::new("清除")).clicked()
        }
        None => {
            for (index, line) in EMPTY_PICK_LINES.iter().enumerate() {
                painter.text(
                    egui::pos2(x, y + 32.0 + index as f32 * 18.0),
                    egui::Align2::LEFT_CENTER,
                    *line,
                    body_font(),
                    theme::C_TEXT_MUTED,
                );
            }
            false
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::panels::device_view::{device_view_request_json, parse_device_view_json, FAULT_OPTIONS};

    #[test]
    fn layout_regions_match_1920_frozen_sizes() {
        let r = regions_for_window(1920.0, 1080.0);
        assert_eq!(r.top.width(), 1896.0);
        assert_eq!(r.top.height(), 56.0);
        assert_eq!(r.left.width(), 272.0);
        assert_eq!(r.left.height(), 920.0);
        assert_eq!(r.right.width(), 288.0);
        assert_eq!(r.canvas.width(), 1312.0);
        assert_eq!(r.canvas.height(), 920.0);
        assert_eq!(r.canvas_header.height(), 44.0);
        assert_eq!(r.canvas_footer.height(), 64.0);
        assert_eq!(r.bottom.height(), 56.0);
        assert!((r.canvas_drawing.height() - 812.0).abs() < 1e-4);
    }

    #[test]
    fn layout_regions_match_1366_frozen_sizes() {
        let r = regions_for_window(1366.0, 768.0);
        assert_eq!(r.top.width(), 1346.0);
        assert_eq!(r.top.height(), 52.0);
        assert_eq!(r.left.width(), 208.0);
        assert_eq!(r.left.height(), 628.0);
        assert_eq!(r.right.width(), 216.0);
        assert_eq!(r.canvas.width(), 906.0);
        assert_eq!(r.canvas.height(), 628.0);
        assert_eq!(r.canvas_header.height(), 40.0);
        assert_eq!(r.canvas_footer.height(), 64.0);
        assert_eq!(r.bottom.height(), 52.0);
        assert!((r.canvas_drawing.height() - 524.0).abs() < 1e-4);
    }

    #[test]
    fn canvas_occupies_required_width_and_height() {
        for (w, h) in [(1920.0, 1080.0), (1366.0, 768.0)] {
            let r = regions_for_window(w, h);
            assert!(r.canvas.width() / w >= 0.60, "画布宽度不足 60%");
            assert!(r.canvas.height() / h >= 0.55, "画布高度不足 55%");
        }
    }

    #[test]
    fn redline_badge_and_footer_exist_in_workbench() {
        assert_eq!(theme::BADGE_2D, "2D 前视图 XZ / 教学单位 du·tu / 教学级 L0 · 非工程级");
        assert_eq!(theme::CANVAS_FOOTER_LINES.len(), 3);
        assert!(theme::CANVAS_FOOTER_LINES.iter().all(|line| !theme::contains_forbidden_phrase(line)));
        assert!(!theme::contains_forbidden_phrase("教学示意"));
        assert!(theme::contains_forbidden_phrase("工程级精度"));
    }

    #[test]
    fn default_controls_are_in_teaching_ranges() {
        let app = WorkbenchApp::default();
        assert!(app.source_sigma >= SIGMA_RANGE.0 && app.source_sigma <= SIGMA_RANGE.1);
        assert!(app.source_dose >= DOSE_RANGE.0 && app.source_dose <= DOSE_RANGE.1);
        assert!(app.optics_na >= NA_RANGE.0 && app.optics_na <= NA_RANGE.1);
        assert!(app.optics_defocus >= DEFOCUS_RANGE.0 && app.optics_defocus <= DEFOCUS_RANGE.1);
        assert!(app.resist_peb >= PEB_RANGE.0 && app.resist_peb <= PEB_RANGE.1);
        assert!(app.controls.ray_count >= RAY_COUNT_RANGE.0);
        assert!(app.controls.ray_count <= RAY_COUNT_RANGE.1);
        assert_eq!(app.controls.fault, 0);
        assert_eq!(app.controls.seed, 1);
        assert!(device_view_request_json(&app.controls, None).is_ok());
    }

    #[test]
    fn fault_five_options_map_to_frozen_enum() {
        assert_eq!(FAULT_LABELS.len(), 5);
        assert_eq!(FAULT_OPTIONS.len(), 5);
        for (index, option) in FAULT_OPTIONS.iter().enumerate() {
            assert_eq!(fault_index(option), index);
            assert!(!fault_label(index).is_empty());
        }
        assert_eq!(fault_label(fault_index("combined")), "组合故障");
        assert_eq!(fault_label(99), FAULT_LABELS[0]);
    }

    #[test]
    fn left_content_estimate_fits_1366_panel() {
        let h = left_content_estimate(theme::LAYOUT_1366);
        assert!((h - 564.0).abs() < 1e-4, "1366 实测高度应为 564，实际 {}", h);
        assert!(h <= regions_for_window(1366.0, 768.0).left.height());
        assert!(left_content_estimate(theme::LAYOUT_1920) <= regions_for_window(1920.0, 1080.0).left.height());
    }

    #[test]
    fn error_state_keeps_previous_frame() {
        let mut app = WorkbenchApp::default();
        app.set_data(crate::panels::device_view::parse_device_view_json(include_str!(concat!(
            env!("CARGO_MANIFEST_DIR"),
            "/../data/examples/cli_outputs/device_view_default.json"
        ))).expect("默认归档必须可解析"));
        app.set_error("device_view 作业失败：测试".to_string());
        assert!(app.device_data.is_some());
        assert!(app.error.is_some());
        assert!(!app.playback.playing);
    }

    #[test]
    fn workbench_local_params_are_submitted_as_kernel_config() {
        let mut app = WorkbenchApp::default();
        app.source_sigma = 0.42;
        app.source_dose = 55.0;
        app.optics_na = 0.41;
        app.optics_defocus = -12.5;
        app.resist_peb = 7.5;
        let config = app.config_value();
        assert_eq!(config["source"]["sigma"], 0.42);
        assert_eq!(config["source"]["dose"], 55.0);
        assert_eq!(config["optics"]["na"], 0.41);
        assert_eq!(config["optics"]["defocus"], -12.5);
        assert_eq!(config["resist"]["peb"]["diffusion_nm"], 7.5);
        let request = device_view_request_json(&app.controls, Some(&config)).unwrap();
        let document: serde_json::Value = serde_json::from_str(&request).unwrap();
        assert_eq!(document["config"]["source"]["sigma"], 0.42);
    }

    #[test]
    fn picked_readback_starts_empty_and_clears() {
        let mut app = WorkbenchApp::default();
        assert!(app.picked().is_none());
        app.canvas.clear_picked();
        assert!(app.picked().is_none());
    }

    fn fixture_data() -> DeviceViewData {
        parse_device_view_json(include_str!(concat!(
            env!("CARGO_MANIFEST_DIR"),
            "/../data/examples/cli_outputs/device_view_default.json"
        )))
        .expect("默认归档必须可解析")
    }

    #[test]
    fn metric_cards_format_kernel_values_and_adversarial_numbers() {
        let mut data = fixture_data();
        let snapshot = metric_snapshot(&data);
        assert_eq!(snapshot.hit_rate, "85.7%");
        assert_eq!(snapshot.ray_fraction, "18 / 21 条");
        assert_eq!(snapshot.uniformity, "0.889");
        assert_eq!(snapshot.uniformity_range, "0.00–1.00");
        assert!((snapshot.hit_bar - data.metrics.throughput).abs() < 1e-9);
        assert!((snapshot.uniformity_bar - data.metrics.uniformity).abs() < 1e-9);

        // 对抗样例：0.5 / 1.85 必须显示为 50% / +1.85 du，不是设计稿示意数字。
        data.animation.intensity_factor = 0.5;
        data.animation.stage_offset_x_du = 1.85;
        let adversarial = metric_snapshot(&data);
        assert_eq!(adversarial.intensity_factor, "0.50");
        assert_eq!(adversarial.intensity_percent, "50%");
        assert_eq!(adversarial.stage_offset, "+1.85 du");
        assert!(!adversarial.stage_offset.contains("12.0"));
        assert!(!adversarial.intensity_factor.contains("0.733"));
        assert_eq!(technical_line(Some(&data)), "teaching_v0.1 · 2D XZ");
        assert_eq!(format_signed_du(-0.001), "+0.00 du");
    }

    #[test]
    fn fault_labels_cover_five_enums_without_exposing_wire_names() {
        assert_eq!(FAULT_OPTIONS.len(), FAULT_LABELS.len());
        for (wire, chinese) in FAULT_OPTIONS.iter().zip(FAULT_LABELS.iter()) {
            assert_eq!(fault_chinese(wire), *chinese);
            assert!(!chinese.contains('_'));
            assert!(!chinese.chars().any(|c| c.is_ascii_alphabetic()));
            assert!(!theme::contains_forbidden_phrase(chinese));
        }
        assert_eq!(fault_chinese("unknown"), "无故障");
        let mut data = fixture_data();
        data.animation.fault = "contamination_spike".to_string();
        let anim = animation_snapshot(&data);
        assert_eq!(anim.fault, "污染突增");
        assert_eq!(fault_color(anim.fault_index), theme::C_VIZ_MASK);
        assert_eq!(fault_color(4), theme::C_DANGER);
    }

    #[test]
    fn three_states_and_error_keeps_previous_frame() {
        let mut app = WorkbenchApp::default();
        assert_eq!(app.state(), WorkbenchState::Empty);
        app.set_data(fixture_data());
        assert_eq!(app.state(), WorkbenchState::Ready);
        app.mark_submitted();
        assert_eq!(app.state(), WorkbenchState::Computing);
        assert!(app.needs_continuous_repaint());
        app.set_error("device_view 作业失败：测试".to_string());
        assert_eq!(app.state(), WorkbenchState::Error);
        assert!(app.device_data.is_some());
        assert!(!app.needs_continuous_repaint());
        assert!(!app.playback.playing);
        assert_eq!(format_device_view_error(&app.error.clone().unwrap()), "device_view 失败：测试");
    }

    #[test]
    fn pick_readback_formats_all_four_fields() {
        let pick = Pick {
            ray_id: 10,
            component: "wafer".to_string(),
            x: 95.0,
            z: -63.0,
            intensity: 0.4438,
        };
        let text = format_pick(&pick);
        assert_eq!(text.id_component, "ray #10 · wafer");
        assert_eq!(text.x, "x 95.00 du");
        assert_eq!(text.z, "z -63.00 du");
        assert_eq!(text.intensity, "intensity 0.4438");
        assert_eq!(EMPTY_PICK_LINES.len(), 2);
        assert!(EMPTY_PICK_LINES.iter().all(|line| !theme::contains_forbidden_phrase(line)));
    }

    #[test]
    fn fade_progress_boundaries_do_not_flash() {
        assert_eq!(fade_progress(1.0, Some(1.0)), 0.0);
        let mid = fade_progress(1.075, Some(1.0));
        assert!(mid > 0.0 && mid < 1.0, "150ms 淡入中间值应连续，实际 {}", mid);
        assert_eq!(fade_progress(1.15, Some(1.0)), 1.0);
        assert_eq!(fade_progress(2.0, Some(1.0)), 1.0);
        assert_eq!(fade_progress(0.9, Some(1.0)), 1.0, "时间倒退直接给终值，避免闪烁");
        assert_eq!(fade_color(1.0, Some(1.0), theme::C_TEXT_MUTED, theme::C_TEXT), theme::C_TEXT_MUTED);
        assert_eq!(fade_color(1.15, Some(1.0), theme::C_TEXT_MUTED, theme::C_TEXT), theme::C_TEXT);
        assert_eq!(fade_progress(5.0, None), 1.0);
    }

    #[test]
    fn ray_totals_follow_kernel_terminated_reason() {
        let data = fixture_data();
        let totals = ray_totals(&data);
        assert_eq!(totals.wafer_hit, 18);
        assert_eq!(totals.mask_absorbed, 1);
        assert_eq!(totals.missed, 2);
        assert_eq!(totals.total, data.rays.len());
        assert_eq!(
            totals.wafer_hit + totals.mask_absorbed + totals.missed,
            totals.total
        );
    }

    #[test]
    fn timeline_range_and_playback_step_stay_teaching_units() {
        assert_eq!(DEFAULT_STEP_TU, 0.25);
        assert_eq!(timeline_upper(false, 12.0), 10.0);
        assert_eq!(timeline_upper(true, 12.5), 14.5);
        let mut app = WorkbenchApp::default();
        app.controls.time_tu = 1.0;
        app.playback.toggle();
        app.mark_submitted();
        let next = app.take_next_playback().expect("播放中应推进下一帧");
        assert_eq!(next.time_tu, 1.25);
        app.controls.time_tu = 9.9;
        app.mark_submitted();
        assert_eq!(app.take_next_playback().unwrap().time_tu, 0.0, "超过 10 tu 回到起点");
    }

    #[test]
    fn run_info_is_client_measured_and_honest() {
        let data = fixture_data();
        let info = run_info(&data, true, false, Some(0.8));
        assert_eq!(info[0], "内核 已就绪");
        assert_eq!(info[1], "队列 空闲");
        assert_eq!(info[2], "本次 21 条 · 0.8 ms（客户端量测）");
        assert_eq!(run_info(&data, false, true, None)[1], "队列 在途");
        assert_eq!(INTENSITY_TOOLTIP, "教学相对值，非功率/反射率");
        assert!(!theme::contains_forbidden_phrase(INTENSITY_TOOLTIP));
    }
}
