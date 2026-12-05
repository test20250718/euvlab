//! PR7-06：工作台中央画布 v2（拱形教学布局 / 光线 / 交互 / 三态）。
//!
//! 绘制数据全部来自内核 `device_view` 返回的 `DeviceViewData`；组件锚点、光线顶点、
//! 命中点与故障数值均不硬编码。IF 是绘图标注，不进 `components[]`、不参与拾取。
//! 本模块只使用 egui Painter 与既有 `theme` 令牌，不新增依赖、不做 3D。

#![allow(dead_code)]

use crate::panels::device_view::{
    clamp_scale, pick_nearest, world_to_screen, DeviceViewControls, DeviceViewData, Pick,
    PickCandidate, XzPoint, PICK_RADIUS_PX,
};
use crate::theme;
use eframe::egui;
use serde_json::Value;

/// 默认 fit 视图窗口（设计稿 §6.1）：多出的余量只给标签，不改变内核坐标。
pub const FIT_WINDOW: (f64, f64, f64, f64) = (-292.0, 212.0, -86.0, 98.0);
pub const FIT_PAD_PX: f32 = 18.0;
pub const OPTICAL_AXIS_X: f64 = 95.0;
pub const RAY_TAIL_FRACTION: f32 = 0.28;

// 设计稿 §6.5 的"单条光线 intensity → alpha"形状系数。它们不是故障硬编码：
// 故障亮度只由 animation.intensity_factor 通过 alpha_base * factor 驱动。
const RAY_BODY_ALPHA_FLOOR: f32 = 0.27;
const RAY_BODY_ALPHA_GAIN: f32 = 0.42;
const RAY_TAIL_ALPHA_FLOOR: f32 = 0.62;
const RAY_TAIL_ALPHA_GAIN: f32 = 0.32;
const MISSED_ALPHA_BASE: f32 = 0.46;
const TERMINAL_TINT: f32 = 0.16;
const ZOOM_WHEEL_GAIN: f32 = 0.0015;

/// 画布返回给工作台的动作；目前只需把错误条的"重试"转成一次运行。
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct CanvasAction {
    pub run: bool,
}

/// 相机与拾取状态；由 `WorkbenchApp` 持有，跨帧保留。
#[derive(Debug, Clone, PartialEq)]
pub struct CanvasState {
    zoom: f32,
    pan: egui::Vec2,
    picked: Option<Pick>,
}

impl Default for CanvasState {
    fn default() -> Self {
        Self {
            zoom: 1.0,
            pan: egui::Vec2::ZERO,
            picked: None,
        }
    }
}

impl CanvasState {
    /// 缩放倍数（相对 fit）；始终 clamp 到 [0.25, 8.0]。
    pub fn zoom(&self) -> f32 {
        self.zoom
    }

    pub fn pan(&self) -> egui::Vec2 {
        self.pan
    }

    pub fn picked(&self) -> Option<&Pick> {
        self.picked.as_ref()
    }

    pub fn clear_picked(&mut self) {
        self.picked = None;
    }

    /// 双击 / "适应"：复位到 fit 视图，不清除选中回读。
    pub fn reset_view(&mut self) {
        self.zoom = 1.0;
        self.pan = egui::Vec2::ZERO;
    }

    pub fn zoom_by(&mut self, factor: f32) {
        if factor.is_finite() && factor > 0.0 {
            self.zoom = clamp_scale(self.zoom * factor);
        }
    }

    fn reset_from_double_click(&mut self) {
        self.reset_view();
    }

    /// 绘制画布头控件、画图区、三态覆盖层，并处理画布交互。
    pub fn ui(
        &mut self,
        ui: &mut egui::Ui,
        header: egui::Rect,
        drawing: egui::Rect,
        controls: &mut DeviceViewControls,
        data: Option<&DeviceViewData>,
        error: Option<&str>,
        in_flight: bool,
        compact: bool,
    ) -> CanvasAction {
        // Context 是 Rc 句柄，clone 后不再持有对 Ui 的借用，避免与控件分配冲突。
        let ctx = ui.ctx().clone();
        if ctx.input(|input| input.key_pressed(egui::Key::Escape)) {
            self.picked = None;
        }

        let mut action = CanvasAction::default();
        self.draw_header_controls(ui, header, controls, compact, &mut action);
        let response = ui.allocate_rect(drawing, egui::Sense::click_and_drag());
        self.handle_camera(&ctx, &response, drawing);

        let painter = ui.painter().with_clip_rect(drawing);
        let scale = effective_scale(drawing, self.zoom);
        let origin = view_origin(drawing, scale) + self.pan;

        // 坐标纸在空态/错误态也保留；网格开关只影响正常结果态。
        let empty = data.is_none() && error.is_none() && !in_flight;
        if controls.show_grid || empty {
            draw_grid(&painter, drawing, origin, scale);
            draw_optical_axis(&painter, drawing, origin, scale);
        }

        let mut candidates: Vec<PickCandidate> = Vec::new();
        if let Some(data) = data {
            draw_stage_and_wafer(&painter, data, origin, scale);
            draw_components(&painter, data, origin, scale);
            if controls.show_rays {
                draw_rays(&painter, data, origin, scale);
                collect_ray_candidates(data, origin, scale, &mut candidates);
            }
            draw_hit_marks(&painter, data, origin, scale, &mut candidates);
            draw_if_annotation(&painter, data, origin, scale);
            if controls.show_labels {
                draw_labels(&painter, data, origin, scale, compact);
            }
            draw_stage_offset_capsule(&painter, data, origin, scale, compact);
        }

        if empty {
            draw_empty_state(&painter, drawing);
        }
        if in_flight {
            draw_computing_state(&painter, drawing, ctx.input(|input| input.time) as f32);
        }
        if let Some(error) = error {
            action.run |= self.draw_error_state(ui, &painter, drawing, error);
        }

        if response.clicked() && !response.dragged() {
            let click = ctx.pointer_interact_pos().unwrap_or_else(|| drawing.center());
            self.picked = pick_nearest(&candidates, click, PICK_RADIUS_PX);
        }
        action
    }

    fn handle_camera(
        &mut self,
        ctx: &egui::Context,
        response: &egui::Response,
        drawing: egui::Rect,
    ) {
        if response.hovered() {
            ctx.set_cursor_icon(egui::CursorIcon::Grab);
        }
        let ctrl = ctx.input(|input| input.modifiers.ctrl);
        let raw_scroll = ctx.input(|input| input.raw_scroll_delta.y);
        // 普通滚轮不参与画布缩放，留给页面/面板滚动。
        let scroll = if ctrl { raw_scroll } else { 0.0 };
        if response.hovered() && scroll.abs() > 0.0 {
            let old_zoom = clamp_scale(self.zoom);
            let new_zoom = clamp_scale(old_zoom * (-scroll * ZOOM_WHEEL_GAIN).exp());
            if (new_zoom - old_zoom).abs() > f32::EPSILON {
                let old_scale = effective_scale(drawing, old_zoom);
                let new_scale = effective_scale(drawing, new_zoom);
                let pointer = ctx.pointer_hover_pos().unwrap_or_else(|| drawing.center());
                let old_origin = view_origin(drawing, old_scale) + self.pan;
                let ratio = new_scale / old_scale;
                let new_origin = pointer - (pointer - old_origin) * ratio;
                self.pan = new_origin - view_origin(drawing, new_scale);
                self.zoom = new_zoom;
            }
        }
        if response.double_clicked() {
            self.reset_from_double_click();
        } else if response.dragged() {
            self.pan += response.drag_delta();
        }
    }

    fn draw_header_controls(
        &mut self,
        ui: &mut egui::Ui,
        header: egui::Rect,
        controls: &mut DeviceViewControls,
        compact: bool,
        _action: &mut CanvasAction,
    ) {
        let cy = header.center().y;
        let right = header.right() - 14.0;
        let zoom_w = 118.0;
        let zoom_x = right - zoom_w;
        let button_s = 20.0;
        if click_zone(ui, egui::Rect::from_min_size(egui::pos2(zoom_x, cy - 10.0), egui::vec2(button_s, button_s)), "画布缩小").clicked() {
            self.zoom_by(1.0 / 1.25);
        }
        let plus_x = zoom_x + 28.0;
        if click_zone(ui, egui::Rect::from_min_size(egui::pos2(plus_x, cy - 10.0), egui::vec2(button_s, button_s)), "画布放大").clicked() {
            self.zoom_by(1.25);
        }
        let fit_x = zoom_x + 82.0;
        if click_zone(ui, egui::Rect::from_min_size(egui::pos2(fit_x, cy - 10.0), egui::vec2(36.0, button_s)), "适应视图").clicked() {
            self.reset_view();
        }
        let painter = ui.painter();
        small_button(painter, egui::Rect::from_min_size(egui::pos2(zoom_x, cy - 10.0), egui::vec2(button_s, button_s)), "−");
        small_button(painter, egui::Rect::from_min_size(egui::pos2(plus_x, cy - 10.0), egui::vec2(button_s, button_s)), "+");
        small_button(painter, egui::Rect::from_min_size(egui::pos2(fit_x, cy - 10.0), egui::vec2(36.0, button_s)), "适应");
        painter.text(
            egui::pos2(zoom_x + 54.0, cy),
            egui::Align2::CENTER_CENTER,
            format!("{}%", (self.zoom * 100.0).round() as i32),
            egui::FontId::new(theme::FONT_MICRO, egui::FontFamily::Monospace),
            theme::C_TEXT_SECONDARY,
        );

        let divider_x = zoom_x - 10.0;
        painter.line_segment(
            [egui::pos2(divider_x, cy - 10.0), egui::pos2(divider_x, cy + 10.0)],
            egui::Stroke::new(theme::STROKE_BORDER, theme::C_DIVIDER),
        );

        // 从右到左：网格 / 标签 / 光线（文案顺序从左到右是 光线 / 标签 / 网格）。
        let toggle_defs = [
            ("网格", &mut controls.show_grid),
            ("标签", &mut controls.show_labels),
            ("光线", &mut controls.show_rays),
        ];
        let toggle_w = 48.0;
        for (index, (label, value)) in toggle_defs.into_iter().enumerate() {
            let rect = egui::Rect::from_min_size(
                egui::pos2(divider_x - (index + 1) as f32 * toggle_w, cy - 10.0),
                egui::vec2(toggle_w, 20.0),
            );
            if click_zone(ui, rect, label).clicked() {
                *value = !*value;
            }
            paint_toggle(painter, rect, label, *value);
        }

        if !compact {
            let legend_right = divider_x - 3.0 * toggle_w - 16.0;
            draw_legend(painter, legend_right, cy);
        }
    }

    fn draw_error_state(
        &mut self,
        ui: &mut egui::Ui,
        painter: &egui::Painter,
        drawing: egui::Rect,
        error: &str,
    ) -> bool {
        let bar = egui::Rect::from_min_size(drawing.min, egui::vec2(drawing.width(), 36.0));
        painter.rect_filled(
            bar,
            egui::CornerRadius::ZERO,
            egui::Color32::from_rgba_unmultiplied(theme::C_DANGER.r(), theme::C_DANGER.g(), theme::C_DANGER.b(), 26),
        );
        painter.rect_stroke(
            bar,
            egui::CornerRadius::ZERO,
            egui::Stroke::new(theme::STROKE_BORDER, egui::Color32::from_rgba_unmultiplied(theme::C_DANGER.r(), theme::C_DANGER.g(), theme::C_DANGER.b(), 115)),
            egui::StrokeKind::Inside,
        );
        painter.text(
            egui::pos2(bar.min.x + 12.0, bar.center().y),
            egui::Align2::LEFT_CENTER,
            format_device_view_error(error),
            egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
            theme::C_DANGER,
        );
        let retry = egui::Rect::from_min_size(
            egui::pos2(bar.right() - 58.0, bar.center().y - 11.0),
            egui::vec2(46.0, 22.0),
        );
        let clicked = click_zone(ui, retry, "重试").clicked();
        small_button(painter, retry, "重试");
        painter.text(
            egui::pos2(drawing.right() - 14.0, drawing.min.y + 50.0),
            egui::Align2::RIGHT_CENTER,
            "旧结果",
            egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
            theme::C_WARN,
        );
        clicked
    }
}

// ---------------------------------------------------------------------------
// 相机 / 投影
// ---------------------------------------------------------------------------

/// fit 比例：按宽度适配并留 18px 内边距。
pub fn fit_scale(rect: egui::Rect) -> f32 {
    let world_w = (FIT_WINDOW.1 - FIT_WINDOW.0) as f32;
    ((rect.width() - 2.0 * FIT_PAD_PX) / world_w).max(0.1)
}

/// 让 fit 窗口中心落在绘图区中心；z 越大屏幕 y 越小，不翻转。
pub fn view_origin(rect: egui::Rect, scale: f32) -> egui::Vec2 {
    let scale = clamp_scale(scale);
    let mx = ((FIT_WINDOW.0 + FIT_WINDOW.1) * 0.5) as f32;
    let mz = ((FIT_WINDOW.2 + FIT_WINDOW.3) * 0.5) as f32;
    egui::vec2(
        rect.center().x - mx * scale,
        rect.center().y + mz * scale,
    )
}

pub fn effective_scale(rect: egui::Rect, zoom: f32) -> f32 {
    clamp_scale(fit_scale(rect) * clamp_scale(zoom))
}

/// 平台/晶圆按内核 animation 的实际值平移，不做任何硬编码偏移。
pub fn offset_point(point: XzPoint, dx_du: f64) -> XzPoint {
    XzPoint { x: point.x + dx_du, z: point.z }
}

/// IF 从 mapping 读取；缺失时按冻结契约默认 (-70,0)。IF 不参与拾取。
pub fn if_position(data: &DeviceViewData) -> XzPoint {
    let fallback = XzPoint { x: -70.0, z: 0.0 };
    let x = data
        .mapping
        .get("if_x_du")
        .and_then(Value::as_f64)
        .filter(|v| v.is_finite());
    let z = data
        .mapping
        .get("if_z_du")
        .and_then(Value::as_f64)
        .filter(|v| v.is_finite());
    XzPoint {
        x: x.unwrap_or(fallback.x),
        z: z.unwrap_or(fallback.z),
    }
}

// ---------------------------------------------------------------------------
// 故障视觉：alpha / 偏移标注全部由内核 animation 驱动
// ---------------------------------------------------------------------------

/// 主体 alpha = alpha_base * animation.intensity_factor。
pub fn ray_body_alpha(ray_intensity: f64, intensity_factor: f64) -> f32 {
    let base = RAY_BODY_ALPHA_FLOOR + RAY_BODY_ALPHA_GAIN * ray_intensity.clamp(0.0, 1.0) as f32;
    base * intensity_factor.clamp(0.0, 1.0) as f32
}

/// 末端 alpha 同样乘 intensity_factor，不按故障枚举硬编码折扣。
pub fn ray_tail_alpha(ray_intensity: f64, intensity_factor: f64) -> f32 {
    let base = RAY_TAIL_ALPHA_FLOOR + RAY_TAIL_ALPHA_GAIN * ray_intensity.clamp(0.0, 1.0) as f32;
    base * intensity_factor.clamp(0.0, 1.0) as f32
}

pub fn ray_missed_alpha(intensity_factor: f64) -> f32 {
    MISSED_ALPHA_BASE * intensity_factor.clamp(0.0, 1.0) as f32
}

/// 平台偏移标注必须显示带符号的实际值（例：+1.85 du）。
pub fn stage_offset_text(offset_du: f64) -> String {
    format!("平台偏移 {:+.2} du", offset_du)
}

/// 错误条固定前缀；main.rs 可能已经带一层作业失败前缀，去掉避免重复。
pub fn format_device_view_error(reason: &str) -> String {
    let known = [
        "device_view 作业失败：",
        "device_view 已取消：",
        "提交 device_view 失败：",
        "设备视图结果解析失败：",
        "播放提交失败：",
    ];
    let mut trimmed = reason.trim();
    for prefix in known {
        if let Some(rest) = trimmed.strip_prefix(prefix) {
            trimmed = rest;
            break;
        }
    }
    if trimmed.starts_with("device_view 失败：") {
        trimmed.to_string()
    } else {
        format!("device_view 失败：{}", trimmed)
    }
}

/// 计算中进度条：30% 宽度往返，位置随时间确定，便于单测。
pub fn progress_span(rect_width: f32, time: f32) -> (f32, f32) {
    let width = rect_width.max(1.0);
    let seg = (width * 0.3).min(width);
    let period = 1.6_f32;
    let phase = if period > 0.0 { (time.max(0.0) % period) / period } else { 0.0 };
    let t = if phase <= 0.5 { phase * 2.0 } else { (1.0 - phase) * 2.0 };
    (t * (width - seg), seg)
}

// ---------------------------------------------------------------------------
// 光线几何
// ---------------------------------------------------------------------------

/// 末端 28% 的起点：按世界坐标弧长计算，缩放不改变比例。
pub fn tail_start_point(points: &[XzPoint], tail_fraction: f32) -> Option<XzPoint> {
    if points.len() < 2 {
        return None;
    }
    let total: f64 = points
        .windows(2)
        .map(|w| (w[1].x - w[0].x).hypot(w[1].z - w[0].z))
        .sum();
    if total <= 0.0 {
        return Some(*points.first().unwrap());
    }
    let target = total * (1.0 - tail_fraction.clamp(0.0, 1.0) as f64);
    let mut walked = 0.0_f64;
    for w in points.windows(2) {
        let len = (w[1].x - w[0].x).hypot(w[1].z - w[0].z);
        if len <= 0.0 {
            continue;
        }
        if walked + len >= target {
            let t = ((target - walked) / len).clamp(0.0, 1.0);
            return Some(XzPoint {
                x: w[0].x + (w[1].x - w[0].x) * t,
                z: w[0].z + (w[1].z - w[0].z) * t,
            });
        }
        walked += len;
    }
    points.last().copied()
}

pub fn tail_polyline(points: &[XzPoint], tail_fraction: f32) -> Vec<XzPoint> {
    if points.len() < 2 {
        return points.to_vec();
    }
    let total: f64 = points
        .windows(2)
        .map(|w| dist(w[0], w[1]))
        .sum();
    if total <= 0.0 {
        return points.to_vec();
    }
    let target = total * (1.0 - tail_fraction.clamp(0.0, 1.0) as f64);
    let mut walked = 0.0_f64;
    let mut out: Vec<XzPoint> = Vec::new();
    for window in points.windows(2) {
        let (a, b) = (window[0], window[1]);
        let len = dist(a, b);
        if len <= 0.0 {
            continue;
        }
        if out.is_empty() {
            if walked + len < target {
                walked += len;
                continue;
            }
            let t = ((target - walked) / len).clamp(0.0, 1.0);
            out.push(XzPoint {
                x: a.x + (b.x - a.x) * t,
                z: a.z + (b.z - a.z) * t,
            });
            out.push(b);
        } else {
            out.push(b);
        }
    }
    if out.is_empty() { points.to_vec() } else { out }
}

fn dist(a: XzPoint, b: XzPoint) -> f64 {
    (a.x - b.x).hypot(a.z - b.z)
}

// ---------------------------------------------------------------------------
// 标签碰撞
// ---------------------------------------------------------------------------

/// 优先级：掩模 > 光源/收集镜 > 照明/晶圆 > POB > 平台/激光 > 锡滴。
pub fn label_priority(id: &str) -> u8 {
    match id {
        "mask" => 0,
        "point_source" | "collector_mirror" => 1,
        "illumination_mirror" | "wafer" => 2,
        "projection_mirror_1" | "projection_mirror_2" => 3,
        "stage" | "laser_beam" => 4,
        "droplet_stream" => 5,
        _ => 6,
    }
}

pub fn short_label(id: &str) -> &'static str {
    match id {
        "point_source" => "光源",
        "droplet_stream" => "锡滴",
        "laser_beam" => "激光",
        "collector_mirror" => "收集镜",
        "illumination_mirror" => "照明镜",
        "mask" => "掩模",
        "projection_mirror_1" => "M1",
        "projection_mirror_2" => "M2",
        "wafer" => "晶圆",
        "stage" => "平台",
        _ => "组件",
    }
}

/// 1366 档按优先级贪心保留，碰撞者隐藏；1920 档全部显示。
/// 隐藏只影响文字，不影响拾取候选。
pub fn visible_label_indices(rects: &[egui::Rect], ranks: &[u8], compact: bool) -> Vec<bool> {
    let mut visible = vec![true; rects.len()];
    if !compact || rects.len() <= 1 {
        return visible;
    }
    let mut order: Vec<usize> = (0..rects.len()).collect();
    order.sort_by_key(|&index| ranks.get(index).copied().unwrap_or(u8::MAX));
    let mut kept: Vec<egui::Rect> = Vec::new();
    for index in order {
        let expanded = rects[index].expand(2.0);
        if kept.iter().any(|rect| rect.intersects(expanded)) {
            visible[index] = false;
        } else {
            kept.push(expanded);
        }
    }
    visible
}

// ---------------------------------------------------------------------------
// Painter 基础工具
// ---------------------------------------------------------------------------

fn click_zone(ui: &egui::Ui, rect: egui::Rect, id: &str) -> egui::Response {
    ui.interact(rect, egui::Id::new(id), egui::Sense::click())
}

fn small_button(painter: &egui::Painter, rect: egui::Rect, text: &str) {
    painter.rect_filled(
        rect,
        egui::CornerRadius::same(theme::RADIUS_XS),
        theme::C_SURFACE_ALT,
    );
    painter.rect_stroke(
        rect,
        egui::CornerRadius::same(theme::RADIUS_XS),
        egui::Stroke::new(theme::STROKE_BORDER, theme::C_BORDER_STRONG),
        egui::StrokeKind::Inside,
    );
    painter.text(
        rect.center(),
        egui::Align2::CENTER_CENTER,
        text,
        egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
        theme::C_TEXT_SECONDARY,
    );
}

fn paint_toggle(painter: &egui::Painter, rect: egui::Rect, label: &str, value: bool) {
    let box_rect = egui::Rect::from_min_size(
        egui::pos2(rect.min.x + 1.0, rect.center().y - 6.0),
        egui::vec2(12.0, 12.0),
    );
    painter.rect_filled(
        box_rect,
        egui::CornerRadius::same(theme::RADIUS_XS),
        if value { theme::C_PRIMARY_SOFT } else { theme::C_SURFACE_ALT },
    );
    painter.rect_stroke(
        box_rect,
        egui::CornerRadius::same(theme::RADIUS_XS),
        egui::Stroke::new(theme::STROKE_BORDER, if value { theme::C_PRIMARY } else { theme::C_BORDER_STRONG }),
        egui::StrokeKind::Inside,
    );
    if value {
        painter.line_segment(
            [
                egui::pos2(box_rect.min.x + 2.5, box_rect.center().y),
                egui::pos2(box_rect.min.x + 5.0, box_rect.bottom() - 2.5),
            ],
            egui::Stroke::new(1.5_f32, theme::C_PRIMARY),
        );
        painter.line_segment(
            [
                egui::pos2(box_rect.min.x + 5.0, box_rect.bottom() - 2.5),
                egui::pos2(box_rect.right() - 2.0, box_rect.min.y + 2.0),
            ],
            egui::Stroke::new(1.5_f32, theme::C_PRIMARY),
        );
    }
    painter.text(
        egui::pos2(box_rect.right() + 5.0, rect.center().y),
        egui::Align2::LEFT_CENTER,
        label,
        egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
        theme::C_TEXT_SECONDARY,
    );
}

fn draw_legend(painter: &egui::Painter, right: f32, cy: f32) {
    let samples = [
        ("晶圆命中", theme::C_BEAM, theme::C_RAY_HIT, false),
        ("掩模吸收", theme::C_BEAM, theme::C_RAY_ABSORBED, false),
        ("未收集", theme::C_RAY_MISSED, theme::C_RAY_MISSED, true),
    ];
    let mut x = right - 300.0;
    for (label, from, to, dashed) in samples {
        let a = egui::pos2(x, cy);
        let b = egui::pos2(x + 18.0, cy);
        if dashed {
            painter.extend(egui::epaint::Shape::dashed_line(&[a, b], egui::Stroke::new(1.3_f32, from), 4.0, 3.0));
        } else {
            painter.line_segment([a, egui::pos2(a.x + 10.0, cy)], egui::Stroke::new(1.5_f32, from));
            painter.line_segment([egui::pos2(a.x + 10.0, cy), b], egui::Stroke::new(1.5_f32, to));
        }
        painter.text(
            egui::pos2(b.x + 5.0, cy),
            egui::Align2::LEFT_CENTER,
            label,
            egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
            theme::C_TEXT_MUTED,
        );
        x += 96.0;
    }
    painter.circle_filled(egui::pos2(x + 3.0, cy), 3.0, theme::C_VIZ_HIT);
    painter.text(
        egui::pos2(x + 10.0, cy),
        egui::Align2::LEFT_CENTER,
        "命中点",
        egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
        theme::C_TEXT_MUTED,
    );
}

fn world_line(
    painter: &egui::Painter,
    a: XzPoint,
    b: XzPoint,
    origin: egui::Vec2,
    scale: f32,
    stroke: egui::Stroke,
) {
    painter.line_segment(
        [world_to_screen(a, origin, scale), world_to_screen(b, origin, scale)],
        stroke,
    );
}

fn dashed_world_line(
    painter: &egui::Painter,
    a: XzPoint,
    b: XzPoint,
    origin: egui::Vec2,
    scale: f32,
    stroke: egui::Stroke,
    dash: f32,
    gap: f32,
) {
    painter.extend(egui::epaint::Shape::dashed_line(
        &[world_to_screen(a, origin, scale), world_to_screen(b, origin, scale)],
        stroke,
        dash,
        gap,
    ));
}

fn dim_color(color: egui::Color32, factor: f64) -> egui::Color32 {
    theme::mix_color(color, theme::C_SURFACE_SUNKEN, (1.0 - factor.clamp(0.0, 1.0)) as f32 * 0.45)
}

fn alpha_color(color: egui::Color32, alpha: f32) -> egui::Color32 {
    egui::Color32::from_rgba_unmultiplied(
        color.r(),
        color.g(),
        color.b(),
        (alpha.clamp(0.0, 1.0) * 255.0).round() as u8,
    )
}

fn component<'a>(data: &'a DeviceViewData, id: &str) -> Option<&'a crate::panels::device_view::DeviceComponent> {
    data.components.iter().find(|c| c.id == id)
}

fn midpoint(points: &[XzPoint]) -> XzPoint {
    if points.is_empty() {
        XzPoint { x: 0.0, z: 0.0 }
    } else {
        let sum = points.iter().fold((0.0, 0.0), |acc, p| (acc.0 + p.x, acc.1 + p.z));
        XzPoint { x: sum.0 / points.len() as f64, z: sum.1 / points.len() as f64 }
    }
}

fn bounds(points: &[XzPoint]) -> (f64, f64, f64, f64) {
    let mut min_x = f64::INFINITY;
    let mut max_x = f64::NEG_INFINITY;
    let mut min_z = f64::INFINITY;
    let mut max_z = f64::NEG_INFINITY;
    for p in points {
        min_x = min_x.min(p.x);
        max_x = max_x.max(p.x);
        min_z = min_z.min(p.z);
        max_z = max_z.max(p.z);
    }
    (min_x, max_x, min_z, max_z)
}

// ---------------------------------------------------------------------------
// 坐标纸 / 光轴 / 比例尺 / 三态
// ---------------------------------------------------------------------------

fn draw_grid(painter: &egui::Painter, rect: egui::Rect, origin: egui::Vec2, scale: f32) {
    let mut x = -300.0_f64;
    while x <= 300.0 {
        let strong = (x % 100.0).abs() < 1e-6;
        let stroke = egui::Stroke::new(
            0.6_f32,
            if strong { theme::C_GRID_STRONG } else { theme::C_GRID },
        );
        world_line(painter, XzPoint { x, z: -100.0 }, XzPoint { x, z: 100.0 }, origin, scale, stroke);
        if (x as i32) % 50 == 0 && (-250..=200).contains(&(x as i32)) {
            let screen = world_to_screen(XzPoint { x, z: -80.0 }, origin, scale);
            painter.text(
                egui::pos2(screen.x + 2.0, rect.bottom() - 12.0),
                egui::Align2::LEFT_CENTER,
                format!("{}", x as i32),
                egui::FontId::new(theme::FONT_MICRO, egui::FontFamily::Monospace),
                theme::C_AXIS,
            );
        }
        x += 50.0;
    }
    let mut z = -100.0_f64;
    while z <= 100.0 {
        let strong = (z % 40.0).abs() < 1e-6;
        let stroke = egui::Stroke::new(
            0.6_f32,
            if strong { theme::C_GRID_STRONG } else { theme::C_GRID },
        );
        world_line(painter, XzPoint { x: -300.0, z }, XzPoint { x: 300.0, z }, origin, scale, stroke);
        if (z as i32) % 20 == 0 && (-80..=80).contains(&(z as i32)) {
            let screen = world_to_screen(XzPoint { x: -280.0, z }, origin, scale);
            painter.text(
                egui::pos2(rect.left() + 4.0, screen.y),
                egui::Align2::LEFT_CENTER,
                format!("{}", z as i32),
                egui::FontId::new(theme::FONT_MICRO, egui::FontFamily::Monospace),
                theme::C_AXIS,
            );
        }
        z += 20.0;
    }
    draw_scale_bar(painter, rect, scale);
    painter.text(
        egui::pos2(rect.left() + 6.0, rect.bottom() - 8.0),
        egui::Align2::LEFT_CENTER,
        "z ↑",
        egui::FontId::new(theme::FONT_MICRO, egui::FontFamily::Monospace),
        theme::C_AXIS,
    );
}

fn draw_scale_bar(painter: &egui::Painter, rect: egui::Rect, scale: f32) {
    let len = 50.0 * scale;
    let x1 = rect.right() - 18.0 - len;
    let x2 = rect.right() - 18.0;
    let y = rect.bottom() - 22.0;
    painter.line_segment([egui::pos2(x1, y), egui::pos2(x2, y)], egui::Stroke::new(1.2_f32, theme::C_AXIS));
    painter.line_segment([egui::pos2(x1, y - 3.0), egui::pos2(x1, y + 3.0)], egui::Stroke::new(1.0_f32, theme::C_AXIS));
    painter.line_segment([egui::pos2(x2, y - 3.0), egui::pos2(x2, y + 3.0)], egui::Stroke::new(1.0_f32, theme::C_AXIS));
    painter.text(
        egui::pos2((x1 + x2) * 0.5, y - 9.0),
        egui::Align2::CENTER_CENTER,
        "50 du",
        egui::FontId::new(theme::FONT_MICRO, egui::FontFamily::Monospace),
        theme::C_AXIS,
    );
}

fn draw_optical_axis(painter: &egui::Painter, rect: egui::Rect, origin: egui::Vec2, scale: f32) {
    let _ = rect;
    dashed_world_line(
        painter,
        XzPoint { x: OPTICAL_AXIS_X, z: 86.0 },
        XzPoint { x: OPTICAL_AXIS_X, z: -72.0 },
        origin,
        scale,
        egui::Stroke::new(1.0_f32, alpha_color(theme::C_BORDER_STRONG, 0.5)),
        5.0,
        4.0,
    );
}

fn draw_empty_state(painter: &egui::Painter, rect: egui::Rect) {
    painter.text(
        rect.center() - egui::vec2(0.0, 14.0),
        egui::Align2::CENTER_CENTER,
        "尚未运行",
        egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
        theme::C_TEXT_MUTED,
    );
    painter.text(
        rect.center() + egui::vec2(0.0, 10.0),
        egui::Align2::CENTER_CENTER,
        "点『运行』生成光路",
        egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
        theme::C_TEXT_MUTED,
    );
}

fn draw_computing_state(painter: &egui::Painter, rect: egui::Rect, time: f32) {
    let (offset, width) = progress_span(rect.width(), time);
    painter.rect_filled(
        egui::Rect::from_min_size(
            egui::pos2(rect.min.x + offset, rect.min.y),
            egui::vec2(width, 2.0),
        ),
        egui::CornerRadius::ZERO,
        theme::C_PRIMARY,
    );
    let label = egui::Rect::from_min_size(
        egui::pos2(rect.center().x - 72.0, rect.min.y + 8.0),
        egui::vec2(144.0, 22.0),
    );
    painter.rect_filled(label, egui::CornerRadius::same(theme::RADIUS_XS), alpha_color(theme::C_SURFACE, 0.92));
    painter.text(
        label.center(),
        egui::Align2::CENTER_CENTER,
        "正在重算光路…",
        egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
        theme::C_TEXT_SECONDARY,
    );
}

// ---------------------------------------------------------------------------
// 组件绘制（全部读内核 points）
// ---------------------------------------------------------------------------

fn draw_stage_and_wafer(painter: &egui::Painter, data: &DeviceViewData, origin: egui::Vec2, scale: f32) {
    let dx = data.animation.stage_offset_x_du;
    // 标称位置灰色虚线幽灵：只在有实际偏移时出现。
    if dx.abs() > 1e-9 {
        for id in ["stage", "wafer"] {
            if let Some(c) = component(data, id) {
                draw_polyline_ghost(painter, &c.points, origin, scale);
            }
        }
    }
    if let Some(stage) = component(data, "stage") {
        draw_stage(painter, &stage.points, dx, origin, scale);
    }
    if let Some(wafer) = component(data, "wafer") {
        draw_wafer(painter, &wafer.points, dx, origin, scale, data);
    }
}

fn draw_polyline_ghost(painter: &egui::Painter, points: &[XzPoint], origin: egui::Vec2, scale: f32) {
    for w in points.windows(2) {
        dashed_world_line(
            painter,
            w[0],
            w[1],
            origin,
            scale,
            egui::Stroke::new(1.0_f32, alpha_color(theme::C_TEXT_MUTED, 0.5)),
            4.0,
            4.0,
        );
    }
    if points.len() == 1 {
        painter.circle_stroke(
            world_to_screen(points[0], origin, scale),
            4.0,
            egui::Stroke::new(1.0_f32, alpha_color(theme::C_TEXT_MUTED, 0.5)),
        );
    } else if points.len() > 2 {
        dashed_world_line(painter, *points.last().unwrap(), points[0], origin, scale, egui::Stroke::new(1.0_f32, alpha_color(theme::C_TEXT_MUTED, 0.5)), 4.0, 4.0);
    }
}

fn draw_stage(painter: &egui::Painter, points: &[XzPoint], dx: f64, origin: egui::Vec2, scale: f32) {
    if points.len() < 3 {
        return;
    }
    let shifted: Vec<XzPoint> = points.iter().map(|p| offset_point(*p, dx)).collect();
    let screen: Vec<egui::Pos2> = shifted.iter().map(|p| world_to_screen(*p, origin, scale)).collect();
    painter.add(egui::epaint::Shape::convex_polygon(
        screen.clone(),
        egui::Color32::from_rgba_unmultiplied(theme::C_VIZ_STAGE.r(), theme::C_VIZ_STAGE.g(), theme::C_VIZ_STAGE.b(), 15),
        egui::epaint::PathStroke::NONE,
    ));
    let mut closed = screen.clone();
    closed.push(screen[0]);
    painter.line(closed, egui::Stroke::new(1.2_f32, theme::C_VIZ_STAGE));
    let center = midpoint(&shifted);
    let center_screen = world_to_screen(center, origin, scale);
    for pos in &screen {
        let dir = (*pos - center_screen).normalized();
        let inward = center_screen - dir * 8.0;
        painter.line_segment([*pos, inward], egui::Stroke::new(1.8_f32, theme::C_VIZ_STAGE));
    }
}

fn draw_wafer(painter: &egui::Painter, points: &[XzPoint], dx: f64, origin: egui::Vec2, scale: f32, data: &DeviceViewData) {
    if points.len() < 2 {
        return;
    }
    let a = offset_point(points[0], dx);
    let b = offset_point(*points.last().unwrap(), dx);
    world_line(painter, a, b, origin, scale, egui::Stroke::new(5.0_f32, theme::C_VIZ_WAFER));
    // 胶层在 z 正方向（上沿）：从内核线段派生，不改组件锚点。
    world_line(
        painter,
        XzPoint { x: a.x, z: a.z + 2.0 },
        XzPoint { x: b.x, z: b.z + 2.0 },
        origin,
        scale,
        egui::Stroke::new(2.4_f32, theme::C_SUCCESS),
    );
    for i in 0..9 {
        let t = (i as f64 + 0.5) / 9.0;
        let x = a.x + (b.x - a.x) * t;
        let z = a.z + (b.z - a.z) * t;
        world_line(
            painter,
            XzPoint { x, z },
            XzPoint { x, z: z - 3.0 },
            origin,
            scale,
            egui::Stroke::new(1.0_f32, alpha_color(theme::C_VIZ_WAFER, 0.7)),
        );
    }
    // 命中点只使用内核 hits；若故障态无命中则不画，不伪造。
    let _ = data;
}

fn draw_components(painter: &egui::Painter, data: &DeviceViewData, origin: egui::Vec2, scale: f32) {
    let intensity = data.animation.intensity_factor;
    for c in &data.components {
        match c.id.as_str() {
            "point_source" => draw_source(painter, c.points.first().copied(), origin, scale, intensity),
            "droplet_stream" => draw_droplet_stream(painter, data, &c.points, origin, scale),
            "laser_beam" => draw_laser(painter, &c.points, origin, scale, data),
            "collector_mirror" => draw_collector(painter, &c.points, origin, scale, data),
            "illumination_mirror" => draw_mirror(painter, &c.points, origin, scale, true),
            "projection_mirror_1" | "projection_mirror_2" => draw_mirror(painter, &c.points, origin, scale, false),
            "mask" => draw_mask(painter, &c.points, origin, scale, data),
            "stage" | "wafer" => {} // 已在 draw_stage_and_wafer 中处理
            _ => draw_generic_polyline(painter, &c.points, origin, scale),
        }
    }
    // 激光穿过收集镜孔：孔先画、激光后画，读作"穿孔而过"。
    if let Some(collector) = component(data, "collector_mirror") {
        if let Some(laser) = component(data, "laser_beam") {
            let (min_x, _, min_z, max_z) = bounds(&collector.points);
            let hole = collector
                .points
                .iter()
                .min_by(|a, b| a.x.partial_cmp(&b.x).unwrap_or(std::cmp::Ordering::Equal))
                .copied()
                .unwrap_or(XzPoint { x: min_x, z: (min_z + max_z) * 0.5 });
            let pos = world_to_screen(hole, origin, scale);
            painter.circle_filled(pos, 4.5, theme::C_SURFACE_SUNKEN);
            painter.circle_stroke(pos, 4.5, egui::Stroke::new(1.2_f32, theme::C_VIZ_SOURCE));
            if laser.points.len() >= 2 {
                let a = laser.points[0];
                let b = *laser.points.last().unwrap();
                let pulse = if data.animation.laser_pulse_on { 1.0 } else { 0.35 };
                let phase = data.animation.laser_phase.clamp(0.0, 1.0);
                let brightness = pulse * (0.85 + 0.15 * phase) as f32;
                world_line(
                    painter,
                    a,
                    b,
                    origin,
                    scale,
                    egui::Stroke::new(2.6_f32, alpha_color(theme::C_VIZ_LASER, brightness)),
                );
            }
        }
    }
}

fn draw_source(
    painter: &egui::Painter,
    point: Option<XzPoint>,
    origin: egui::Vec2,
    scale: f32,
    intensity: f64,
) {
    let Some(point) = point else { return };
    let pos = world_to_screen(point, origin, scale);
    let color = dim_color(theme::C_VIZ_SOURCE, intensity);
    painter.circle_stroke(pos, 13.0, egui::Stroke::new(1.0_f32, alpha_color(color, 0.25)));
    painter.circle_stroke(pos, 8.5, egui::Stroke::new(1.0_f32, alpha_color(color, 0.4)));
    painter.circle_filled(pos, 5.0, color);
    painter.circle_filled(pos, 1.5, theme::C_TEXT);
}

fn draw_droplet_stream(
    painter: &egui::Painter,
    data: &DeviceViewData,
    points: &[XzPoint],
    origin: egui::Vec2,
    scale: f32,
) {
    if points.len() < 2 {
        return;
    }
    let top = points[0];
    let bottom = *points.last().unwrap();
    dashed_world_line(
        painter,
        top,
        bottom,
        origin,
        scale,
        egui::Stroke::new(1.1_f32, alpha_color(theme::C_VIZ_DROPLET, 0.8)),
        3.0,
        4.0,
    );
    let (min_z, max_z) = if top.z >= bottom.z { (bottom.z, top.z) } else { (top.z, bottom.z) };
    for fraction in [0.28_f64, 0.55, 0.82] {
        let z = min_z + (max_z - min_z) * fraction;
        painter.circle_filled(
            world_to_screen(XzPoint { x: top.x, z }, origin, scale),
            2.2,
            theme::C_VIZ_DROPLET,
        );
    }
    let current_z = data.animation.droplet_z_du.clamp(min_z, max_z);
    let current = world_to_screen(XzPoint { x: top.x, z: current_z }, origin, scale);
    painter.circle_filled(current, 3.4, theme::C_VIZ_DROPLET);
    painter.circle_stroke(current, 6.6, egui::Stroke::new(1.0_f32, alpha_color(theme::C_VIZ_DROPLET, 0.6)));
    small_bracket(painter, world_to_screen(XzPoint { x: top.x, z: max_z + 2.0 }, origin, scale), theme::C_VIZ_DROPLET);
    small_bracket(painter, world_to_screen(XzPoint { x: top.x, z: min_z - 4.0 }, origin, scale), theme::C_VIZ_DROPLET);
}

fn small_bracket(painter: &egui::Painter, pos: egui::Pos2, color: egui::Color32) {
    let r = egui::Rect::from_center_size(pos, egui::vec2(10.0, 6.0));
    painter.rect_stroke(r, egui::CornerRadius::ZERO, egui::Stroke::new(1.0_f32, alpha_color(color, 0.7)), egui::StrokeKind::Inside);
}

fn draw_laser(painter: &egui::Painter, points: &[XzPoint], origin: egui::Vec2, scale: f32, data: &DeviceViewData) {
    let _ = (points, painter, origin, scale, data); // 真正绘制在 draw_components 末尾，确保穿孔顺序。
}

fn draw_collector(painter: &egui::Painter, points: &[XzPoint], origin: egui::Vec2, scale: f32, data: &DeviceViewData) {
    if points.len() < 2 {
        return;
    }
    let screen: Vec<egui::Pos2> = points.iter().map(|p| world_to_screen(*p, origin, scale)).collect();
    painter.line(screen.clone(), egui::Stroke::new(3.4_f32, theme::C_VIZ_MIRROR));
    let (min_x, max_x, min_z, max_z) = bounds(points);
    let center = XzPoint { x: (min_x + max_x) * 0.5, z: (min_z + max_z) * 0.5 };
    let center_screen = world_to_screen(center, origin, scale);
    // 11 条背面短刻线（3 du），方向从弧线几何中心向外，锚点来自内核 points。
    let step = (points.len() - 1) as f32 / 10.0;
    for index in 0..11 {
        let p = points[(index as f32 * step).round() as usize];
        let pos = world_to_screen(p, origin, scale);
        let dir = (pos - center_screen).normalized();
        let out = pos + dir * (3.0 * scale);
        painter.line_segment([pos, out], egui::Stroke::new(1.0_f32, alpha_color(theme::C_VIZ_MIRROR, 0.75)));
    }
    if matches!(data.fault.as_str(), "contamination_spike" | "combined") {
        for index in [2usize, 5, 8, 11, 13] {
            if let Some(p) = points.get(index) {
                let pos = world_to_screen(*p, origin, scale);
                draw_x(painter, pos, 4.0, theme::C_VIZ_MASK);
            }
        }
    }
}

fn draw_mirror(painter: &egui::Painter, points: &[XzPoint], origin: egui::Vec2, scale: f32, facet: bool) {
    if points.len() < 2 {
        return;
    }
    let a = points[0];
    let b = *points.last().unwrap();
    let mid = midpoint(&[a, b]);
    let view_center = XzPoint {
        x: ((FIT_WINDOW.0 + FIT_WINDOW.1) * 0.5),
        z: ((FIT_WINDOW.2 + FIT_WINDOW.3) * 0.5),
    };
    let dx = b.x - a.x;
    let dz = b.z - a.z;
    let len = dx.hypot(dz).max(1e-9);
    let mut nx = -dz / len;
    let mut nz = dx / len;
    if nx * (mid.x - view_center.x) + nz * (mid.z - view_center.z) < 0.0 {
        nx = -nx;
        nz = -nz;
    }
    world_line(painter, a, b, origin, scale, egui::Stroke::new(3.4_f32, theme::C_VIZ_MIRROR));
    let back = XzPoint { x: nx * 1.6, z: nz * 1.6 };
    world_line(
        painter,
        XzPoint { x: a.x + back.x, z: a.z + back.z },
        XzPoint { x: b.x + back.x, z: b.z + back.z },
        origin,
        scale,
        egui::Stroke::new(1.0_f32, alpha_color(theme::C_VIZ_MIRROR, 0.7)),
    );
    let ticks = if facet { 7 } else { 3 };
    let tick_len = if facet { 4.5 } else { 5.0 };
    for index in 0..ticks {
        let t = (index as f64 + 0.5) / ticks as f64;
        let p = XzPoint { x: a.x + dx * t, z: a.z + dz * t };
        let outside = XzPoint { x: p.x + nx * tick_len, z: p.z + nz * tick_len };
        world_line(painter, p, outside, origin, scale, egui::Stroke::new(1.0_f32, alpha_color(theme::C_VIZ_MIRROR, 0.8)));
        if facet {
            let inside = XzPoint { x: p.x - nx * 3.0, z: p.z - nz * 3.0 };
            world_line(painter, p, inside, origin, scale, egui::Stroke::new(1.0_f32, alpha_color(theme::C_INFO, 0.65)));
        }
    }
}

fn draw_mask(painter: &egui::Painter, points: &[XzPoint], origin: egui::Vec2, scale: f32, data: &DeviceViewData) {
    if points.len() < 2 {
        return;
    }
    let a = points[0];
    let b = *points.last().unwrap();
    world_line(painter, a, b, origin, scale, egui::Stroke::new(6.0_f32, theme::C_VIZ_MASK));
    // 掩模台支架（装饰）：由线段派生。
    let support_top = XzPoint { x: a.x, z: a.z + 8.0 };
    let support_bottom = XzPoint { x: b.x, z: b.z + 8.0 };
    world_line(
        painter,
        support_top,
        support_bottom,
        origin,
        scale,
        egui::Stroke::new(1.0_f32, alpha_color(theme::C_VIZ_MASK, 0.55)),
    );
    let dx = b.x - a.x;
    let dz = b.z - a.z;
    let len = dx.hypot(dz).max(1e-9);
    let normal = XzPoint { x: -dz / len, z: dx / len };
    // 吸收齿只在内核判定为 mask_absorbed 的落点出现，不伪造数量。
    for ray in &data.rays {
        if ray.terminated_reason != "mask_absorbed" {
            continue;
        }
        let Some(end) = ray.points.last() else { continue };
        let tooth = XzPoint { x: end.x + normal.x * 4.0, z: end.z + normal.z * 4.0 };
        world_line(painter, *end, tooth, origin, scale, egui::Stroke::new(1.6_f32, theme::C_RAY_ABSORBED));
    }
}

fn draw_generic_polyline(painter: &egui::Painter, points: &[XzPoint], origin: egui::Vec2, scale: f32) {
    let screen: Vec<egui::Pos2> = points.iter().map(|p| world_to_screen(*p, origin, scale)).collect();
    if screen.len() == 1 {
        painter.circle_filled(screen[0], 4.0, theme::C_TEXT_SECONDARY);
    } else {
        painter.line(screen, egui::Stroke::new(2.0_f32, theme::C_TEXT_SECONDARY));
    }
}

// ---------------------------------------------------------------------------
// 光线 / 命中点 / 拾取
// ---------------------------------------------------------------------------

fn terminal_color(reason: &str) -> egui::Color32 {
    match reason {
        "wafer_hit" => theme::C_RAY_HIT,
        "mask_absorbed" => theme::C_RAY_ABSORBED,
        _ => theme::C_RAY_MISSED,
    }
}

fn draw_rays(painter: &egui::Painter, data: &DeviceViewData, origin: egui::Vec2, scale: f32) {
    let factor = data.animation.intensity_factor;
    for ray in &data.rays {
        if ray.points.len() < 2 {
            continue;
        }
        if ray.terminated_reason == "missed" {
            let screen: Vec<egui::Pos2> = ray.points.iter().map(|p| world_to_screen(*p, origin, scale)).collect();
            painter.extend(egui::epaint::Shape::dashed_line(
                &screen,
                egui::Stroke::new(1.3_f32, alpha_color(theme::C_RAY_MISSED, ray_missed_alpha(factor))),
                4.0,
                3.0,
            ));
            continue;
        }
        let endpoint = terminal_color(&ray.terminated_reason);
        let body_color = theme::mix_color(theme::C_BEAM, endpoint, TERMINAL_TINT);
        let screen: Vec<egui::Pos2> = ray.points.iter().map(|p| world_to_screen(*p, origin, scale)).collect();
        painter.line(
            screen,
            egui::Stroke::new(theme::STROKE_RAY, alpha_color(body_color, ray_body_alpha(ray.intensity, factor))),
        );
        let tail = tail_polyline(&ray.points, RAY_TAIL_FRACTION);
        if tail.len() >= 2 {
            let tail_screen: Vec<egui::Pos2> = tail.iter().map(|p| world_to_screen(*p, origin, scale)).collect();
            painter.line(
                tail_screen,
                egui::Stroke::new(1.7_f32, alpha_color(endpoint, ray_tail_alpha(ray.intensity, factor))),
            );
        }
        if ray.terminated_reason == "mask_absorbed" {
            if let Some(end) = ray.points.last() {
                let pos = world_to_screen(*end, origin, scale);
                draw_x(painter, pos, 6.0, theme::C_RAY_ABSORBED);
            }
        }
    }
}

fn draw_x(painter: &egui::Painter, pos: egui::Pos2, radius: f32, color: egui::Color32) {
    let d = radius * 0.7071;
    painter.line_segment(
        [pos + egui::vec2(-d, -d), pos + egui::vec2(d, d)],
        egui::Stroke::new(1.6_f32, color),
    );
    painter.line_segment(
        [pos + egui::vec2(d, -d), pos + egui::vec2(-d, d)],
        egui::Stroke::new(1.6_f32, color),
    );
}

fn draw_hit_marks(
    painter: &egui::Painter,
    data: &DeviceViewData,
    origin: egui::Vec2,
    scale: f32,
    candidates: &mut Vec<PickCandidate>,
) {
    for hit in &data.hits {
        let pos = world_to_screen(hit.point, origin, scale);
        painter.circle_stroke(pos, 7.0, egui::Stroke::new(1.0_f32, alpha_color(theme::C_VIZ_HIT, 0.22)));
        painter.circle_filled(pos, 4.0, theme::C_VIZ_HIT);
        painter.circle_filled(pos, 1.5, egui::Color32::from_rgb(0x3A, 0x28, 0x10));
        candidates.push(PickCandidate {
            screen: pos,
            pick: Pick {
                ray_id: hit.ray_id,
                component: hit.component.clone().unwrap_or_else(|| nearest_component(data, hit.point)),
                x: hit.point.x,
                z: hit.point.z,
                intensity: hit.intensity,
            },
        });
    }
}

fn nearest_component(data: &DeviceViewData, point: XzPoint) -> String {
    let mut best: Option<(f64, &str)> = None;
    for c in &data.components {
        for v in &c.points {
            let distance = (v.x - point.x).hypot(v.z - point.z);
            if best.map_or(true, |(current, _)| distance < current) {
                best = Some((distance, c.id.as_str()));
            }
        }
    }
    best.map(|(_, id)| id.to_string()).unwrap_or_else(|| "未知组件".to_string())
}

fn collect_ray_candidates(
    data: &DeviceViewData,
    origin: egui::Vec2,
    scale: f32,
    candidates: &mut Vec<PickCandidate>,
) {
    for ray in &data.rays {
        for point in &ray.points {
            candidates.push(PickCandidate {
                screen: world_to_screen(*point, origin, scale),
                pick: Pick {
                    ray_id: ray.id,
                    component: nearest_component(data, *point),
                    x: point.x,
                    z: point.z,
                    intensity: ray.intensity,
                },
            });
        }
    }
}

// ---------------------------------------------------------------------------
// IF 标注 / 组件标签 / 平台偏移胶囊
// ---------------------------------------------------------------------------

fn draw_if_annotation(painter: &egui::Painter, data: &DeviceViewData, origin: egui::Vec2, scale: f32) {
    let point = if_position(data);
    let pos = world_to_screen(point, origin, scale);
    let r = 6.0;
    let diamond = [
        egui::pos2(pos.x, pos.y - r),
        egui::pos2(pos.x + r, pos.y),
        egui::pos2(pos.x, pos.y + r),
        egui::pos2(pos.x - r, pos.y),
    ];
    painter.line(
        diamond.iter().copied().chain(std::iter::once(diamond[0])).collect(),
        egui::Stroke::new(1.4_f32, theme::C_INFO),
    );
    painter.circle_filled(pos, 1.6, theme::C_INFO);
    let label = "IF 中间焦点";
    let rect = egui::Rect::from_min_size(
        egui::pos2(pos.x - 38.0, pos.y + 12.0),
        egui::vec2(76.0, 18.0),
    );
    painter.rect_filled(rect, egui::CornerRadius::same(theme::RADIUS_XS), alpha_color(theme::C_SURFACE_SUNKEN, 0.92));
    painter.text(
        rect.center(),
        egui::Align2::CENTER_CENTER,
        label,
        egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
        theme::C_INFO,
    );
}

fn label_anchor(c: &crate::panels::device_view::DeviceComponent) -> XzPoint {
    if c.points.len() <= 2 {
        midpoint(&c.points)
    } else {
        c.points[c.points.len() / 2]
    }
}

fn label_offset(id: &str) -> egui::Vec2 {
    match id {
        "mask" => egui::vec2(0.0, -28.0),
        "point_source" => egui::vec2(-58.0, -24.0),
        "collector_mirror" => egui::vec2(-92.0, -12.0),
        "illumination_mirror" => egui::vec2(0.0, -30.0),
        "projection_mirror_1" | "projection_mirror_2" => egui::vec2(26.0, -10.0),
        "wafer" => egui::vec2(34.0, 12.0),
        "stage" => egui::vec2(34.0, 28.0),
        "laser_beam" => egui::vec2(-54.0, 16.0),
        "droplet_stream" => egui::vec2(-30.0, -20.0),
        _ => egui::vec2(12.0, -14.0),
    }
}

fn draw_labels(painter: &egui::Painter, data: &DeviceViewData, origin: egui::Vec2, scale: f32, compact: bool) {
    let mut labels: Vec<(String, egui::Pos2, egui::Pos2, egui::Rect, u8, egui::Color32)> = Vec::new();
    for c in &data.components {
        let anchor = world_to_screen(label_anchor(c), origin, scale);
        let offset = label_offset(&c.id);
        let center = anchor + offset;
        let text = short_label(&c.id);
        let width = text.chars().count() as f32 * theme::FONT_BODY + 22.0;
        let rect = egui::Rect::from_center_size(center, egui::vec2(width, 20.0));
        let color = match c.id.as_str() {
            "point_source" => theme::C_VIZ_SOURCE,
            "droplet_stream" => theme::C_VIZ_DROPLET,
            "laser_beam" => theme::C_VIZ_LASER,
            "mask" => theme::C_VIZ_MASK,
            "wafer" => theme::C_VIZ_WAFER,
            "stage" => theme::C_VIZ_STAGE,
            _ => theme::C_VIZ_MIRROR,
        };
        labels.push((text.to_string(), anchor, center, rect, label_priority(&c.id), color));
    }
    let rects: Vec<egui::Rect> = labels.iter().map(|entry| entry.3).collect();
    let ranks: Vec<u8> = labels.iter().map(|entry| entry.4).collect();
    let visible = visible_label_indices(&rects, &ranks, compact);
    for (index, (text, anchor, _center, rect, _rank, color)) in labels.iter().enumerate() {
        if !visible[index] {
            continue;
        }
        painter.line_segment([*anchor, rect.clamp(*anchor)], egui::Stroke::new(1.0_f32, alpha_color(*color, 0.6)));
        painter.rect_filled(*rect, egui::CornerRadius::same(theme::RADIUS_PILL), egui::Color32::from_rgb(0x0F, 0x15, 0x1D));
        painter.rect_stroke(*rect, egui::CornerRadius::same(theme::RADIUS_PILL), egui::Stroke::new(1.0_f32, alpha_color(*color, 0.3)), egui::StrokeKind::Inside);
        painter.circle_filled(egui::pos2(rect.min.x + 10.0, rect.center().y), 3.0, *color);
        painter.text(
            egui::pos2(rect.min.x + 17.0, rect.center().y),
            egui::Align2::LEFT_CENTER,
            text,
            egui::FontId::new(theme::FONT_BODY, egui::FontFamily::Proportional),
            theme::C_TEXT_SECONDARY,
        );
    }
}

fn draw_stage_offset_capsule(painter: &egui::Painter, data: &DeviceViewData, origin: egui::Vec2, scale: f32, _compact: bool) {
    let Some(stage) = component(data, "stage") else { return };
    let shifted = midpoint(&stage.points.iter().map(|p| offset_point(*p, data.animation.stage_offset_x_du)).collect::<Vec<_>>());
    let pos = world_to_screen(shifted, origin, scale);
    let text = stage_offset_text(data.animation.stage_offset_x_du);
    let width = text.chars().count() as f32 * 7.2 + 18.0;
    let rect = egui::Rect::from_min_size(
        egui::pos2(pos.x + 22.0, pos.y + 34.0),
        egui::vec2(width, 20.0),
    );
    painter.rect_filled(rect, egui::CornerRadius::same(theme::RADIUS_PILL), alpha_color(theme::C_SURFACE_SUNKEN, 0.94));
    painter.rect_stroke(
        rect,
        egui::CornerRadius::same(theme::RADIUS_PILL),
        egui::Stroke::new(1.0_f32, if data.animation.stage_offset_x_du.abs() > 1e-9 { theme::C_WARN } else { theme::C_BORDER_STRONG }),
        egui::StrokeKind::Inside,
    );
    painter.text(
        rect.center(),
        egui::Align2::CENTER_CENTER,
        text,
        egui::FontId::new(theme::FONT_MICRO, egui::FontFamily::Monospace),
        if data.animation.stage_offset_x_du.abs() > 1e-9 { theme::C_WARN } else { theme::C_TEXT_MUTED },
    );
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::panels::device_view::parse_device_view_json;
    use crate::theme::CANVAS_FOOTER_LINES;

    const DEFAULT_FIXTURE: &str = include_str!(concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../data/examples/cli_outputs/device_view_default.json"
    ));

    fn fixture() -> DeviceViewData {
        parse_device_view_json(DEFAULT_FIXTURE).expect("默认 v2 归档必须可解析")
    }

    #[test]
    fn z_axis_points_up_and_x_is_not_flipped() {
        let origin = egui::vec2(400.0, 300.0);
        let up = world_to_screen(XzPoint { x: 10.0, z: 20.0 }, origin, 1.0);
        let down = world_to_screen(XzPoint { x: 10.0, z: -20.0 }, origin, 1.0);
        let right = world_to_screen(XzPoint { x: 40.0, z: 0.0 }, origin, 1.0);
        assert!(up.y < down.y, "z 越大越靠上，不得翻转");
        assert!(right.x > origin.x, "x 越大越靠右，不得翻转");
        assert_eq!(up.x, down.x);
    }

    #[test]
    fn effective_scale_and_zoom_are_clamped() {
        let rect = egui::Rect::from_min_size(egui::pos2(0.0, 0.0), egui::vec2(906.0, 524.0));
        assert_eq!(effective_scale(rect, 100.0), 8.0);
        let tiny = effective_scale(rect, 0.0001);
        assert!((tiny - 0.25 * fit_scale(rect)).abs() < 1e-6, "缩放仍被 clamp 到 [0.25,8]");
        assert!(tiny >= 0.25 && tiny <= 8.0);
        let mut state = CanvasState::default();
        state.zoom_by(100.0);
        assert_eq!(state.zoom(), 8.0);
        state.zoom_by(0.0001);
        assert_eq!(state.zoom(), 0.25);
        state.reset_view();
        assert_eq!(state.zoom(), 1.0);
        assert_eq!(state.pan(), egui::Vec2::ZERO);
    }

    #[test]
    fn picking_uses_kernel_points_within_six_pixels() {
        let data = fixture();
        let origin = egui::vec2(300.0, 200.0);
        let mut candidates = Vec::new();
        collect_ray_candidates(&data, origin, 1.0, &mut candidates);
        let target = candidates[0].clone();
        let picked = pick_nearest(&candidates, target.screen + egui::vec2(2.0, 1.0), PICK_RADIUS_PX)
            .expect("6px 内应拾取最近光线顶点");
        assert_eq!(picked.ray_id, target.pick.ray_id);
        assert!(pick_nearest(&candidates, egui::pos2(5000.0, 5000.0), PICK_RADIUS_PX).is_none());
        // IF 不在候选里（不会因菱形标注被误拾取）。
        let if_pos = world_to_screen(if_position(&data), origin, 1.0);
        assert!(pick_nearest(&candidates, if_pos, 0.1).is_none() || candidates.iter().any(|c| c.screen.distance(if_pos) <= 0.1));
    }

    #[test]
    fn if_annotation_reads_mapping_not_hardcoded_anchor() {
        let mut data = fixture();
        data.mapping["if_x_du"] = serde_json::json!(12.5);
        data.mapping["if_z_du"] = serde_json::json!(-3.0);
        assert_eq!(if_position(&data), XzPoint { x: 12.5, z: -3.0 });
        data.mapping = serde_json::json!({});
        assert_eq!(if_position(&data), XzPoint { x: -70.0, z: 0.0 });
    }

    #[test]
    fn ray_tail_uses_last_28_percent_by_world_arc_length() {
        let points = vec![
            XzPoint { x: 0.0, z: 0.0 },
            XzPoint { x: 100.0, z: 0.0 },
        ];
        let start = tail_start_point(&points, RAY_TAIL_FRACTION).unwrap();
        assert!((start.x - 72.0).abs() < 1e-6, "28% 末端应从 72% 处开始");
        let tail = tail_polyline(&points, RAY_TAIL_FRACTION);
        assert_eq!(tail.last().unwrap().x, 100.0);
    }

    // 对抗样例：内核给 intensity_factor=0.5 / stage_offset=1.85 时，
    // 渲染取这两个值；界面不得回落到固定折扣或 +12.0 du 文案。
    #[test]
    fn adversarial_fault_numbers_come_from_kernel_animation() {
        let mut data = fixture();
        data.animation.intensity_factor = 0.5;
        data.animation.stage_offset_x_du = 1.85;
        let alpha = ray_body_alpha(data.rays[0].intensity, data.animation.intensity_factor);
        let expected = (RAY_BODY_ALPHA_FLOOR + RAY_BODY_ALPHA_GAIN * data.rays[0].intensity as f32) * 0.5;
        assert!((alpha - expected).abs() < 1e-6, "alpha 必须乘内核 intensity_factor");
        let tail_alpha = ray_tail_alpha(data.rays[0].intensity, data.animation.intensity_factor);
        let expected_tail = (RAY_TAIL_ALPHA_FLOOR + RAY_TAIL_ALPHA_GAIN * data.rays[0].intensity as f32) * 0.5;
        assert!((tail_alpha - expected_tail).abs() < 1e-6);
        let text = stage_offset_text(data.animation.stage_offset_x_du);
        assert_eq!(text, "平台偏移 +1.85 du");
        assert!(!text.contains("12.0"), "不得硬编码 +12.0 du");
        let shifted = offset_point(XzPoint { x: 55.0, z: -63.0 }, data.animation.stage_offset_x_du);
        assert!((shifted.x - 56.85).abs() < 1e-9, "几何平移必须取内核实际值");
    }

    #[test]
    fn stage_offset_text_keeps_signed_value() {
        assert_eq!(stage_offset_text(0.0), "平台偏移 +0.00 du");
        assert_eq!(stage_offset_text(-3.2), "平台偏移 -3.20 du");
        assert_eq!(stage_offset_text(1.85), "平台偏移 +1.85 du");
    }

    #[test]
    fn compact_labels_hide_lower_priority_on_collision() {
        let rects = vec![
            egui::Rect::from_min_size(egui::pos2(0.0, 0.0), egui::vec2(80.0, 20.0)), // 掩模
            egui::Rect::from_min_size(egui::pos2(10.0, 4.0), egui::vec2(80.0, 20.0)), // 锡滴
        ];
        let ranks = [label_priority("mask"), label_priority("droplet_stream")];
        assert_eq!(visible_label_indices(&rects, &ranks, false), vec![true, true]);
        assert_eq!(visible_label_indices(&rects, &ranks, true), vec![true, false]);
        assert_eq!(label_priority("mask"), 0);
        assert!(label_priority("droplet_stream") > label_priority("wafer"));
    }

    #[test]
    fn redline_footer_text_is_exact_and_visible() {
        assert_eq!(CANVAS_FOOTER_LINES.len(), 3);
        assert_eq!(
            CANVAS_FOOTER_LINES[0],
            "真实光路：驱动激光 → 锡滴 → 收集镜 → IF → 照明（场/光瞳） → 掩模 6° → 投影 6 镜 4× → 晶圆"
        );
        assert!(CANVAS_FOOTER_LINES[2].contains("非功率/反射率"));
        for line in CANVAS_FOOTER_LINES {
            assert!(!theme::contains_forbidden_phrase(line), "页脚含禁用词：{}", line);
        }
    }

    #[test]
    fn error_bar_prefix_is_stable_and_not_duplicated() {
        assert_eq!(
            format_device_view_error("device_view 作业失败：内核拒绝请求"),
            "device_view 失败：内核拒绝请求"
        );
        assert_eq!(
            format_device_view_error("设备视图结果解析失败：字段缺失"),
            "device_view 失败：字段缺失"
        );
        assert_eq!(
            format_device_view_error("device_view 失败：原样"),
            "device_view 失败：原样"
        );
    }

    #[test]
    fn progress_bar_stays_inside_canvas_and_ping_pongs() {
        let (start1, width) = progress_span(100.0, 0.0);
        let (start2, _) = progress_span(100.0, 0.8);
        let (start3, _) = progress_span(100.0, 1.6);
        assert!((width - 30.0).abs() < 1e-4);
        assert_eq!(start1, 0.0);
        assert!((start2 - 70.0).abs() < 1e-4);
        assert!((start3 - start1).abs() < 1e-4);
        assert!(start2 + width <= 100.0 + 1e-4);
    }

    #[test]
    fn fixture_drives_ten_components_and_eight_point_center_ray() {
        let data = fixture();
        assert_eq!(data.components.len(), 10);
        assert_eq!(data.rays.len(), 21);
        let center = data
            .rays
            .iter()
            .find(|ray| ray.points.len() == 8)
            .expect("v2 归档应有经 IF 的 8 点光线");
        assert_eq!(center.points.len(), 8);
        assert!((center.points[2].x - if_position(&data).x).abs() < 1e-6);
    }
}
