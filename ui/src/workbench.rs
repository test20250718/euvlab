//! PR7-05：启动即工作台的外壳（顶栏 / 左参数 / 中央画布占位 / 右指标占位 / 底时间轴）。
//!
//! 本卡只做骨架与两档布局；画布绘制由 PR7-06 填，指标与时间轴细节由 PR7-07 填。
//! 不修改 `panels/device_view.rs` 的绘图逻辑；作业提交继续走 main.rs 的
//! `submit_device_view_job` 与 `WorkerEvent::Completed` 路径。

#![allow(dead_code)]

use crate::panels::device_view::{
    fault_index, DeviceViewControls, DeviceViewData, Pick, Playback, DEFAULT_STEP_TU,
};
use crate::panels::workbench_canvas::{CanvasAction, CanvasState};
use crate::theme;
use eframe::egui;
use serde_json::json;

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
        self.playback.note_submitted();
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
        let picked = self.picked().cloned();
        let inner = rect.expand(-t.panel_pad);
        let mut ui = child_ui(ui, inner, egui::Layout::top_down(egui::Align::LEFT));
        ui.label(bold_text("实时指标", theme::FONT_TITLE, theme::C_TEXT));
        if let Some(error) = &self.error {
            ui.colored_label(theme::C_DANGER, format!("错误：{}", error));
        }
        ui.add_space(t.card_gap);
        for row in 0..2 {
            ui.horizontal(|ui| {
                for col in 0..2 {
                    let label = match (row, col) {
                        (0, 0) => "命中率",
                        (0, 1) => "均匀度",
                        (1, 0) => "强度因子",
                        _ => "平台偏移",
                    };
                    let _ = (label, col);
                    ui.add(
                        egui::Button::new(
                            egui::RichText::new(format!("{}  --", label))
                                .size(theme::FONT_BODY)
                                .color(theme::C_TEXT_MUTED),
                        )
                        .fill(theme::C_SURFACE_ALT)
                        .stroke(egui::Stroke::new(theme::STROKE_BORDER, theme::C_BORDER))
                        .min_size(egui::vec2(
                            (inner.width() - t.card_gap) * 0.5,
                            if t == theme::LAYOUT_1920 { 112.0 } else { 88.0 },
                        )),
                    );
                    if col == 0 {
                        ui.add_space(t.card_gap);
                    }
                }
            });
            ui.add_space(t.card_gap);
        }
        ui.label(
            egui::RichText::new("详细指标由 PR7-07 补全；数值以内核返回为准")
                .size(theme::FONT_BODY)
                .color(theme::C_TEXT_MUTED),
        );
        ui.add_space(t.card_gap);
        ui.label(bold_text("选中回读", theme::FONT_TITLE, theme::C_TEXT));
        match picked {
            Some(pick) => {
                ui.label(
                    egui::RichText::new(format!(
                        "ray #{} · {}",
                        pick.ray_id, pick.component
                    ))
                    .size(theme::FONT_BODY)
                    .color(theme::C_PRIMARY),
                );
                ui.label(
                    egui::RichText::new(format!(
                        "x {:.2} du · z {:.2} du",
                        pick.x, pick.z
                    ))
                    .size(theme::FONT_BODY)
                    .color(theme::C_TEXT_SECONDARY),
                );
                ui.label(
                    egui::RichText::new(format!("intensity {:.4}", pick.intensity))
                        .size(theme::FONT_BODY)
                        .color(theme::C_TEXT_SECONDARY),
                );
                if ui.button("清除").clicked() {
                    self.canvas.clear_picked();
                }
            }
            None => {
                ui.label(
                    egui::RichText::new("点击光线顶点或命中点")
                        .size(theme::FONT_BODY)
                        .color(theme::C_TEXT_MUTED),
                );
                ui.label(
                    egui::RichText::new("读取 ray_id / component / 坐标 / 强度")
                        .size(theme::FONT_BODY)
                        .color(theme::C_TEXT_MUTED),
                );
            }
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
        let mut ui = child_ui(ui, inner, egui::Layout::left_to_right(egui::Align::Center));
        let mut play_start = false;
        let play_text = if self.playback.playing { "暂停" } else { "播放" };
        if ui
            .add(
                egui::Button::new(play_text)
                    .fill(theme::C_PRIMARY)
                    .stroke(egui::Stroke::new(theme::STROKE_BORDER, theme::C_PRIMARY))
                    .min_size(egui::vec2(66.0, 28.0)),
            )
            .clicked()
        {
            play_start = self.toggle_playback();
        }
        ui.add_space(t.gap);
        let before = self.controls.time_tu;
        let changed = ui
            .add(
                egui::Slider::new(&mut self.controls.time_tu, TIMELINE_RANGE.0..=TIMELINE_RANGE.1)
                    .text("时间")
                    .suffix(" tu"),
            )
            .changed();
        self.params_dirty |= changed && before != self.controls.time_tu;
        ui.add_space(t.gap);
        ui.label(
            egui::RichText::new(format!("故障：{}", fault_label(self.controls.fault)))
                .size(theme::FONT_BODY)
                .color(theme::C_TEXT_SECONDARY),
        );
        ui.add_space(t.gap);
        ui.label(
            egui::RichText::new(if compact {
                "Ctrl+滚轮缩放"
            } else {
                "拖拽平移 · Ctrl+滚轮缩放 · 点击回读"
            })
            .size(theme::FONT_BODY)
            .color(theme::C_TEXT_MUTED),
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

#[cfg(test)]
mod tests {
    use super::*;
    use crate::panels::device_view::{device_view_request_json, FAULT_OPTIONS};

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
}
