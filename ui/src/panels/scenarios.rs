//! PR3-09: 内置引导场景与复现判定。
//!
//! 三个场景以真实 JSON 文件交付，并通过 include_str! 在编译期嵌入 UI；
//! 运行时不依赖 data/examples 路径是否存在。此模块只做解析、展示与结果比对，
//! 不触碰 C++ 内核，也不产出工程级结论。

use eframe::egui;
use serde::Deserialize;
use serde_json::Value;

use crate::panels::bossung::BossungData;
use crate::panels::metrics::MetricsData;

const BASELINE_JSON: &str = include_str!(concat!(
    env!("CARGO_MANIFEST_DIR"),
    "/../data/examples/scenarios/01_baseline.json"
));
const DOSE_SWEEP_JSON: &str = include_str!(concat!(
    env!("CARGO_MANIFEST_DIR"),
    "/../data/examples/scenarios/02_dose_sweep.json"
));
const BOSSUNG_JSON: &str = include_str!(concat!(
    env!("CARGO_MANIFEST_DIR"),
    "/../data/examples/scenarios/03_bossung.json"
));

const CD_TOLERANCE_NM: f64 = 1e-4;
const WINDOW_TOLERANCE: f64 = 1e-6;

/// 场景预期结果，保留 JSON 结构以便按 command 分项比对。
pub type Expected = Value;

/// 扫描参数。json! 中直接透传 axis/from/to/steps。
#[derive(Deserialize, Clone, Debug, PartialEq)]
pub struct SweepSpec {
    pub axis: String,
    pub from: f64,
    pub to: f64,
    pub steps: usize,
}

/// 一份引导场景。config 与 `config_fullchain.json` 同值。
#[derive(Deserialize, Clone, Debug, PartialEq)]
pub struct Scenario {
    pub id: String,
    pub title: String,
    pub goal: String,
    pub fidelity_level: String,
    pub steps: Vec<String>,
    pub config: Value,
    pub command: String,
    #[serde(default)]
    pub sweep: Option<SweepSpec>,
    pub expected: Expected,
}

/// 解析后的 sweep 结果，只保留复现判定所需字段。
///
/// PR3-10 新增 `from` / `to`：扫描轴端点来自提交给内核的 sweep 请求，
/// 用于把 cd_nm 还原成真实的 (axis_position, cd_nm) 数据对。
#[derive(Clone, Debug, PartialEq)]
pub struct SweepResult {
    pub axis: String,
    pub cd_nm: Vec<f64>,
    pub steps: usize,
    pub fidelity_level: String,
    pub from: f64,
    pub to: f64,
}

impl SweepResult {
    /// 第 index 个采样点的轴位置，按内核 linspace(from, to, steps) 还原。
    /// steps=1 时内核只取 from。
    pub fn axis_position(&self, index: usize) -> f64 {
        if self.steps <= 1 {
            return self.from;
        }
        let fraction = index.min(self.steps - 1) as f64 / (self.steps - 1) as f64;
        self.from + (self.to - self.from) * fraction
    }
}


/// 内核 `Session.cpp::command_sweep` 在请求未提供 from/to 时使用的默认区间。
/// 这里只作为 envelope 未回传端点时的兜底；UI 会用真实请求端点覆盖。
fn default_sweep_range(axis: &str) -> (f64, f64) {
    if axis == "dose" {
        (24.0, 36.0)
    } else {
        (-100.0, 100.0)
    }
}

/// 解析内核 `sweep` 结果 envelope。校验失败返回中文错误。
pub fn parse_sweep_result_json(text: &str) -> Result<SweepResult, String> {
    let document: Value =
        serde_json::from_str(text).map_err(|e| format!("扫描结果不是合法 JSON：{}", e))?;
    if document.get("ok").and_then(Value::as_bool) != Some(true) {
        return Err("扫描结果的 ok 必须为 true。".to_string());
    }
    let result = document
        .get("result")
        .ok_or_else(|| "扫描结果缺少 result 对象。".to_string())?;
    if !result.is_object() {
        return Err("扫描结果的 result 必须是对象。".to_string());
    }

    let axis = result
        .get("axis")
        .and_then(Value::as_str)
        .filter(|value| !value.trim().is_empty())
        .ok_or_else(|| "扫描结果缺少非空 result.axis。".to_string())?
        .to_string();
    let fidelity_level = result
        .get("fidelity_level")
        .and_then(Value::as_str)
        .filter(|value| !value.trim().is_empty())
        .ok_or_else(|| "扫描结果缺少 result.fidelity_level 或该字段为空。".to_string())?
        .to_string();

    let cd_value = result
        .get("cd_nm")
        .and_then(Value::as_array)
        .ok_or_else(|| "扫描结果的 result.cd_nm 必须是数组。".to_string())?;
    if cd_value.is_empty() {
        return Err("扫描结果的 result.cd_nm 不能为空。".to_string());
    }
    let mut cd_nm = Vec::with_capacity(cd_value.len());
    for (index, value) in cd_value.iter().enumerate() {
        let number = value
            .as_f64()
            .ok_or_else(|| format!("扫描 CD 第 {} 项不是数值。", index + 1))?;
        if !number.is_finite() {
            return Err(format!("扫描 CD 第 {} 项不是有限数值。", index + 1));
        }
        cd_nm.push(number);
    }

    let steps = result
        .get("steps")
        .and_then(Value::as_u64)
        .and_then(|value| usize::try_from(value).ok())
        .ok_or_else(|| "扫描结果的 result.steps 必须是正整数。".to_string())?;
    if steps == 0 {
        return Err("扫描结果的 result.steps 必须大于零。".to_string());
    }

    let range_field = |key: &str| -> Result<Option<f64>, String> {
        match result.get(key) {
            None => Ok(None),
            Some(value) => {
                let number = value
                    .as_f64()
                    .ok_or_else(|| format!("扫描结果的 result.{} 必须是数值。", key))?;
                if !number.is_finite() {
                    return Err(format!("扫描结果的 result.{} 不是有限数值。", key));
                }
                Ok(Some(number))
            }
        }
    };
    let (from, to) = match (range_field("from")?, range_field("to")?) {
        (Some(from), Some(to)) => {
            if to <= from {
                return Err("扫描结果的 from 必须小于 to。".to_string());
            }
            (from, to)
        }
        (None, None) => default_sweep_range(&axis),
        _ => return Err("扫描结果缺少成对的 from / to。".to_string()),
    };

    Ok(SweepResult {
        axis,
        cd_nm,
        steps,
        fidelity_level,
        from,
        to,
    })
}

/// 加载并校验三个内置场景。解析失败时返回中文错误。
pub fn load_builtin() -> Result<Vec<Scenario>, String> {
    let mut scenarios = Vec::new();
    for (index, text) in [BASELINE_JSON, DOSE_SWEEP_JSON, BOSSUNG_JSON]
        .iter()
        .enumerate()
    {
        let scenario: Scenario = serde_json::from_str(text)
            .map_err(|e| format!("内置场景 {} 解析失败：{}", index + 1, e))?;
        validate_scenario(&scenario)?;
        scenarios.push(scenario);
    }
    Ok(scenarios)
}

fn validate_scenario(scenario: &Scenario) -> Result<(), String> {
    let label = if scenario.id.is_empty() {
        "内置场景".to_string()
    } else {
        format!("场景 {}", scenario.id)
    };
    if !matches!(
        scenario.command.as_str(),
        "simulate" | "sweep" | "process_window"
    ) {
        return Err(format!("{} 的 command 非法：{}", label, scenario.command));
    }
    if !scenario.config.is_object() {
        return Err(format!("{} 的 config 必须是对象。", label));
    }
    if scenario.steps.is_empty() {
        return Err(format!("{} 的 steps 不能为空。", label));
    }
    if scenario.fidelity_level.trim().is_empty() {
        return Err(format!("{} 缺少 fidelity_level。", label));
    }
    if scenario.command == "sweep" && scenario.sweep.is_none() {
        return Err(format!("{} 是 sweep 命令，必须提供 sweep 参数。", label));
    }
    Ok(())
}

fn expected_number(expected: &Value, key: &str, scenario_id: &str) -> Result<f64, String> {
    expected
        .get(key)
        .and_then(Value::as_f64)
        .filter(|value| value.is_finite())
        .ok_or_else(|| format!("FAIL：场景 {} 的 expected.{} 缺失或非有限数值。", scenario_id, key))
}

fn check_close(
    scenario_id: &str,
    label: &str,
    actual: f64,
    expected: f64,
    tolerance: f64,
) -> Result<(), String> {
    if !actual.is_finite() || (actual - expected).abs() > tolerance {
        return Err(format!(
            "FAIL：场景 {} 的 {} 复现失败，期望 {}，实际 {}。",
            scenario_id, label, expected, actual
        ));
    }
    Ok(())
}

/// 按场景 command 选用对应结果，与 expected 比对并返回中文 PASS/FAIL。
pub fn scenario_matches(
    scenario: &Scenario,
    metrics: Option<&MetricsData>,
    sweep: Option<&SweepResult>,
    bossung: Option<&BossungData>,
) -> Result<(), String> {
    let id = scenario.id.as_str();
    match scenario.command.as_str() {
        "simulate" => {
            let metrics = metrics
                .ok_or_else(|| format!("FAIL：场景 {} 尚未运行 simulate，无法判定复现。", id))?;
            let expected_metrics = scenario
                .expected
                .get("metrics")
                .filter(|value| value.is_object())
                .ok_or_else(|| format!("FAIL：场景 {} 的 expected.metrics 必须是对象。", id))?;
            for key in ["cd_nm", "nils", "epe_nm", "ler_3sigma_nm"] {
                let expected = expected_number(expected_metrics, key, id)?;
                let actual = match key {
                    "cd_nm" => metrics.cd_nm,
                    "nils" => metrics.nils,
                    "epe_nm" => metrics.epe_nm,
                    _ => metrics.ler_3sigma_nm,
                };
                check_close(id, key, actual, expected, CD_TOLERANCE_NM)?;
            }
            if metrics.fidelity_level != scenario.fidelity_level {
                return Err(format!(
                    "FAIL：场景 {} 的 fidelity_level 复现失败，期望 {}，实际 {}。",
                    id, scenario.fidelity_level, metrics.fidelity_level
                ));
            }
            Ok(())
        }
        "sweep" => {
            let sweep = sweep
                .ok_or_else(|| format!("FAIL：场景 {} 尚未运行 sweep，无法判定复现。", id))?;
            if let Some(axis) = scenario.expected.get("axis").and_then(Value::as_str) {
                if sweep.axis != axis {
                    return Err(format!(
                        "FAIL：场景 {} 的扫描轴复现失败，期望 {}，实际 {}。",
                        id, axis, sweep.axis
                    ));
                }
            }
            let expected_steps = expected_number(&scenario.expected, "steps", id)? as usize;
            if sweep.steps != expected_steps {
                return Err(format!(
                    "FAIL：场景 {} 的 steps 复现失败，期望 {}，实际 {}。",
                    id, expected_steps, sweep.steps
                ));
            }
            let expected_cd = scenario
                .expected
                .get("cd_nm")
                .and_then(Value::as_array)
                .ok_or_else(|| format!("FAIL：场景 {} 的 expected.cd_nm 必须是数组。", id))?;
            if expected_cd.len() != sweep.cd_nm.len() {
                return Err(format!(
                    "FAIL：场景 {} 的 CD 数组长度复现失败，期望 {}，实际 {}。",
                    id,
                    expected_cd.len(),
                    sweep.cd_nm.len()
                ));
            }
            for (index, (actual, expected_value)) in
                sweep.cd_nm.iter().zip(expected_cd.iter()).enumerate()
            {
                let expected = expected_value.as_f64().filter(|value| value.is_finite()).ok_or_else(
                    || format!("FAIL：场景 {} 的 expected.cd_nm[{}] 非有限数值。", id, index),
                )?;
                check_close(id, &format!("cd_nm[{}]", index), *actual, expected, CD_TOLERANCE_NM)?;
            }
            if sweep.fidelity_level != scenario.fidelity_level {
                return Err(format!(
                    "FAIL：场景 {} 的 fidelity_level 复现失败，期望 {}，实际 {}。",
                    id, scenario.fidelity_level, sweep.fidelity_level
                ));
            }
            Ok(())
        }
        "process_window" => {
            let bossung = bossung
                .ok_or_else(|| format!("FAIL：场景 {} 尚未运行 process_window，无法判定复现。", id))?;
            let dof = expected_number(&scenario.expected, "dof_nm", id)?;
            let el = expected_number(&scenario.expected, "el_percent", id)?;
            check_close(id, "dof_nm", bossung.dof_nm, dof, WINDOW_TOLERANCE)?;
            check_close(id, "el_percent", bossung.el_percent, el, WINDOW_TOLERANCE)?;
            if bossung.fidelity_level != scenario.fidelity_level {
                return Err(format!(
                    "FAIL：场景 {} 的 fidelity_level 复现失败，期望 {}，实际 {}。",
                    id, scenario.fidelity_level, bossung.fidelity_level
                ));
            }
            Ok(())
        }
        other => Err(format!("FAIL：场景 {} 的 command 非法：{}。", id, other)),
    }
}

/// 引导场景面板。selected 指向当前展开的场景，message 保存最近一次操作提示。
#[derive(Debug, Clone)]
pub struct ScenarioPanel {
    scenarios: Vec<Scenario>,
    selected: usize,
    message: Option<String>,
}

impl Default for ScenarioPanel {
    fn default() -> Self {
        Self::new()
    }
}

impl ScenarioPanel {
    pub fn new() -> Self {
        // 内嵌 JSON 已在编译期校验格式；load_builtin 的运行期校验失败时保留空列表，
        // 让 UI 显示中文错误而不是 panic。
        match load_builtin() {
            Ok(scenarios) => Self {
                scenarios,
                selected: 0,
                message: None,
            },
            Err(error) => Self {
                scenarios: Vec::new(),
                selected: 0,
                message: Some(error),
            },
        }
    }

    pub fn selected_scenario(&self) -> Option<&Scenario> {
        self.scenarios.get(self.selected)
    }

    pub fn set_message(&mut self, message: Option<String>) {
        self.message = message;
    }

    /// 绘制场景列表、目标、步骤与操作按钮；verification 为 None 时显示"尚未运行"。
    pub fn ui(
        &mut self,
        ui: &mut egui::Ui,
        on_apply: &mut dyn FnMut(&Scenario),
        on_run: &mut dyn FnMut(&Scenario),
        verification: Option<Result<(), String>>,
    ) {
        ui.label("选择场景后按步骤操作；场景配置已在编译期嵌入，不依赖数据目录。");
        ui.separator();

        if self.scenarios.is_empty() {
            ui.colored_label(
                egui::Color32::from_rgb(200, 60, 60),
                self.message
                    .clone()
                    .unwrap_or_else(|| "没有可用的内置场景。".to_string()),
            );
            return;
        }

        for (index, scenario) in self.scenarios.iter().enumerate() {
            let label = format!("{} · {}", index + 1, scenario.title);
            ui.selectable_value(&mut self.selected, index, label);
        }

        ui.separator();
        let selected = self.selected.min(self.scenarios.len() - 1);
        let scenario = &self.scenarios[selected];
        ui.heading(&scenario.title);
        ui.label(format!("目标：{}", scenario.goal));
        ui.label(format!("教学等级：{}", scenario.fidelity_level));
        ui.label("步骤：");
        for (index, step) in scenario.steps.iter().enumerate() {
            ui.label(format!("{}. {}", index + 1, step));
        }

        ui.horizontal(|ui| {
            if ui.button("应用参数").clicked() {
                on_apply(scenario);
            }
            if ui.button("一键运行").clicked() {
                on_run(scenario);
            }
        });

        ui.separator();
        match verification {
            Some(Ok(())) => {
                ui.colored_label(
                    egui::Color32::from_rgb(40, 150, 70),
                    "复现判定：PASS：当前场景复现成功。",
                );
            }
            Some(Err(message)) => {
                ui.colored_label(egui::Color32::from_rgb(200, 60, 60), format!("复现判定：{}", message));
            }
            None => {
                ui.label("复现判定：尚未运行");
            }
        }

        if let Some(message) = &self.message {
            ui.label(message);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::app::{JobKind, JobRequest, TaskQueue, WorkerEvent};
    use crate::ffi::EuvKernel;
    use crate::panels::params::ParamsPanel;
    use serde_json::json;
    use std::path::PathBuf;
    use std::sync::Arc;
    use std::time::{Duration, Instant};

    const SWEEP_SAMPLE: &str = r#"{"ok":true,"result":{"axis":"dose","cd_nm":[48.04142149,48.73325615,49.28143844,49.80348895,50.3048023,50.78926142,51.25973468],"fidelity_level":"teaching_v0.1","notes":["teaching-scale / non-engineering-grade","dose/defocus grid uses teaching-visible resist defaults; non-engineering-grade"],"status":"ok","steps":7},"notes":[]}"#;

    fn sample_metrics() -> MetricsData {
        MetricsData {
            cd_nm: 49.80348895,
            nils: 8.332517913,
            epe_nm: -0.19651105,
            ler_3sigma_nm: 3.0,
            fidelity_level: "teaching_v0.1".to_string(),
            notes: Vec::new(),
        }
    }

    fn sample_bossung() -> BossungData {
        BossungData {
            doses: vec![24.0, 27.0, 30.0, 33.0, 36.0],
            defocus_nm: vec![-100.0, -50.0, 0.0, 50.0, 100.0],
            cd_nm: vec![vec![50.0; 5]; 5],
            dof_nm: 200.0,
            el_percent: 40.0,
            best_dose: 30.57651571,
            best_focus: 0.0,
            fidelity_level: "teaching_v0.1".to_string(),
        }
    }

    #[test]
    fn builtin_scenarios_parse_and_import_into_params() {
        let scenarios = load_builtin().expect("三个内置场景必须解析成功");
        assert_eq!(scenarios.len(), 3);
        assert_eq!(
            scenarios
                .iter()
                .map(|scenario| scenario.command.as_str())
                .collect::<Vec<_>>(),
            vec!["simulate", "sweep", "process_window"]
        );
        for scenario in &scenarios {
            assert_eq!(scenario.fidelity_level, "teaching_v0.1");
            assert!(scenario.config.is_object());
            assert!(!scenario.steps.is_empty());
            let mut params = ParamsPanel::default();
            params
                .import_config_json(&scenario.config.to_string())
                .unwrap_or_else(|error| panic!("场景 {} 导入失败：{}", scenario.id, error));
            params
                .validate()
                .unwrap_or_else(|errors| panic!("场景 {} 校验失败：{:?}", scenario.id, errors));
        }
    }

    #[test]
    fn import_export_import_roundtrip_keeps_key_values() {
        let scenarios = load_builtin().expect("场景解析失败");
        let original = &scenarios[0].config;
        let mut params = ParamsPanel::default();
        params.import_config_json(&original.to_string()).expect("首次导入失败");
        let exported = params.to_config_json().expect("首次导出失败");

        let mut params_again = ParamsPanel::default();
        params_again.import_config_json(&exported).expect("再次导入失败");
        let exported_again: Value = serde_json::from_str(
            &params_again.to_config_json().expect("再次导出失败"),
        )
        .expect("导出 JSON 解析失败");

        let paths = [
            "source.dose",
            "mask.cd",
            "resist.dill.c",
            "resist.develop.threshold",
            "resist.peb.reaction_rate",
        ];
        for path in paths {
            let first = json_pointer_value(original, path);
            let second = json_pointer_value(&exported_again, path);
            assert_eq!(first, second, "往返导入后 {} 应保持一致", path);
        }
    }

    fn json_pointer_value(value: &Value, path: &str) -> f64 {
        let mut current = value;
        for part in path.split('.') {
            current = current.get(part).expect("路径缺失");
        }
        current.as_f64().expect("值不是数值")
    }

    #[test]
    fn parse_sweep_result_sample_has_seven_cd_values() {
        let sweep = parse_sweep_result_json(SWEEP_SAMPLE).expect("扫描样例解析失败");
        assert_eq!(sweep.axis, "dose");
        assert_eq!(sweep.steps, 7);
        assert_eq!(sweep.cd_nm.len(), 7);
        assert_eq!(sweep.fidelity_level, "teaching_v0.1");
        assert!((sweep.cd_nm[3] - 49.80348895).abs() <= CD_TOLERANCE_NM);
        // envelope 未回传端点时按内核默认 dose 区间还原轴位置。
        assert_eq!(sweep.from, 24.0);
        assert_eq!(sweep.to, 36.0);
        assert_eq!(sweep.axis_position(0), 24.0);
        assert_eq!(sweep.axis_position(3), 30.0);
        assert_eq!(sweep.axis_position(6), 36.0);
    }

    #[test]
    fn parse_sweep_result_reads_explicit_axis_range() {
        let text = SWEEP_SAMPLE.replace(
            "\"steps\":7",
            "\"steps\":7,\"from\":20,\"to\":40",
        );
        let sweep = parse_sweep_result_json(&text).expect("显式端点解析失败");
        assert_eq!((sweep.from, sweep.to), (20.0, 40.0));
        assert_eq!(sweep.axis_position(3), 30.0);

        let focus = SWEEP_SAMPLE
            .replace("\"axis\":\"dose\"", "\"axis\":\"focus\"")
            .replace("\"steps\":7", "\"steps\":5,\"from\":-80,\"to\":120");
        let sweep = parse_sweep_result_json(&focus).expect("focus 端点解析失败");
        assert_eq!((sweep.from, sweep.to), (-80.0, 120.0));
        assert_eq!(sweep.axis_position(0), -80.0);
        assert_eq!(sweep.axis_position(4), 120.0);
    }

    #[test]
    fn scenario_matches_passes_and_detects_sweep_mismatch() {
        let scenarios = load_builtin().expect("场景解析失败");
        let sweep = parse_sweep_result_json(SWEEP_SAMPLE).expect("扫描样例解析失败");
        let bossung = sample_bossung();
        let metrics = sample_metrics();

        for scenario in &scenarios {
            scenario_matches(
                scenario,
                Some(&metrics),
                Some(&sweep),
                Some(&bossung),
            )
            .unwrap_or_else(|error| panic!("场景 {} 应 PASS：{}", scenario.id, error));
        }

        let mut wrong = sweep.clone();
        wrong.cd_nm[3] += 0.1;
        let error = scenario_matches(&scenarios[1], None, Some(&wrong), None)
            .expect_err("中间 CD 偏移 0.1 nm 时必须 FAIL");
        assert!(error.contains("FAIL"), "失败信息应含 FAIL：{}", error);
    }

    fn load_kernel_or_skip() -> Option<Arc<EuvKernel>> {
        let raw = match std::env::var_os("EUV_DLL_PATH") {
            Some(value) if !value.is_empty() => value,
            _ => {
                eprintln!("EUV_DLL_PATH 未设置，跳过 PR3-09 真实 DLL 场景探针");
                return None;
            }
        };
        let path = PathBuf::from(raw);
        match EuvKernel::load(&path) {
            Ok(kernel) => Some(Arc::new(kernel)),
            Err(error) => panic!("加载内核 DLL 失败：{}", error),
        }
    }

    fn scenario_request(scenario: &Scenario) -> (JobKind, String) {
        let value = match scenario.command.as_str() {
            "simulate" => json!({"cmd": "simulate", "config": scenario.config}),
            "process_window" => json!({"cmd": "process_window", "config": scenario.config}),
            "sweep" => {
                let sweep = scenario.sweep.as_ref().expect("sweep 场景缺少 sweep 参数");
                json!({
                    "cmd": "sweep",
                    "config": scenario.config,
                    "axis": sweep.axis,
                    "from": sweep.from,
                    "to": sweep.to,
                    "steps": sweep.steps,
                })
            }
            other => panic!("未知命令：{}", other),
        };
        (
            match scenario.command.as_str() {
                "simulate" => JobKind::Simulate,
                "sweep" => JobKind::Sweep,
                _ => JobKind::ProcessWindow,
            },
            value.to_string(),
        )
    }

    fn exec_scenario(kernel: &Arc<EuvKernel>, scenario: &Scenario) -> String {
        let mut queue = TaskQueue::new(Arc::clone(kernel));
        let (kind, json) = scenario_request(scenario);
        queue
            .submit(JobRequest {
                id: 900,
                kind,
                json,
            })
            .expect("提交场景作业失败");
        let deadline = Instant::now() + Duration::from_secs(10);
        while Instant::now() < deadline {
            for event in queue.poll() {
                match event {
                    WorkerEvent::Completed { id: 900, json } => return json,
                    WorkerEvent::Failed { id: 900, error } => {
                        panic!("场景 {} 作业失败：{}", scenario.id, error)
                    }
                    WorkerEvent::Cancelled(900) => {
                        panic!("场景 {} 作业被取消", scenario.id)
                    }
                    _ => {}
                }
            }
            std::thread::sleep(Duration::from_millis(5));
        }
        panic!("场景 {} 作业超时", scenario.id);
    }

    #[test]
    fn real_dll_runs_all_three_scenarios_and_checks_reproduction() {
        let kernel = match load_kernel_or_skip() {
            Some(kernel) => kernel,
            None => return,
        };
        let scenarios = load_builtin().expect("场景解析失败");
        for scenario in &scenarios {
            let json = exec_scenario(&kernel, scenario);
            let result = match scenario.command.as_str() {
                "simulate" => {
                    let metrics = crate::panels::parse_metrics_json(&json)
                        .expect("simulate 场景结果解析失败");
                    scenario_matches(scenario, Some(&metrics), None, None)
                }
                "sweep" => {
                    let sweep = parse_sweep_result_json(&json).expect("sweep 场景结果解析失败");
                    scenario_matches(scenario, None, Some(&sweep), None)
                }
                _ => {
                    let bossung =
                        crate::panels::parse_result_json(&json).expect("工艺窗口结果解析失败");
                    scenario_matches(scenario, None, None, Some(&bossung))
                }
            };
            result.unwrap_or_else(|error| panic!("真实 DLL 场景 {} 复现失败：{}", scenario.id, error));
        }
    }
}
