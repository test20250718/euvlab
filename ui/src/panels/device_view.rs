//! PR6-08: XZ 前视图设备面板（教学级 L0 / 非工程级）。
//!
//! 数据来自内核 `device_view` 命令的 envelope 结果；`du`（长度）与 `tu`（时间）
//! 均为抽象教学单位，不绑定 nm/m 或物理秒。面板只做解析、绘制与交互，
//! 不直接触碰 C++ 内核；作业统一经 `JobKind::DeviceView` 进入后台队列。

#![allow(dead_code)]

use eframe::egui;
use serde::{Deserialize, Serialize};
use serde_json::Value;

/// 固定教学级声明；面板常驻显示，不随结果状态变化。
pub const DEVICE_VIEW_NOTICE: &str =
    "2D 前视图 XZ / 教学单位 du·tu / 教学级 L0 · 非工程级";

/// 与内核 `euv_device_view_validate_request` 一致的五个故障枚举。
pub const FAULT_OPTIONS: [&str; 5] = [
    "none",
    "source_power_drop",
    "stage_desync",
    "contamination_spike",
    "combined",
];

/// 内核固定输出的 10 个组件 id；解析时按顺序严格校验。
pub const COMPONENT_IDS: [&str; 10] = [
    "point_source",
    "droplet_stream",
    "laser_beam",
    "collector_mirror",
    "illumination_mirror",
    "mask",
    "projection_mirror_1",
    "projection_mirror_2",
    "wafer",
    "stage",
];

pub const SCALE_MIN: f32 = 0.25;
pub const SCALE_MAX: f32 = 8.0;
pub const PICK_RADIUS_PX: f32 = 6.0;
pub const DEFAULT_STEP_TU: f64 = 0.25;
pub const X_RANGE: (f64, f64) = (-280.0, 250.0);
pub const Z_RANGE: (f64, f64) = (-80.0, 80.0);

/// 教学视图中的 XZ 点。内核坐标 `z` 向上为正；屏幕 y 向下为正。
#[derive(Debug, Clone, Copy, PartialEq, Serialize, Deserialize)]
pub struct XzPoint {
    pub x: f64,
    pub z: f64,
}

/// 归档 fixture 中点为 `[x,z]` 数组；同时兼容 `{x,z}` 对象形式。
#[derive(Deserialize)]
#[serde(untagged)]
enum PointWire {
    Object { x: f64, z: f64 },
    Array([f64; 2]),
}

#[derive(Deserialize)]
struct ComponentWire {
    id: String,
    kind: String,
    label: String,
    points: Vec<PointWire>,
    #[serde(default)]
    fidelity_level: String,
}

#[derive(Deserialize)]
struct RayWire {
    id: u64,
    points: Vec<PointWire>,
    intensity: f64,
    bounces: u64,
    terminated_reason: String,
}

#[derive(Deserialize)]
struct HitWire {
    ray_id: u64,
    #[serde(default)]
    point: Option<PointWire>,
    #[serde(default)]
    x: Option<f64>,
    #[serde(default)]
    z: Option<f64>,
    intensity: f64,
    #[serde(default)]
    component: Option<String>,
}

#[derive(Deserialize)]
struct MetricsWire {
    ray_count: usize,
    hit_count: usize,
    throughput: f64,
    uniformity: f64,
}

#[derive(Deserialize)]
struct AnimationWire {
    droplet_z_du: f64,
    laser_phase: f64,
    laser_pulse_on: bool,
    stage_offset_x_du: f64,
    intensity_factor: f64,
    fault: String,
    #[serde(default)]
    fidelity_level: String,
}

#[derive(Deserialize)]
struct ResultWire {
    status: String,
    fidelity_level: String,
    teaching_scale: bool,
    non_engineering_grade: bool,
    plane: String,
    units: String,
    time_tu: f64,
    seed: u32,
    fault: String,
    components: Vec<ComponentWire>,
    mapping: Value,
    rays: Vec<RayWire>,
    hits: Vec<HitWire>,
    metrics: MetricsWire,
    animation: AnimationWire,
    #[serde(default)]
    notes: Vec<String>,
}

#[derive(Debug, Clone, PartialEq)]
pub struct DeviceComponent {
    pub id: String,
    pub kind: String,
    pub label: String,
    pub points: Vec<XzPoint>,
    pub fidelity_level: String,
}

#[derive(Debug, Clone, PartialEq)]
pub struct DeviceRay {
    pub id: u64,
    pub points: Vec<XzPoint>,
    pub intensity: f64,
    pub bounces: u64,
    pub terminated_reason: String,
}

#[derive(Debug, Clone, PartialEq)]
pub struct DeviceHit {
    pub ray_id: u64,
    pub point: XzPoint,
    pub intensity: f64,
    /// CLI 归档的 hit 不带 component；此时为 None，UI 点击回读时给出回退名。
    pub component: Option<String>,
}

#[derive(Debug, Clone, PartialEq)]
pub struct DeviceMetrics {
    pub ray_count: usize,
    pub hit_count: usize,
    pub throughput: f64,
    pub uniformity: f64,
}

#[derive(Debug, Clone, PartialEq)]
pub struct DeviceAnimation {
    pub droplet_z_du: f64,
    pub laser_phase: f64,
    pub laser_pulse_on: bool,
    pub stage_offset_x_du: f64,
    pub intensity_factor: f64,
    pub fault: String,
    pub fidelity_level: String,
}

/// 强类型解析结果；至少包含组件、光线、命中、指标、动画与时间/种子/故障。
#[derive(Debug, Clone, PartialEq)]
pub struct DeviceViewData {
    pub status: String,
    pub fidelity_level: String,
    pub teaching_scale: bool,
    pub non_engineering_grade: bool,
    pub plane: String,
    pub units: String,
    pub time_tu: f64,
    pub seed: u32,
    pub fault: String,
    pub components: Vec<DeviceComponent>,
    pub mapping: Value,
    pub rays: Vec<DeviceRay>,
    pub hits: Vec<DeviceHit>,
    pub metrics: DeviceMetrics,
    pub animation: DeviceAnimation,
    pub notes: Vec<String>,
}

fn finite(value: f64, path: &str) -> Result<f64, String> {
    if value.is_finite() {
        Ok(value)
    } else {
        Err(format!("device_view 结果字段 {} 必须是有限数值。", path))
    }
}

fn point_from_wire(wire: &PointWire, path: &str) -> Result<XzPoint, String> {
    let (x, z) = match wire {
        PointWire::Object { x, z } => (*x, *z),
        PointWire::Array([x, z]) => (*x, *z),
    };
    Ok(XzPoint {
        x: finite(x, &format!("{}.x", path))?,
        z: finite(z, &format!("{}.z", path))?,
    })
}

/// 解析 `euv_exec` 信封。缺字段、类型错误、非有限数值和固定 id 不匹配均返回中文错误。
pub fn parse_device_view_json(text: &str) -> Result<DeviceViewData, String> {
    let document: Value =
        serde_json::from_str(text).map_err(|e| format!("device_view 结果不是合法 JSON：{}。", e))?;
    if !document.is_object() {
        return Err("device_view 结果必须是 JSON 对象。".to_string());
    }
    if document.get("ok").and_then(Value::as_bool) != Some(true) {
        return Err("device_view 结果的 ok 必须为 true。".to_string());
    }
    let result = document
        .get("result")
        .ok_or_else(|| "device_view 结果缺少 result 对象。".to_string())?;
    if !result.is_object() {
        return Err("device_view 结果的 result 必须是对象。".to_string());
    }
    let wire: ResultWire = serde_json::from_value(result.clone()).map_err(|e| {
        format!("device_view 结果字段缺失或类型错误：{}。", e)
    })?;

    if wire.status != "ok" {
        return Err(format!("device_view 结果 status 应为 ok，实际为 {}。", wire.status));
    }
    if wire.plane != "XZ" || wire.units != "du" {
        return Err(format!(
            "device_view 结果应为 XZ 前视图 / du 单位，实际为 {} / {}。",
            wire.plane, wire.units
        ));
    }
    // 诚实性红线：面板常驻显示"教学级 L0 / 非工程级"，因此必须拒绝自相矛盾的结果，
    // 否则伪造/异常内核响应会被 UI 包装成教学级声明展示给用户。
    if wire.fidelity_level != "teaching_v0.1" {
        return Err(format!(
            "device_view 结果 fidelity_level 应为 teaching_v0.1，实际为 {}。",
            wire.fidelity_level
        ));
    }
    if !wire.teaching_scale || !wire.non_engineering_grade {
        return Err(
            "device_view 结果必须同时标记 teaching_scale=true 与 non_engineering_grade=true。"
                .to_string(),
        );
    }
    if !wire.mapping.is_object() {
        return Err("device_view 结果字段 mapping 必须是对象。".to_string());
    }
    if !FAULT_OPTIONS.contains(&wire.fault.as_str())
        || !FAULT_OPTIONS.contains(&wire.animation.fault.as_str())
    {
        return Err("device_view 结果的 fault 不是五个已知故障枚举之一。".to_string());
    }
    let time_tu = finite(wire.time_tu, "time_tu")?;
    if time_tu < 0.0 {
        return Err("device_view 结果字段 time_tu 必须 >= 0。".to_string());
    }

    let ids = wire
        .components
        .iter()
        .map(|component| component.id.as_str())
        .collect::<Vec<_>>();
    if ids != COMPONENT_IDS {
        return Err(format!(
            "device_view 结果的组件必须是固定 10 个且顺序一致，实际为 {:?}。",
            ids
        ));
    }
    let mut components = Vec::with_capacity(wire.components.len());
    for (index, component) in wire.components.iter().enumerate() {
        if component.points.is_empty() {
            return Err(format!("device_view 组件 {} 的 points 不能为空。", component.id));
        }
        let mut points = Vec::with_capacity(component.points.len());
        for (point_index, point) in component.points.iter().enumerate() {
            points.push(point_from_wire(
                point,
                &format!("components[{}].points[{}]", index, point_index),
            )?);
        }
        components.push(DeviceComponent {
            id: component.id.clone(),
            kind: component.kind.clone(),
            label: component.label.clone(),
            points,
            fidelity_level: component.fidelity_level.clone(),
        });
    }

    let mut rays = Vec::with_capacity(wire.rays.len());
    for (index, ray) in wire.rays.iter().enumerate() {
        if ray.points.is_empty() {
            return Err(format!("device_view 光线 {} 的 points 不能为空。", ray.id));
        }
        if !matches!(
            ray.terminated_reason.as_str(),
            "wafer_hit" | "missed" | "mask_absorbed"
        ) {
            return Err(format!(
                "device_view 光线 {} 的 terminated_reason 非法：{}。",
                ray.id, ray.terminated_reason
            ));
        }
        let mut points = Vec::with_capacity(ray.points.len());
        for (point_index, point) in ray.points.iter().enumerate() {
            points.push(point_from_wire(
                point,
                &format!("rays[{}].points[{}]", index, point_index),
            )?);
        }
        let intensity = finite(ray.intensity, &format!("rays[{}].intensity", index))?;
        if !(0.0..=1.0).contains(&intensity) {
            return Err(format!(
                "device_view 光线 {} 的 intensity 必须在 [0,1]，实际为 {}。",
                ray.id, intensity
            ));
        }
        rays.push(DeviceRay {
            id: ray.id,
            points,
            intensity,
            bounces: ray.bounces,
            terminated_reason: ray.terminated_reason.clone(),
        });
    }

    let mut hits = Vec::with_capacity(wire.hits.len());
    for (index, hit) in wire.hits.iter().enumerate() {
        let point = match &hit.point {
            Some(point) => point_from_wire(point, &format!("hits[{}].point", index))?,
            None => {
                let x = hit.x.ok_or_else(|| {
                    format!("device_view 命中 {} 缺少 point 或 x 字段。", index)
                })?;
                let z = hit.z.ok_or_else(|| {
                    format!("device_view 命中 {} 缺少 point 或 z 字段。", index)
                })?;
                XzPoint {
                    x: finite(x, &format!("hits[{}].x", index))?,
                    z: finite(z, &format!("hits[{}].z", index))?,
                }
            }
        };
        let intensity = finite(hit.intensity, &format!("hits[{}].intensity", index))?;
        if !(0.0..=1.0).contains(&intensity) {
            return Err(format!(
                "device_view 命中 {} 的 intensity 必须在 [0,1]，实际为 {}。",
                index, intensity
            ));
        }
        hits.push(DeviceHit {
            ray_id: hit.ray_id,
            point,
            intensity,
            component: hit.component.clone(),
        });
    }

    let throughput = finite(wire.metrics.throughput, "metrics.throughput")?;
    let uniformity = finite(wire.metrics.uniformity, "metrics.uniformity")?;
    if !(0.0..=1.0).contains(&throughput) || !(0.0..=1.0).contains(&uniformity) {
        return Err(format!(
            "device_view 指标 throughput/uniformity 必须在 [0,1]，实际为 {}/{}。",
            throughput, uniformity
        ));
    }
    let metrics = DeviceMetrics {
        ray_count: wire.metrics.ray_count,
        hit_count: wire.metrics.hit_count,
        throughput,
        uniformity,
    };
    if metrics.ray_count != rays.len() {
        return Err(format!(
            "device_view 指标 ray_count {} 与光线数 {} 不一致。",
            metrics.ray_count,
            rays.len()
        ));
    }
    if metrics.hit_count != hits.len() {
        return Err(format!(
            "device_view 指标 hit_count {} 与命中数 {} 不一致。",
            metrics.hit_count,
            hits.len()
        ));
    }

    let intensity_factor = finite(wire.animation.intensity_factor, "animation.intensity_factor")?;
    if !(0.0..=1.0).contains(&intensity_factor) {
        return Err(format!(
            "device_view 动画 intensity_factor 必须在 [0,1]，实际为 {}。",
            intensity_factor
        ));
    }
    let animation = DeviceAnimation {
        droplet_z_du: finite(wire.animation.droplet_z_du, "animation.droplet_z_du")?,
        laser_phase: finite(wire.animation.laser_phase, "animation.laser_phase")?,
        laser_pulse_on: wire.animation.laser_pulse_on,
        stage_offset_x_du: finite(wire.animation.stage_offset_x_du, "animation.stage_offset_x_du")?,
        intensity_factor,
        fault: wire.animation.fault.clone(),
        fidelity_level: wire.animation.fidelity_level.clone(),
    };

    Ok(DeviceViewData {
        status: wire.status,
        fidelity_level: wire.fidelity_level,
        teaching_scale: wire.teaching_scale,
        non_engineering_grade: wire.non_engineering_grade,
        plane: wire.plane,
        units: wire.units,
        time_tu,
        seed: wire.seed,
        fault: wire.fault,
        components,
        mapping: wire.mapping,
        rays,
        hits,
        metrics,
        animation,
        notes: wire.notes,
    })
}

/// 面板控件：每次提交都从这些值构造完整请求，不复用已有内核状态。
#[derive(Debug, Clone, PartialEq)]
pub struct DeviceViewControls {
    pub ray_count: usize,
    pub time_tu: f64,
    pub fault: usize,
    pub seed: u32,
    pub show_rays: bool,
    pub show_labels: bool,
    pub show_grid: bool,
}

impl Default for DeviceViewControls {
    fn default() -> Self {
        Self {
            ray_count: 21,
            time_tu: 0.0,
            fault: 0,
            seed: 1,
            show_rays: true,
            show_labels: true,
            show_grid: true,
        }
    }
}

pub fn fault_index(value: &str) -> usize {
    FAULT_OPTIONS
        .iter()
        .position(|candidate| *candidate == value)
        .unwrap_or(0)
}

/// 构造完整 `device_view` 请求 JSON；config 省略时用空对象。
pub fn device_view_request_json(
    controls: &DeviceViewControls,
    config: Option<&Value>,
) -> Result<String, String> {
    if !(5..=201).contains(&controls.ray_count) {
        return Err("ray_count 必须在 [5, 201] 内。".to_string());
    }
    let time_tu = finite(controls.time_tu, "time_tu")?;
    if time_tu < 0.0 {
        return Err("time_tu 必须 >= 0。".to_string());
    }
    let fault = FAULT_OPTIONS
        .get(controls.fault)
        .ok_or_else(|| "故障枚举索引越界。".to_string())?;
    let config = config.cloned().unwrap_or_else(|| Value::Object(Default::default()));
    if !config.is_object() {
        return Err("config 必须是 JSON 对象。".to_string());
    }
    serde_json::to_string(&serde_json::json!({
        "cmd": "device_view",
        "config": config,
        "time_tu": time_tu,
        "ray_count": controls.ray_count,
        "seed": controls.seed,
        "fault": fault,
    }))
    .map_err(|e| format!("device_view 请求序列化失败：{}。", e))
}

pub fn advance_time_tu(time_tu: f64, step_tu: f64) -> f64 {
    (time_tu.max(0.0) + step_tu.max(0.0)).min(1.0e9)
}

/// 播放状态机：只有 plays 且已有在途作业时，完成事件才推进时间并再次提交。
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Playback {
    pub playing: bool,
    pub waiting: bool,
}

impl Default for Playback {
    fn default() -> Self {
        Self {
            playing: false,
            waiting: false,
        }
    }
}

impl Playback {
    pub fn toggle(&mut self) -> bool {
        self.playing = !self.playing;
        self.playing
    }

    pub fn pause(&mut self) {
        self.playing = false;
        self.waiting = false;
    }

    pub fn note_submitted(&mut self) {
        self.waiting = true;
    }

    pub fn take_next(
        &mut self,
        controls: &mut DeviceViewControls,
        step_tu: f64,
    ) -> Option<DeviceViewControls> {
        if !self.playing || !self.waiting {
            return None;
        }
        self.waiting = false;
        controls.time_tu = advance_time_tu(controls.time_tu, step_tu);
        Some(controls.clone())
    }
}

pub fn clamp_scale(scale: f32) -> f32 {
    if !scale.is_finite() {
        return SCALE_MIN;
    }
    scale.clamp(SCALE_MIN, SCALE_MAX)
}

/// 页面滚轮用于滚动主界面；画布缩放只在按住 Ctrl 时生效，避免两者抢同一个滚轮事件。
pub fn zoom_scroll_delta(ctrl_held: bool, raw_scroll_y: f32) -> f32 {
    if ctrl_held {
        raw_scroll_y
    } else {
        0.0
    }
}

/// 世界坐标到屏幕坐标：`screen_y = center_y - z * scale`，`z` 越大越靠上。
pub fn world_to_screen(point: XzPoint, origin: egui::Vec2, scale: f32) -> egui::Pos2 {
    let scale = clamp_scale(scale);
    egui::pos2(
        origin.x + point.x as f32 * scale,
        origin.y - point.z as f32 * scale,
    )
}

/// 点击回读结果：光线 id、所属组件、内核坐标与相对强度。
#[derive(Debug, Clone, PartialEq)]
pub struct Pick {
    pub ray_id: u64,
    pub component: String,
    pub x: f64,
    pub z: f64,
    pub intensity: f64,
}

#[derive(Debug, Clone, PartialEq)]
pub struct PickCandidate {
    pub screen: egui::Pos2,
    pub pick: Pick,
}

/// 取屏幕距离阈值内最近的候选点；超出阈值返回 None。
pub fn pick_nearest(
    candidates: &[PickCandidate],
    click: egui::Pos2,
    threshold: f32,
) -> Option<Pick> {
    let mut best: Option<(f32, &Pick)> = None;
    for candidate in candidates {
        let distance = candidate.screen.distance(click);
        if distance <= threshold && best.map_or(true, |(current, _)| distance < current) {
            best = Some((distance, &candidate.pick));
        }
    }
    best.map(|(_, pick)| pick.clone())
}

/// 面板按钮动作；实际提交由 main.rs 完成，避免面板内同时借用控件与队列。
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum DeviceViewAction {
    None,
    Run,
    Play,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum ComponentStyle {
    PointSource,
    Droplet,
    Laser,
    Mirror,
    Mask,
    Wafer,
    Stage,
    Other,
}

fn style_for_kind(kind: &str) -> ComponentStyle {
    match kind {
        "point_source" => ComponentStyle::PointSource,
        "droplet_stream" => ComponentStyle::Droplet,
        "laser_beam" => ComponentStyle::Laser,
        "mirror_polyline" => ComponentStyle::Mirror,
        "mask_segment" => ComponentStyle::Mask,
        "wafer_segment" => ComponentStyle::Wafer,
        "stage" => ComponentStyle::Stage,
        _ => ComponentStyle::Other,
    }
}

fn component_color(style: ComponentStyle) -> egui::Color32 {
    match style {
        ComponentStyle::PointSource => egui::Color32::from_rgb(255, 215, 80),
        ComponentStyle::Droplet => egui::Color32::from_rgb(90, 205, 255),
        ComponentStyle::Laser => egui::Color32::from_rgb(255, 125, 85),
        ComponentStyle::Mirror => egui::Color32::from_rgb(125, 180, 255),
        ComponentStyle::Mask => egui::Color32::from_rgb(205, 145, 255),
        ComponentStyle::Wafer => egui::Color32::from_rgb(100, 220, 145),
        ComponentStyle::Stage => egui::Color32::from_rgb(165, 175, 195),
        ComponentStyle::Other => egui::Color32::LIGHT_GRAY,
    }
}

fn component_width(style: ComponentStyle) -> f32 {
    match style {
        ComponentStyle::PointSource | ComponentStyle::Droplet => 1.6,
        ComponentStyle::Stage => 1.4,
        _ => 3.0,
    }
}

fn ray_color(reason: &str, intensity: f64) -> egui::Color32 {
    let alpha = (45.0 + 200.0 * intensity.clamp(0.0, 1.0)) as u8;
    match reason {
        "wafer_hit" => egui::Color32::from_rgba_premultiplied(100, 225, 140, alpha),
        "mask_absorbed" => egui::Color32::from_rgba_premultiplied(255, 110, 110, alpha),
        "missed" => egui::Color32::from_rgba_premultiplied(150, 170, 205, alpha),
        _ => egui::Color32::from_rgba_premultiplied(240, 210, 100, alpha),
    }
}

fn component_name_for_point(data: &DeviceViewData, point: XzPoint) -> String {
    let mut best: Option<(f64, &DeviceComponent)> = None;
    for component in &data.components {
        for vertex in &component.points {
            let distance = (vertex.x - point.x).hypot(vertex.z - point.z);
            if best.map_or(true, |(current, _)| distance < current) {
                best = Some((distance, component));
            }
        }
    }
    match best {
        Some((_, component)) => component.id.clone(),
        None => "未知组件".to_string(),
    }
}

pub struct DeviceViewPanel {
    pub controls: DeviceViewControls,
    pub data: Option<DeviceViewData>,
    pub error: Option<String>,
    pub picked: Option<Pick>,
    pub playback: Playback,
    pub step_tu: f64,
    zoom: f32,
    origin: Option<egui::Vec2>,
}

impl Default for DeviceViewPanel {
    fn default() -> Self {
        Self {
            controls: DeviceViewControls::default(),
            data: None,
            error: None,
            picked: None,
            playback: Playback::default(),
            step_tu: DEFAULT_STEP_TU,
            zoom: 1.0,
            origin: None,
        }
    }
}

impl DeviceViewPanel {
    pub fn set_data(&mut self, data: DeviceViewData) {
        self.controls.fault = fault_index(&data.animation.fault);
        self.controls.time_tu = data.time_tu;
        self.controls.seed = data.seed;
        self.data = Some(data);
        self.error = None;
    }

    pub fn set_error(&mut self, error: String) {
        self.error = Some(error);
        self.data = None;
        self.picked = None;
    }

    pub fn clear_error(&mut self) {
        self.error = None;
    }

    pub fn playing(&self) -> bool {
        self.playback.playing
    }

    pub fn pause(&mut self) {
        self.playback.pause();
    }

    pub fn note_submitted(&mut self) {
        self.playback.note_submitted();
    }

    /// 完成事件后由 main.rs 调用：播放中才推进时间并返回下一次完整请求参数。
    pub fn take_next_playback(&mut self) -> Option<DeviceViewControls> {
        let step = self.step_tu;
        let controls = &mut self.controls;
        self.playback.take_next(controls, step)
    }

    /// 绘制控件与画布；返回需要 main.rs 提交的作业动作。
    pub fn ui(
        &mut self,
        ui: &mut egui::Ui,
    ) -> DeviceViewAction {
        ui.label(DEVICE_VIEW_NOTICE);
        ui.label("画布：拖拽平移；Ctrl+滚轮缩放（普通滚轮滚动页面）");
        ui.horizontal(|ui| {
            ui.label("光线数");
            ui.add(egui::Slider::new(&mut self.controls.ray_count, 5..=201));
            ui.label("时间 tu");
            ui.add(
                egui::DragValue::new(&mut self.controls.time_tu)
                    .speed(0.05)
                    .range(0.0..=1.0e6),
            );
        });
        ui.horizontal(|ui| {
            ui.label("种子");
            ui.add(egui::DragValue::new(&mut self.controls.seed).speed(1.0));
            egui::ComboBox::from_label("故障")
                .selected_text(FAULT_OPTIONS[self.controls.fault.min(4)])
                .show_ui(ui, |ui| {
                    for (index, name) in FAULT_OPTIONS.iter().enumerate() {
                        ui.selectable_value(&mut self.controls.fault, index, *name);
                    }
                });
        });
        ui.horizontal(|ui| {
            ui.checkbox(&mut self.controls.show_rays, "光线");
            ui.checkbox(&mut self.controls.show_labels, "标签");
            ui.checkbox(&mut self.controls.show_grid, "网格");
            ui.label(format!("播放步长 tu：{:.2}", self.step_tu));
        });

        let mut action = DeviceViewAction::None;
        ui.horizontal(|ui| {
            if ui.button("运行一次").clicked() {
                action = DeviceViewAction::Run;
            }
            let text = if self.playback.playing { "暂停" } else { "播放" };
            if ui.button(text).clicked() {
                if self.playback.toggle() {
                    action = DeviceViewAction::Play;
                }
            }
            if ui.button("清除选中").clicked() {
                self.picked = None;
            }
        });
        if let Some(error) = &self.error {
            ui.colored_label(egui::Color32::from_rgb(200, 60, 60), error);
        }

        let data = match self.data.as_ref() {
            Some(data) => data,
            None => {
                ui.separator();
                ui.label("尚未收到 device_view 结果；点击“运行一次”或“播放”提交作业。");
                return action;
            }
        };

        let size = egui::vec2(ui.available_width().max(420.0), 330.0);
        let (rect, response) = ui.allocate_exact_size(size, egui::Sense::click_and_drag());
        let base_scale = (rect.width() / 560.0).min(rect.height() / 190.0);
        let origin = *self
            .origin
            .get_or_insert(egui::vec2(
                rect.center().x + 15.0 * base_scale,
                rect.center().y,
            ));

        let ctrl_held = ui.ctx().input(|input| input.modifiers.ctrl);
        let raw_scroll = ui.ctx().input(|input| input.raw_scroll_delta.y);
        let scroll = zoom_scroll_delta(ctrl_held, raw_scroll);
        if response.hovered() && scroll.abs() > 0.0 {
            let old_zoom = clamp_scale(self.zoom);
            let new_zoom = clamp_scale(self.zoom * (-scroll * 0.0015).exp());
            let ratio = new_zoom / old_zoom;
            if let Some(pointer) = ui.ctx().pointer_hover_pos() {
                let pointer_vec = pointer.to_vec2();
                self.origin = Some(origin + (pointer_vec - origin) * (1.0 - ratio));
            }
            self.zoom = new_zoom;
        }
        if response.dragged() {
            self.origin = Some(origin + response.drag_delta());
        }
        let origin = self.origin.unwrap_or(origin);
        let scale = clamp_scale(base_scale * clamp_scale(self.zoom));
        let painter = ui.painter().with_clip_rect(rect);

        // 网格与 du 刻度。
        if self.controls.show_grid {
            let mut x = -250.0;
            while x <= 250.0 {
                let from = world_to_screen(XzPoint { x, z: Z_RANGE.0 }, origin, scale);
                let to = world_to_screen(XzPoint { x, z: Z_RANGE.1 }, origin, scale);
                painter.line_segment(
                    [from, to],
                    egui::Stroke::new(0.6_f32, egui::Color32::from_rgba_premultiplied(110, 130, 160, 90)),
                );
                painter.text(
                    egui::pos2(from.x + 2.0, rect.bottom() - 12.0),
                    egui::Align2::LEFT_CENTER,
                    format!("{}", x as i32),
                    egui::FontId::proportional(10.0),
                    egui::Color32::from_gray(150),
                );
                x += 50.0;
            }
            let mut z = -80.0;
            while z <= 80.0 {
                let from = world_to_screen(XzPoint { x: X_RANGE.0, z }, origin, scale);
                let to = world_to_screen(XzPoint { x: X_RANGE.1, z }, origin, scale);
                painter.line_segment(
                    [from, to],
                    egui::Stroke::new(0.6_f32, egui::Color32::from_rgba_premultiplied(110, 130, 160, 90)),
                );
                painter.text(
                    egui::pos2(rect.left() + 4.0, from.y - 6.0),
                    egui::Align2::LEFT_CENTER,
                    format!("{}", z as i32),
                    egui::FontId::proportional(10.0),
                    egui::Color32::from_gray(150),
                );
                z += 20.0;
            }
        }

        // 组件折线；stage 是闭合示意框，point_source 是单点。
        for component in &data.components {
            let style = style_for_kind(&component.kind);
            let color = component_color(style);
            let screen: Vec<egui::Pos2> = component
                .points
                .iter()
                .map(|point| world_to_screen(*point, origin, scale))
                .collect();
            if style == ComponentStyle::Stage {
                let mut closed = screen.clone();
                if let Some(first) = screen.first() {
                    closed.push(*first);
                }
                painter.line(closed, egui::Stroke::new(component_width(style), color));
            } else if screen.len() == 1 {
                painter.circle_filled(screen[0], 5.0, color);
            } else {
                painter.line(screen.clone(), egui::Stroke::new(component_width(style), color));
            }
            if self.controls.show_labels {
                if let Some(first) = screen.first() {
                    painter.text(
                        egui::pos2(first.x + 6.0, first.y - 14.0),
                        egui::Align2::LEFT_CENTER,
                        &component.label,
                        egui::FontId::proportional(11.0),
                        color,
                    );
                }
            }
        }

        let mut candidates: Vec<PickCandidate> = Vec::new();

        // 光线路径：按 terminated_reason 分色，透明度按相对强度。
        if self.controls.show_rays {
            for ray in &data.rays {
                let screen: Vec<egui::Pos2> = ray
                    .points
                    .iter()
                    .map(|point| world_to_screen(*point, origin, scale))
                    .collect();
                painter.line(
                    screen.clone(),
                    egui::Stroke::new(1.4_f32, ray_color(&ray.terminated_reason, ray.intensity)),
                );
                for (point, pos) in ray.points.iter().zip(screen.iter()) {
                    candidates.push(PickCandidate {
                        screen: *pos,
                        pick: Pick {
                            ray_id: ray.id,
                            component: component_name_for_point(data, *point),
                            x: point.x,
                            z: point.z,
                            intensity: ray.intensity,
                        },
                    });
                }
            }
        }

        // 命中点：黄色实心圆；点击可回读 ray_id / component / x / z / intensity。
        for hit in &data.hits {
            let pos = world_to_screen(hit.point, origin, scale);
            painter.circle_filled(pos, 4.5, egui::Color32::from_rgb(255, 225, 75));
            painter.circle_filled(pos, 1.6, egui::Color32::from_rgb(90, 60, 20));
            candidates.push(PickCandidate {
                screen: pos,
                pick: Pick {
                    ray_id: hit.ray_id,
                    component: hit
                        .component
                        .clone()
                        .unwrap_or_else(|| component_name_for_point(data, hit.point)),
                    x: hit.point.x,
                    z: hit.point.z,
                    intensity: hit.intensity,
                },
            });
        }

        if response.clicked() {
            let click = ui.ctx().pointer_interact_pos().unwrap_or(rect.center());
            self.picked = pick_nearest(&candidates, click, PICK_RADIUS_PX);
        }
        if let Some(picked) = &self.picked {
            ui.label(format!(
                "选中：ray_id={} / component={} / x={:.3} du / z={:.3} du / intensity={:.4}",
                picked.ray_id, picked.component, picked.x, picked.z, picked.intensity
            ));
        } else {
            ui.label("点击命中点或光线顶点可读取坐标；滚轮缩放，拖动画布平移。");
        }
        ui.label(format!(
            "光线 {} / 命中 {} / 吞吐 {:.4} / 均匀度 {:.4} / 动画：锡滴 z={:.3} du，激光相位={:.4}，脉冲={}，平台偏移={:.3} du",
            data.metrics.ray_count,
            data.metrics.hit_count,
            data.metrics.throughput,
            data.metrics.uniformity,
            data.animation.droplet_z_du,
            data.animation.laser_phase,
            data.animation.laser_pulse_on,
            data.animation.stage_offset_x_du,
        ));
        action
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const DEFAULT_FIXTURE: &str = include_str!(concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../data/examples/cli_outputs/device_view_default.json"
    ));
    const SOURCE_DROP_FIXTURE: &str = include_str!(concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../data/examples/cli_outputs/device_view_source_drop.json"
    ));

    #[test]
    fn parse_real_cli_fixture_has_ten_components_and_21_rays() {
        let data = parse_device_view_json(DEFAULT_FIXTURE).expect("默认 CLI 归档必须解析成功");
        assert_eq!(data.components.len(), 10);
        assert_eq!(
            data.components.iter().map(|c| c.id.as_str()).collect::<Vec<_>>(),
            COMPONENT_IDS
        );
        assert_eq!(data.rays.len(), 21);
        assert_eq!(data.metrics.ray_count, 21);
        assert_eq!(data.hits.len(), data.metrics.hit_count);
        assert_eq!(data.plane, "XZ");
        assert_eq!(data.units, "du");
        assert!(data.teaching_scale && data.non_engineering_grade);
        assert_eq!(data.components[0].id, "point_source");
        assert_eq!(data.components[0].points.len(), 1);
        // PR7-04 归档已更新为布局 v2：光源锚点 (-176,0)，旧链式 (-220,0) 是有意变更。
        assert_eq!(data.components[0].points[0], XzPoint { x: -176.0, z: 0.0 });
        let data = parse_device_view_json(SOURCE_DROP_FIXTURE).expect("故障归档必须解析成功");
        assert_eq!(data.fault, "source_power_drop");
        assert_eq!(data.animation.fault, "source_power_drop");
        assert!(!data.animation.laser_pulse_on);
    }

    #[test]
    fn ctrl_gates_canvas_zoom_scroll() {
        // 普通滚轮交给主界面滚动区域，只有按住 Ctrl 才用于画布缩放。
        assert_eq!(zoom_scroll_delta(false, 12.5), 0.0);
        assert_eq!(zoom_scroll_delta(true, -3.0), -3.0);
        assert_eq!(zoom_scroll_delta(true, 0.0), 0.0);
    }

    #[test]
    fn parse_rejects_missing_field_and_wrong_type() {
        let missing: Value = {
            let mut value: Value = serde_json::from_str(DEFAULT_FIXTURE).unwrap();
            value["result"].as_object_mut().unwrap().remove("rays");
            value
        };
        let error = parse_device_view_json(&missing.to_string()).unwrap_err();
        assert!(error.contains("rays"), "缺字段错误应指出字段：{}", error);

        let wrong: Value = {
            let mut value: Value = serde_json::from_str(DEFAULT_FIXTURE).unwrap();
            value["result"]["metrics"]["ray_count"] = Value::String("21".to_string());
            value
        };
        assert!(parse_device_view_json(&wrong.to_string())
            .unwrap_err()
            .contains("类型"));

        let bad_envelope = r#"{"ok":false,"result":{}}"#;
        assert!(parse_device_view_json(bad_envelope)
            .unwrap_err()
            .contains("ok"));
    }

    #[test]
    fn z_axis_points_up_on_screen() {
        let origin = egui::vec2(300.0, 200.0);
        let up = world_to_screen(XzPoint { x: 0.0, z: 10.0 }, origin, 1.0);
        let down = world_to_screen(XzPoint { x: 0.0, z: -10.0 }, origin, 1.0);
        assert!(up.y < down.y, "z 越大屏幕 y 越小（越靠上）");
        assert_eq!(up.x, down.x);
        assert_eq!(up.y, 190.0);
        assert_eq!(down.y, 210.0);
    }

    #[test]
    fn zoom_scale_is_clamped() {
        assert_eq!(clamp_scale(99.0), SCALE_MAX);
        assert_eq!(clamp_scale(0.001), SCALE_MIN);
        assert_eq!(clamp_scale(f32::NAN), SCALE_MIN);
        assert_eq!(clamp_scale(2.0), 2.0);
        let p = world_to_screen(XzPoint { x: -280.0, z: 80.0 }, egui::Vec2::ZERO, 99.0);
        assert!((p.x + 280.0 * SCALE_MAX).abs() < 1e-4);
    }

    fn candidate(ray_id: u64, component: &str, screen: egui::Pos2) -> PickCandidate {
        PickCandidate {
            screen,
            pick: Pick {
                ray_id,
                component: component.to_string(),
                x: 250.0,
                z: -40.0,
                intensity: 0.5,
            },
        }
    }

    #[test]
    fn hit_pick_selects_nearest_within_threshold() {
        let candidates = vec![
            candidate(9, "wafer", egui::pos2(100.0, 100.0)),
            candidate(10, "wafer", egui::pos2(120.0, 100.0)),
        ];
        let picked = pick_nearest(&candidates, egui::pos2(118.0, 101.0), PICK_RADIUS_PX)
            .expect("阈值内应命中最近点");
        assert_eq!(picked.ray_id, 10);
        assert_eq!(picked.component, "wafer");
        assert!(pick_nearest(&candidates, egui::pos2(200.0, 200.0), PICK_RADIUS_PX).is_none());
    }

    #[test]
    fn playback_stops_advancing_after_pause() {
        let mut panel = DeviceViewPanel::default();
        assert!(!panel.playing());
        panel.note_submitted();
        assert!(panel.take_next_playback().is_none(), "未播放时不得提交新作业");

        assert!(panel.playback.toggle());
        panel.note_submitted();
        let next = panel.take_next_playback().expect("播放中完成事件应推进时间");
        assert_eq!(next.time_tu, DEFAULT_STEP_TU);
        assert!(panel.take_next_playback().is_none(), "无在途作业不得重复提交");

        panel.pause();
        panel.note_submitted();
        assert!(!panel.playing());
        assert!(panel.take_next_playback().is_none(), "暂停后必须停止提交");
        assert_eq!(panel.controls.time_tu, DEFAULT_STEP_TU);
    }

    #[test]
    fn fault_controls_map_to_request_json() {
        let mut controls = DeviceViewControls::default();
        for (index, name) in FAULT_OPTIONS.iter().enumerate() {
            controls.fault = index;
            let request = device_view_request_json(&controls, None)
                .unwrap_or_else(|e| panic!("故障 {} 请求构造失败：{}", name, e));
            let document: Value = serde_json::from_str(&request).unwrap();
            assert_eq!(document["cmd"], "device_view");
            assert_eq!(document["fault"], *name);
            assert_eq!(document["ray_count"], 21);
            assert_eq!(document["seed"], 1);
        }
        assert_eq!(fault_index("stage_desync"), 2);
        assert_eq!(fault_index("unknown"), 0);

        controls.ray_count = 4;
        assert!(device_view_request_json(&controls, None)
            .unwrap_err()
            .contains("[5, 201]"));
        controls.ray_count = 21;
        controls.time_tu = -1.0;
        assert!(device_view_request_json(&controls, None)
            .unwrap_err()
            .contains(">= 0"));
    }

    // 架构师对抗样例：面板常驻"教学级 L0 / 非工程级"声明，伪造或自相矛盾的结果必须被拒绝，
    // 否则 UI 会把非教学级数据包装成教学级声明展示。
    #[test]
    fn parse_rejects_dishonest_or_out_of_range_fields() {
        let mutate = |path: &str, value: Value| -> String {
            let mut document: Value = serde_json::from_str(DEFAULT_FIXTURE).unwrap();
            // 测试路径统一写为以 / 开头的 JSON Pointer，拼到 /result 之后。
            let pointer = format!("/result{}", path);
            *document.pointer_mut(&pointer).expect("测试路径必须存在") = value;
            document.to_string()
        };

        let cases: Vec<(&str, Value, &str)> = vec![
            ("/teaching_scale", Value::Bool(false), "teaching_scale"),
            (
                "/non_engineering_grade",
                Value::Bool(false),
                "non_engineering_grade",
            ),
            (
                "/fidelity_level",
                Value::String("engineering_v1".to_string()),
                "fidelity_level",
            ),
            ("/plane", Value::String("YZ".to_string()), "XZ 前视图"),
            (
                "/rays/0/terminated_reason",
                Value::String("unknown".to_string()),
                "terminated_reason",
            ),
            ("/rays/0/intensity", serde_json::json!(1.5), "[0,1]"),
            ("/hits/0/intensity", serde_json::json!(-0.2), "[0,1]"),
            ("/metrics/throughput", serde_json::json!(2.0), "[0,1]"),
            (
                "/animation/intensity_factor",
                serde_json::json!(-0.1),
                "[0,1]",
            ),
        ];
        for (path, value, expected) in cases {
            let text = mutate(path, value);
            let error = parse_device_view_json(&text).err().unwrap_or_else(|| {
                panic!("字段 {} 的非法值必须被拒绝，但解析成功", path)
            });
            assert!(
                error.contains(expected),
                "字段 {} 的错误应指出 {}，实际：{}",
                path,
                expected,
                error
            );
        }
    }

    #[test]
    fn request_construction_rejects_bad_fault_and_config() {
        let mut controls = DeviceViewControls::default();
        controls.fault = 5;
        assert!(device_view_request_json(&controls, None)
            .unwrap_err()
            .contains("越界"));
        controls.fault = 0;
        controls.ray_count = 202;
        assert!(device_view_request_json(&controls, None)
            .unwrap_err()
            .contains("[5, 201]"));
        controls.ray_count = 21;
        controls.time_tu = f64::NAN;
        assert!(device_view_request_json(&controls, None)
            .unwrap_err()
            .contains("有限"));
        controls.time_tu = 0.0;
        assert!(device_view_request_json(&controls, Some(&serde_json::json!([1, 2])))
            .unwrap_err()
            .contains("对象"));
    }

    #[test]
    fn advance_time_clamps_at_bounds() {
        assert_eq!(advance_time_tu(1.0e9, 10.0), 1.0e9);
        assert_eq!(advance_time_tu(-5.0, -1.0), 0.0);
        assert_eq!(advance_time_tu(1.0, f64::NAN), 1.0);
    }
}
