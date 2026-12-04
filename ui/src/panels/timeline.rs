//! PR5-06: 时间轴回放面板（教学级 L0 / 非工程级）。
//!
//! 数据来自内核 `scenario` 命令的 envelope 结果；时间单位 tu 是教学抽象单位，
//! 不绑定物理秒。故障与时间轴均为教学假设（source="assumption"）模型，
//! 不声明物理精度等级、不声明实测地位。客户数据不上传。
//! 纯逻辑（解析、播放推进、定位）与 egui 绘制分离，无 DLL 也能单测。

use eframe::egui;
use serde::Deserialize;
use serde_json::Value;

/// 固定教学级声明；不出现肯定式精度话术。
pub const TIMELINE_NOTICE: &str =
    "教学级 L0 / 非工程级：故障与时间轴回放为教学假设（source=assumption）模型；tu 不绑定物理秒；不声明物理精度等级，不作为工程判断依据。";

const FAULT_KINDS: [&str; 5] = [
    "none",
    "source_power_drop",
    "stage_desync",
    "contamination_spike",
    "combined",
];

#[derive(Debug, Clone, PartialEq, Deserialize)]
pub struct ScenarioEvent {
    pub id: String,
    pub time: f64,
    pub magnitude: f64,
    pub duration: f64,
}

#[derive(Debug, Clone, PartialEq, Deserialize)]
pub struct ScenarioSample {
    pub time: f64,
    pub source_power_factor: f64,
    pub sync_error: f64,
    pub transmission_factor: f64,
    pub source_drop_active: bool,
    pub desync_active: bool,
    pub contamination_spike_active: bool,
}

#[derive(Debug, Clone, PartialEq, Deserialize)]
pub struct TimelineTraceEvent {
    pub id: String,
    pub time: f64,
    pub sequence: u64,
    pub payload: String,
}

#[derive(Debug, Clone, PartialEq, Deserialize)]
pub struct TimelineData {
    pub step_tu: f64,
    pub end_time: f64,
    pub processed_events: Vec<TimelineTraceEvent>,
    pub pending_count: usize,
}

#[derive(Debug, Clone, PartialEq, Deserialize)]
pub struct ScenarioData {
    pub status: String,
    pub fidelity_level: String,
    pub teaching_scale: bool,
    pub non_engineering_grade: bool,
    pub scenario: String,
    pub seed: u32,
    pub sample_count: usize,
    pub sample_period_tu: f64,
    pub end_time: f64,
    pub events: Vec<ScenarioEvent>,
    pub samples: Vec<ScenarioSample>,
    pub timeline: TimelineData,
    pub script: String,
    #[serde(default)]
    pub notes: Vec<String>,
}

fn field<'a>(object: &'a Value, key: &str) -> Result<&'a Value, String> {
    object
        .get(key)
        .ok_or_else(|| format!("scenario 结果缺少字段 {}。", key))
}

fn field_str(object: &Value, key: &str) -> Result<String, String> {
    field(object, key)?
        .as_str()
        .map(str::to_string)
        .ok_or_else(|| format!("scenario 结果字段 {} 必须是字符串。", key))
}

fn field_bool(object: &Value, key: &str) -> Result<bool, String> {
    field(object, key)?
        .as_bool()
        .ok_or_else(|| format!("scenario 结果字段 {} 必须是布尔值。", key))
}

fn field_f64(object: &Value, key: &str) -> Result<f64, String> {
    let value = field(object, key)?
        .as_f64()
        .ok_or_else(|| format!("scenario 结果字段 {} 必须是数字。", key))?;
    if !value.is_finite() {
        return Err(format!("scenario 结果字段 {} 必须是有限数字。", key));
    }
    Ok(value)
}

fn field_u64(object: &Value, key: &str) -> Result<u64, String> {
    field(object, key)?
        .as_u64()
        .ok_or_else(|| format!("scenario 结果字段 {} 必须是非负整数。", key))
}

fn parse_list<T: for<'de> Deserialize<'de>>(
    object: &Value,
    key: &str,
) -> Result<Vec<T>, String> {
    let array = field(object, key)?
        .as_array()
        .ok_or_else(|| format!("scenario 结果字段 {} 必须是数组。", key))?;
    serde_json::from_value::<Vec<T>>(Value::Array(array.clone()))
        .map_err(|e| format!("scenario 结果字段 {} 元素类型错误：{}。", key, e))
}

/// 解析内核 envelope：ok=true 且 result 为对象；缺字段/类型错给出可读错误。
pub fn parse_scenario_json(text: &str) -> Result<ScenarioData, String> {
    let document: Value = serde_json::from_str(text)
        .map_err(|e| format!("scenario 结果不是合法 JSON：{}。", e))?;
    if document.get("ok").and_then(Value::as_bool) != Some(true) {
        return Err("scenario 结果的 ok 必须为 true。".to_string());
    }
    let result = document
        .get("result")
        .ok_or_else(|| "scenario 结果缺少 result 对象。".to_string())?;
    if !result.is_object() {
        return Err("scenario 结果的 result 必须是对象。".to_string());
    }

    let sample_count = usize::try_from(field_u64(result, "sample_count")?)
        .map_err(|_| "scenario 结果字段 sample_count 超出平台范围。".to_string())?;
    let seed = u32::try_from(field_u64(result, "seed")?)
        .map_err(|_| "scenario 结果字段 seed 超出 uint32 范围。".to_string())?;
    let sample_period_tu = field_f64(result, "sample_period_tu")?;
    let end_time = field_f64(result, "end_time")?;
    if sample_count < 2 {
        return Err("scenario 结果字段 sample_count 必须 >= 2。".to_string());
    }
    if !(sample_period_tu > 0.0) {
        return Err("scenario 结果字段 sample_period_tu 必须 > 0。".to_string());
    }

    let events = parse_list::<ScenarioEvent>(result, "events")?;
    let samples = parse_list::<ScenarioSample>(result, "samples")?;
    if samples.len() != sample_count {
        return Err(format!(
            "scenario 结果 samples 数量 {} 与 sample_count {} 不一致。",
            samples.len(),
            sample_count
        ));
    }
    let timeline_value = field(result, "timeline")?;
    let timeline = TimelineData {
        step_tu: field_f64(timeline_value, "step_tu")?,
        end_time: field_f64(timeline_value, "end_time")?,
        processed_events: parse_list::<TimelineTraceEvent>(
            timeline_value,
            "processed_events",
        )?,
        pending_count: usize::try_from(field_u64(timeline_value, "pending_count")?)
            .map_err(|_| "scenario 结果字段 pending_count 超出平台范围。".to_string())?,
    };
    let notes = result
        .get("notes")
        .and_then(Value::as_array)
        .map(|values| {
            values
                .iter()
                .filter_map(|value| value.as_str().map(str::to_string))
                .collect::<Vec<_>>()
        })
        .unwrap_or_default();

    for event in &events {
        if !event.time.is_finite() || !event.magnitude.is_finite() ||
            !event.duration.is_finite()
        {
            return Err("scenario 结果 events 含非有限数字。".to_string());
        }
    }
    for sample in &samples {
        if !sample.time.is_finite() || !sample.source_power_factor.is_finite() ||
            !sample.sync_error.is_finite() || !sample.transmission_factor.is_finite()
        {
            return Err("scenario 结果 samples 含非有限数字。".to_string());
        }
    }

    Ok(ScenarioData {
        status: field_str(result, "status")?,
        fidelity_level: field_str(result, "fidelity_level")?,
        teaching_scale: field_bool(result, "teaching_scale")?,
        non_engineering_grade: field_bool(result, "non_engineering_grade")?,
        scenario: field_str(result, "scenario")?,
        seed,
        sample_count,
        sample_period_tu,
        end_time,
        events,
        samples,
        timeline,
        script: field_str(result, "script")?,
        notes,
    })
}

#[derive(Debug, Clone, PartialEq)]
pub struct TimelineView {
    pub data: Option<ScenarioData>,
    pub current_time: f64,
    pub playing: bool,
    pub selected_event: Option<usize>,
    pub fault_kind: String,
    pub seed: u32,
    pub sample_count: usize,
    pub period: f64,
    pub load_error: Option<String>,
}

impl Default for TimelineView {
    fn default() -> Self {
        Self {
            data: None,
            current_time: 0.0,
            playing: false,
            selected_event: None,
            fault_kind: "combined".to_string(),
            seed: 1u32,
            sample_count: 32usize,
            period: 1.0f64,
            load_error: None,
        }
    }
}

impl TimelineView {
    /// 载入结果：current_time 夹到 [0, end_time]，清除事件选择。
    pub fn set_data(&mut self, data: ScenarioData) {
        self.current_time = if data.end_time.is_finite() && data.end_time > 0.0 {
            self.current_time.clamp(0.0, data.end_time)
        } else {
            0.0
        };
        self.playing = false;
        self.selected_event = None;
        self.fault_kind = data.scenario.clone();
        self.seed = data.seed;
        self.sample_count = data.sample_count;
        self.period = data.sample_period_tu;
        self.load_error = None;
        self.data = Some(data);
    }

    pub fn toggle_play(&mut self) {
        if self.playing {
            self.playing = false;
            return;
        }
        if let Some(data) = self.data.as_ref() {
            if self.current_time >= data.end_time {
                self.current_time = 0.0;
            }
        }
        self.playing = true;
    }

    /// 到终点自动暂停；没有数据或 dt<=0 时不改变状态。
    pub fn advance(&mut self, dt: f64) {
        if !self.playing || !dt.is_finite() || dt <= 0.0 {
            return;
        }
        let end = match self.data.as_ref() {
            Some(data) => data.end_time.max(0.0),
            None => return,
        };
        self.current_time = (self.current_time + dt).min(end);
        if self.current_time >= end {
            self.current_time = end;
            self.playing = false;
        }
    }

    /// 手动定位：夹到 [0, end_time]，清除故障标记选择。
    pub fn seek(&mut self, time: f64) {
        if !time.is_finite() {
            return;
        }
        let end = match self.data.as_ref() {
            Some(data) => data.end_time.max(0.0),
            None => return,
        };
        self.current_time = time.clamp(0.0, end);
        self.selected_event = None;
        self.playing = false;
    }

    /// 当前时间最接近的采样点下标。
    pub fn sample_index_at_current(&self) -> Option<usize> {
        let data = self.data.as_ref()?;
        if data.samples.is_empty() {
            return None;
        }
        let mut best = 0usize;
        let mut distance = (data.samples[0].time - self.current_time).abs();
        for (index, sample) in data.samples.iter().enumerate().skip(1) {
            let candidate = (sample.time - self.current_time).abs();
            if candidate < distance {
                best = index;
                distance = candidate;
            }
        }
        Some(best)
    }

    /// 当前时间最接近的事件下标。
    pub fn event_index_at_current(&self) -> Option<usize> {
        let data = self.data.as_ref()?;
        let mut best = None;
        let mut distance = f64::INFINITY;
        for (index, event) in data.events.iter().enumerate() {
            let candidate = (event.time - self.current_time).abs();
            if candidate < distance {
                best = Some(index);
                distance = candidate;
            }
        }
        best
    }

    /// 点击故障标记：定位到事件时间并记录选择。
    pub fn select_event(&mut self, index: usize) {
        let time = match self.data.as_ref().and_then(|data| data.events.get(index)) {
            Some(event) => event.time,
            None => return,
        };
        self.current_time = time;
        self.selected_event = Some(index);
        self.playing = false;
    }

    /// 组装 scenario 请求；只含当前面板字段，其余使用内核默认值。
    pub fn request_json(&self) -> String {
        let request = serde_json::json!({
            "cmd": "scenario",
            "fault": self.fault_kind,
            "config": {
                "seed": self.seed,
                "sample_count": self.sample_count,
                "sample_period_tu": self.period,
            }
        });
        request.to_string()
    }

    /// 纯逻辑绘制；submit 回调负责构造 JobRequest 并提交到既有 TaskQueue。
    pub fn ui(
        &mut self,
        ui: &mut egui::Ui,
        submit: &mut dyn FnMut(&str) -> Result<(), String>,
    ) {
        ui.horizontal(|ui| {
            ui.label("故障类型");
            let current = self.fault_kind.clone();
            egui::ComboBox::from_id_salt("timeline_fault_kind")
                .selected_text(current.clone())
                .show_ui(ui, |ui| {
                    for kind in FAULT_KINDS {
                        if ui.selectable_label(current == kind, kind).clicked() {
                            self.fault_kind = kind.to_string();
                        }
                    }
                });
        });
        ui.horizontal(|ui| {
            ui.label("seed");
            ui.add(egui::DragValue::new(&mut self.seed).speed(1.0));
            ui.label("sample_count");
            ui.add(egui::DragValue::new(&mut self.sample_count).speed(1.0).range(2..=4096));
            ui.label("period (tu)");
            ui.add(
                egui::DragValue::new(&mut self.period)
                    .speed(0.01)
                    .range(0.001..=1000.0),
            );
        });
        if ui.button("加载回放").clicked() {
            match submit(self.request_json().as_str()) {
                Ok(()) => self.load_error = None,
                Err(e) => self.load_error = Some(format!("提交回放失败：{}", e)),
            }
        }
        if let Some(error) = self.load_error.as_ref() {
            ui.colored_label(egui::Color32::from_rgb(200, 60, 60), error);
        }
        ui.separator();

        let end = self.data.as_ref().map(|d| d.end_time.max(0.0)).unwrap_or(0.0);
        ui.horizontal(|ui| {
            if ui.button(if self.playing { "暂停" } else { "播放" }).clicked() {
                self.toggle_play();
            }
            if ui.button("上一步").clicked() {
                let step = self.data.as_ref().map(|d| d.timeline.step_tu).unwrap_or(1.0);
                self.seek(self.current_time - step);
            }
            if ui.button("下一步").clicked() {
                let step = self.data.as_ref().map(|d| d.timeline.step_tu).unwrap_or(1.0);
                self.seek(self.current_time + step);
            }
        });
        // Slider 用临时值接收拖动，再统一走 seek：拖动必须暂停播放并清除
        // 上一次事件定位，否则界面会显示与当前时间不符的故障标记。
        let mut slider_time = self.current_time;
        let response = ui.add_enabled(
            self.data.is_some(),
            egui::Slider::new(&mut slider_time, 0.0..=end.max(0.0))
                .text("tu")
                .suffix(" tu"),
        );
        if response.changed() {
            self.seek(slider_time);
        }
        if self.current_time > end {
            self.current_time = end;
        }
        let delta = ui.ctx().input(|input| input.stable_dt.min(0.1) as f64);
        self.advance(delta);

        let view = self.data.as_ref().map(|data| {
            let sample_line = self.sample_index_at_current().map(|index| {
                let sample = &data.samples[index];
                format!(
                    "t={:.6} tu · sample#{} · 源功率因子={:.9} · 失步误差={:.9} · 透过率={:.9}\n\
                     active: source_drop={} · desync={} · contamination_spike={}",
                    self.current_time,
                    index,
                    sample.source_power_factor,
                    sample.sync_error,
                    sample.transmission_factor,
                    sample.source_drop_active,
                    sample.desync_active,
                    sample.contamination_spike_active
                )
            });
            let event_rows = data
                .events
                .iter()
                .enumerate()
                .map(|(index, event)| {
                    (
                        index,
                        format!(
                            "{} · t={:.6} tu · magnitude={:.6} · duration={:.6} tu",
                            event.id, event.time, event.magnitude, event.duration
                        ),
                    )
                })
                .collect::<Vec<_>>();
            let trace_header = format!(
                "时间轴 trace：step={:.6} tu · end={:.6} tu · pending={}",
                data.timeline.step_tu, data.timeline.end_time,
                data.timeline.pending_count
            );
            let trace_rows = data
                .timeline
                .processed_events
                .iter()
                .map(|trace| {
                    format!(
                        "sequence={} · id={} · time={:.6} tu · payload={}",
                        trace.sequence, trace.id, trace.time, trace.payload
                    )
                })
                .collect::<Vec<_>>();
            (sample_line, event_rows, trace_header, trace_rows)
        });
        match view {
            Some((sample_line, event_rows, trace_header, trace_rows)) => {
                if let Some(line) = sample_line {
                    ui.label(line);
                }
                ui.separator();
                ui.label("故障事件（点击定位）：");
                for (index, label) in event_rows {
                    if ui
                        .selectable_label(self.selected_event == Some(index), label)
                        .clicked()
                    {
                        self.select_event(index);
                    }
                }
                if let Some(index) = self.selected_event {
                    if let Some(event) =
                        self.data.as_ref().and_then(|data| data.events.get(index))
                    {
                        ui.colored_label(
                            egui::Color32::from_rgb(90, 190, 255),
                            format!(
                                "已定位事件：id={} · time={:.6} tu · magnitude={:.6} · duration={:.6} tu",
                                event.id, event.time, event.magnitude, event.duration
                            ),
                        );
                    }
                }
                ui.separator();
                ui.label(trace_header);
                for row in trace_rows {
                    ui.label(row);
                }
            }
            None => {
                ui.label("尚无回放数据：选择故障类型后点击“加载回放”。");
            }
        }
        ui.separator();
        ui.label(TIMELINE_NOTICE);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn fixture_json() -> String {
        r#"{
            "ok": true,
            "notes": [],
            "result": {
                "status": "ok",
                "fidelity_level": "teaching_v0.1",
                "teaching_scale": true,
                "non_engineering_grade": true,
                "scenario": "combined",
                "seed": 1,
                "sample_count": 4,
                "sample_period_tu": 1.0,
                "end_time": 3.0,
                "events": [
                    {"id":"source_drop","time":0.5,"magnitude":0.6,"duration":1.0},
                    {"id":"stage_desync","time":1.5,"magnitude":0.5,"duration":1.0}
                ],
                "samples": [
                    {"time":0.0,"source_power_factor":1.0,"sync_error":0.0,"transmission_factor":1.0,"source_drop_active":false,"desync_active":false,"contamination_spike_active":false},
                    {"time":1.0,"source_power_factor":0.6,"sync_error":0.0,"transmission_factor":1.0,"source_drop_active":true,"desync_active":false,"contamination_spike_active":false},
                    {"time":2.0,"source_power_factor":1.0,"sync_error":0.5,"transmission_factor":1.0,"source_drop_active":false,"desync_active":true,"contamination_spike_active":false},
                    {"time":3.0,"source_power_factor":1.0,"sync_error":0.0,"transmission_factor":1.0,"source_drop_active":false,"desync_active":false,"contamination_spike_active":false}
                ],
                "timeline": {
                    "step_tu": 1.0,
                    "end_time": 3.0,
                    "processed_events": [
                        {"id":"source_drop","time":0.5,"sequence":0,"payload":"source_drop"},
                        {"id":"stage_desync","time":1.5,"sequence":1,"payload":"stage_desync"}
                    ],
                    "pending_count": 0
                },
                "script": "{\"fidelity_level\":\"teaching_v0.1\"}"
            }
        }"#
        .to_string()
    }

    fn view_with_fixture() -> TimelineView {
        let mut view = TimelineView::default();
        let data = parse_scenario_json(&fixture_json()).expect("fixture 应可解析");
        view.set_data(data);
        view
    }

    #[test]
    fn parse_fixture_and_reject_bad_envelope() {
        let data = parse_scenario_json(&fixture_json()).expect("fixture 应可解析");
        assert_eq!(data.scenario, "combined");
        assert_eq!(data.events.len(), 2);
        assert_eq!(data.samples.len(), 4);
        assert_eq!(data.timeline.processed_events.len(), 2);
        assert!(parse_scenario_json("{\"ok\":false,\"error\":\"bad\"}").is_err());
        assert!(parse_scenario_json("{\"ok\":true}").is_err());
        let broken = fixture_json().replace("\"seed\": 1", "\"seed\": \"1\"");
        let error = parse_scenario_json(&broken).expect_err("seed 类型错必须报错");
        assert!(error.contains("seed"), "错误信息应可读：{}", error);
    }

    #[test]
    fn set_data_clamps_and_clears_selection() {
        let mut view = view_with_fixture();
        view.current_time = 99.0;
        view.selected_event = Some(1);
        let data = parse_scenario_json(&fixture_json()).unwrap();
        view.set_data(data);
        assert_eq!(view.current_time, 3.0);
        assert_eq!(view.selected_event, None);
    }

    #[test]
    fn advance_to_end_auto_pauses() {
        let mut view = view_with_fixture();
        view.toggle_play();
        assert!(view.playing);
        view.advance(1.0);
        assert!(view.playing);
        view.advance(100.0);
        assert!(!view.playing);
        assert_eq!(view.current_time, 3.0);
    }

    #[test]
    fn seek_clamps_time_and_clears_selection() {
        let mut view = view_with_fixture();
        view.toggle_play();
        view.selected_event = Some(1);
        view.seek(-5.0);
        assert_eq!(view.current_time, 0.0);
        assert!(!view.playing, "手动定位必须暂停播放");
        assert_eq!(view.selected_event, None, "手动定位必须清除旧事件标记");
        view.seek(50.0);
        assert_eq!(view.current_time, 3.0);
        assert!(!view.playing, "夹到终点后仍应保持暂停");
        view.seek(1.25);
        assert_eq!(view.current_time, 1.25);
    }

    #[test]
    fn sample_index_at_current_is_nearest() {
        let mut view = view_with_fixture();
        view.seek(1.9);
        assert_eq!(view.sample_index_at_current(), Some(2));
        view.seek(0.1);
        assert_eq!(view.sample_index_at_current(), Some(0));
    }

    #[test]
    fn event_index_at_current_is_nearest() {
        let mut view = view_with_fixture();
        view.seek(1.4);
        assert_eq!(view.event_index_at_current(), Some(1));
        view.seek(0.4);
        assert_eq!(view.event_index_at_current(), Some(0));
    }

    #[test]
    fn select_event_locates_time_and_records_selection() {
        let mut view = view_with_fixture();
        view.select_event(0);
        let expected = view.data.as_ref().unwrap().events[0].time;
        assert_eq!(view.current_time, expected);
        assert_eq!(view.selected_event, Some(0));
        assert_eq!(view.event_index_at_current(), Some(0));
    }

    #[test]
    fn request_json_contains_panel_fields() {
        let view = view_with_fixture();
        let request: Value = serde_json::from_str(&view.request_json()).unwrap();
        assert_eq!(request["cmd"], "scenario");
        assert_eq!(request["fault"], "combined");
        assert_eq!(request["config"]["sample_count"], 4);
        assert_eq!(request["config"]["sample_period_tu"], 1.0);
    }
}
