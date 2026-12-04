//! PR3-08: 指标卡片与教学标注。
//!
//! 只读取 simulate 结果 envelope 中的 `result.metrics` / `result.fidelity_level` /
//! `result.notes`，不做任何工程级推断。顶部横幅无论有无结果都固定展示等级与
//! 教学级提示；卡片上的「参数来源」展开后显示参数面板当前值，便于追溯输入。

use eframe::egui;
use serde_json::Value;

use crate::panels::params::{tooltip_text, ParamsPanel};

/// 顶部固定的教学标注；措辞保持否定式，不暗示工程级结论。
pub const TEACHING_NOTICE: &str = "教学级近似 / 非工程级真值；仅作教学观察，不作为工程判据或流片依据。";

/// simulate 结果的四项指标与等级说明。数值保持内核原值，展示时才格式化。
#[derive(Debug, Clone, PartialEq)]
pub struct MetricsData {
    pub cd_nm: f64,
    pub nils: f64,
    pub epe_nm: f64,
    pub ler_3sigma_nm: f64,
    pub fidelity_level: String,
    pub notes: Vec<String>,
}

/// 解析内核 `simulate` 结果 envelope。校验失败返回中文错误；`notes` 缺失时视为空。
pub fn parse_result_json(text: &str) -> Result<MetricsData, String> {
    let document: Value =
        serde_json::from_str(text).map_err(|e| format!("指标结果不是合法 JSON：{}", e))?;
    if document.get("ok").and_then(Value::as_bool) != Some(true) {
        return Err("指标结果的 ok 必须为 true。".to_string());
    }
    let result = document
        .get("result")
        .ok_or_else(|| "指标结果缺少 result 对象。".to_string())?;
    if !result.is_object() {
        return Err("指标结果的 result 必须是对象。".to_string());
    }
    let metrics = result
        .get("metrics")
        .ok_or_else(|| "指标结果缺少 result.metrics 对象。".to_string())?;
    if !metrics.is_object() {
        return Err("指标结果的 result.metrics 必须是对象。".to_string());
    }

    let cd_nm = finite_field(metrics, "cd_nm")?;
    let nils = finite_field(metrics, "nils")?;
    let epe_nm = finite_field(metrics, "epe_nm")?;
    let ler_3sigma_nm = finite_field(metrics, "ler_3sigma_nm")?;

    let fidelity_level = result
        .get("fidelity_level")
        .and_then(Value::as_str)
        .filter(|value| !value.trim().is_empty())
        .ok_or_else(|| "指标结果缺少 result.fidelity_level 或该字段为空。".to_string())?
        .to_string();

    let notes = match result.get("notes") {
        None => Vec::new(),
        Some(Value::Array(items)) => items
            .iter()
            .filter_map(|item| item.as_str().map(str::to_string))
            .collect(),
        Some(_) => return Err("指标结果的 result.notes 必须是数组。".to_string()),
    };

    Ok(MetricsData {
        cd_nm,
        nils,
        epe_nm,
        ler_3sigma_nm,
        fidelity_level,
        notes,
    })
}

fn finite_field(metrics: &Value, key: &str) -> Result<f64, String> {
    let value = metrics
        .get(key)
        .and_then(Value::as_f64)
        .ok_or_else(|| format!("指标结果缺少数值字段 result.metrics.{}。", key))?;
    if !value.is_finite() {
        return Err(format!("指标结果字段 result.metrics.{} 不是有限数值。", key));
    }
    Ok(value)
}

/// 横幅上的等级文本：无结果时也给出可读占位，绝不伪造等级。
pub fn fidelity_banner(data: Option<&MetricsData>) -> String {
    let level = data
        .map(|data| data.fidelity_level.as_str())
        .filter(|value| !value.trim().is_empty())
        .unwrap_or("尚无结果");
    format!("fidelity_level：{}", level)
}

// 每张卡片的可追溯参数；key 均可在 ParamsPanel 中按 spec(key) 找到。
const CD_KEYS: &[&str] = &["source.dose", "mask.cd", "resist.develop.threshold"];
const NILS_KEYS: &[&str] = &["optics.na", "optics.defocus", "source.sigma"];
const EPE_KEYS: &[&str] = &["metrology.cd.target_nm", "mask.cd"];
const LER_KEYS: &[&str] = &[
    "resist.shot_noise.seed",
    "metrology.ler.seed",
    "metrology.ler.amplitude_nm",
    "metrology.ler.edge_sample_nm",
    "metrology.ler.correlation_length_nm",
];

/// 指标名到相关参数 key 的纯映射，供 UI 与测试共用。
/// 接受 `cd` / `cd_nm` / `nils` / `epe` / `epe_nm` / `ler` / `ler_3sigma_nm`，
/// 未知指标返回空切片。
pub fn source_keys(metric: &str) -> &'static [&'static str] {
    match metric.trim().to_ascii_lowercase().as_str() {
        "cd" | "cd_nm" => CD_KEYS,
        "nils" => NILS_KEYS,
        "epe" | "epe_nm" => EPE_KEYS,
        "ler" | "ler_3sigma_nm" => LER_KEYS,
        _ => &[],
    }
}

/// 四张指标卡片 + 固定教学横幅 + 可折叠内核 notes。
#[derive(Debug, Default)]
pub struct MetricsView;

impl MetricsView {
    pub fn ui(&mut self, ui: &mut egui::Ui, data: Option<&MetricsData>, params: &ParamsPanel) {
        // 横幅固定显示：即使没有结果，也先声明等级未知与教学级定位。
        egui::Frame::new()
            .fill(egui::Color32::from_rgb(52, 42, 24))
            .inner_margin(egui::Margin::symmetric(8, 6))
            .corner_radius(4.0)
            .show(ui, |ui| {
                ui.horizontal_wrapped(|ui| {
                    ui.strong(fidelity_banner(data));
                    ui.label(egui::RichText::new(TEACHING_NOTICE).color(egui::Color32::from_rgb(235, 200, 110)));
                });
            });

        let cards: [(&str, &str, Option<f64>); 4] = [
            ("CD (nm)", "cd", data.map(|d| d.cd_nm)),
            ("NILS (无量纲)", "nils", data.map(|d| d.nils)),
            ("EPE (nm)", "epe", data.map(|d| d.epe_nm)),
            ("LER 3σ (nm)", "ler", data.map(|d| d.ler_3sigma_nm)),
        ];

        egui::Grid::new("metrics_cards_grid").num_columns(4).show(ui, |ui| {
            for &(title, metric, value) in &cards {
                ui.group(|ui| {
                    ui.set_min_width(140.0);
                    ui.strong(title);
                    // 无结果时只显示占位符，不填 0 或任何伪造数值。
                    let text = value
                        .map(|number| format!("{:.4}", number))
                        .unwrap_or_else(|| "—".to_string());
                    ui.label(egui::RichText::new(text).monospace().size(18.0));
                    egui::CollapsingHeader::new("参数来源")
                        .id_salt(metric)
                        .show(ui, |ui| {
                            for key in source_keys(metric) {
                                self.ui_source_row(ui, params, key);
                            }
                        });
                });
            }
            ui.end_row();
        });

        let notes: &[String] = data.map(|data| data.notes.as_slice()).unwrap_or(&[]);
        ui.collapsing(format!("内核 notes（{} 条）", notes.len()), |ui| {
            if notes.is_empty() {
                ui.label(egui::RichText::new("（无）").small());
            }
            for note in notes {
                // 原文展示，不改写内核措辞。
                ui.label(egui::RichText::new(note).small());
            }
        });
    }

    /// 单个参数来源行：key / 中文 label / 当前值 / 单位 / 来源 / 等级，
    /// 并在小字与 hover tooltip 中标明 reference 与 warning。
    fn ui_source_row(&mut self, ui: &mut egui::Ui, params: &ParamsPanel, key: &str) {
        let spec = match params.spec(key) {
            Some(spec) => spec,
            None => {
                ui.colored_label(
                    egui::Color32::from_rgb(200, 60, 60),
                    format!("{}（参数面板中未找到）", key),
                );
                return;
            }
        };
        let tooltip = tooltip_text(spec);
        ui.vertical(|ui| {
            ui.strong(format!("{} · {}", spec.key, spec.label))
                .on_hover_text(tooltip);
            ui.label(
                egui::RichText::new(format!("当前值：{} {}", spec.value, spec.unit)).small(),
            )
            .on_hover_text(tooltip_text(spec));
            ui.label(egui::RichText::new(format!("来源：{}", spec.source)).small());
            ui.label(egui::RichText::new(format!("等级：{}", spec.fidelity_level)).small());
            ui.label(
                egui::RichText::new(format!("参考：{}", spec.reference)).small(),
            )
            .on_hover_text(tooltip_text(spec));
            ui.label(
                egui::RichText::new(format!("警告：{}", spec.warning)).small(),
            )
            .on_hover_text(tooltip_text(spec));
        });
        ui.separator();
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::panels::params::ParamsPanel;
    use std::path::PathBuf;

    // 与 data/examples/cli_outputs/simulate.json 等价的内嵌样例。
    const SAMPLE_JSON: &str = r##"{"ok":true,"result":{"aerial":{"max":1,"mean":0.4161359069,"min":0.001675650414},"dx_nm":1.5625,"fidelity_level":"teaching_v0.1","height":64,"metrics":{"cd_nm":49.80348895,"epe_nm":-0.19651105,"ler_3sigma_nm":3,"nils":8.332517913},"notes":["teaching-scale / non-engineering-grade","thin-mask approximation at 13.5 nm EUV: absorber phase and 3D mask effects are ignored; aerial image, resist contour and CD/EPE/LER are taught together, non-engineering-grade","LER from synthetic edge, teaching-scale"],"status":"ok","width":64},"notes":[]}"##;

    fn close(actual: f64, expected: f64) {
        assert!(
            (actual - expected).abs() < 1e-12,
            "期望 {}，实际 {}",
            expected,
            actual
        );
    }

    #[test]
    fn parse_real_cli_sample_matches_kernel_numbers() {
        let data = parse_result_json(SAMPLE_JSON).expect("CLI 样例应可解析");
        close(data.cd_nm, 49.80348895);
        close(data.nils, 8.332517913);
        close(data.epe_nm, -0.19651105);
        close(data.ler_3sigma_nm, 3.0);
        assert_eq!(data.fidelity_level, "teaching_v0.1");
        assert_eq!(data.notes.len(), 3);
        assert_eq!(
            data.notes[0],
            "teaching-scale / non-engineering-grade"
        );
    }

    #[test]
    fn parse_rejects_bad_ok_missing_fields_and_nan() {
        let bad_ok = SAMPLE_JSON.replace("\"ok\":true", "\"ok\":false");
        assert!(parse_result_json(&bad_ok).is_err());

        let missing_metrics = serde_json::json!({
            "ok": true,
            "result": { "fidelity_level": "teaching_v0.1" }
        })
        .to_string();
        assert!(parse_result_json(&missing_metrics).is_err());

        let missing_level = serde_json::json!({
            "ok": true,
            "result": { "metrics": {
                "cd_nm": 49.8, "nils": 8.3, "epe_nm": -0.2, "ler_3sigma_nm": 3.0
            } }
        })
        .to_string();
        assert!(parse_result_json(&missing_level).is_err());

        let empty_level = serde_json::json!({
            "ok": true,
            "result": {
                "fidelity_level": "  ",
                "metrics": {
                    "cd_nm": 49.8, "nils": 8.3, "epe_nm": -0.2, "ler_3sigma_nm": 3.0
                }
            }
        })
        .to_string();
        assert!(parse_result_json(&empty_level).is_err());

        // serde_json 不接受 NaN 字面量；字符串形式的 NaN 也不是有限数值。
        let nan_text = SAMPLE_JSON.replace("\"cd_nm\":49.80348895", "\"cd_nm\":\"NaN\"");
        assert!(parse_result_json(&nan_text).is_err());
        let nan_literal = SAMPLE_JSON.replace("\"cd_nm\":49.80348895", "\"cd_nm\":NaN");
        assert!(parse_result_json(&nan_literal).is_err());
    }

    #[test]
    fn source_keys_are_non_empty_and_resolvable_in_params_panel() {
        let panel = ParamsPanel::default();
        for metric in ["cd", "nils", "epe", "ler"] {
            let keys = source_keys(metric);
            assert!(!keys.is_empty(), "{} 的来源参数不应为空", metric);
            for key in keys {
                let spec = panel
                    .spec(key)
                    .unwrap_or_else(|| panic!("{} 的参数 {} 不在参数面板中", metric, key));
                assert!(!spec.label.is_empty());
                assert!(!spec.unit.is_empty());
                assert!(!spec.source.is_empty());
                assert!(!spec.fidelity_level.is_empty());
                assert!(!tooltip_text(spec).is_empty());
            }
        }
        assert!(source_keys("unknown").is_empty());
    }

    #[test]
    fn fidelity_banner_never_claims_engineering_truth() {
        assert!(fidelity_banner(None).contains("尚无结果"));
        let data = parse_result_json(SAMPLE_JSON).expect("CLI 样例应可解析");
        assert!(fidelity_banner(Some(&data)).contains("teaching_v0.1"));
        assert!(TEACHING_NOTICE.contains("教学级近似"));
        assert!(TEACHING_NOTICE.contains("非工程级真值"));
        assert!(!TEACHING_NOTICE.contains("工程级真值。"));
    }

    /// 真实 DLL 探针：设置 EUV_DLL_PATH 时跑 simulate 并用同一解析器比对数值。
    #[test]
    fn real_dll_simulate_matches_metrics_parser() {
        let raw = match std::env::var_os("EUV_DLL_PATH") {
            Some(value) if !value.is_empty() => value,
            _ => {
                eprintln!("EUV_DLL_PATH 未设置，跳过 PR3-08 真实 DLL 指标探针");
                return;
            }
        };
        let kernel = crate::ffi::EuvKernel::load(&PathBuf::from(raw))
            .unwrap_or_else(|e| panic!("加载内核 DLL 失败：{}", e));
        let session = kernel
            .session()
            .unwrap_or_else(|e| panic!("创建会话失败：{}", e));
        let config = ParamsPanel::default()
            .to_config_json()
            .expect("默认参数应可导出");
        let config: Value = serde_json::from_str(&config).expect("配置应为合法 JSON");
        let request = serde_json::json!({ "cmd": "simulate", "config": config }).to_string();
        let json = session
            .exec(&request)
            .unwrap_or_else(|e| panic!("simulate 执行失败：{}", e));
        let data = parse_result_json(&json)
            .unwrap_or_else(|e| panic!("真实 simulate 输出无法解析：{}", e));
        close(data.cd_nm, 49.80348895);
        close(data.nils, 8.332517913);
        close(data.epe_nm, -0.19651105);
        close(data.ler_3sigma_nm, 3.0);
        assert_eq!(data.fidelity_level, "teaching_v0.1");
    }
}
