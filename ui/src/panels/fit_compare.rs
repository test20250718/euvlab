//! PR4-02: 实测 vs 预测面板。
//!
//! 数据来自内核 `fit_compare`：JSON 给出 focus_groups 与 field 元信息，
//! `euv_field("fit_compare")` 给出 11x(1+2G) 行主序快照，row0 是唯一剂量轴。
//! 实测行中 NaN 表示"该剂量格点无实测点"，绘图时必须跳过，不能当成 0。
//! 教学级近似、非工程级真值；source 是调用方提供的，不宣称真实机台数据。

use crate::ffi::FieldSnapshot;
use eframe::egui;
use serde_json::Value;

const PLOT_HEIGHT: f32 = 300.0;
const PLOT_BG: egui::Color32 = egui::Color32::from_gray(24);
const GRID_COLOR: egui::Color32 = egui::Color32::from_gray(70);
const AXIS_COLOR: egui::Color32 = egui::Color32::from_gray(160);
const TEXT_COLOR: egui::Color32 = egui::Color32::from_gray(190);
const NOTICE_COLOR: egui::Color32 = egui::Color32::from_rgb(235, 225, 90);
/// PR4-07: 无数据分支用高对比红字，避免被误读为普通空状态提示。
const NO_DATA_COLOR: egui::Color32 = egui::Color32::from_rgb(255, 96, 96);
const GROUP_COLORS: [egui::Color32; 8] = [
    egui::Color32::from_rgb(90, 190, 255),
    egui::Color32::from_rgb(120, 225, 150),
    egui::Color32::from_rgb(255, 180, 90),
    egui::Color32::from_rgb(200, 150, 255),
    egui::Color32::from_rgb(255, 120, 120),
    egui::Color32::from_rgb(120, 220, 220),
    egui::Color32::from_rgb(230, 160, 220),
    egui::Color32::from_rgb(180, 200, 120),
];

/// 一个实测点；sigma/count/source 来自 PR4-01 CSV，不参与绘图但保留可追溯性。
#[derive(Debug, Clone, PartialEq)]
pub struct FitMeasuredPoint {
    pub dose: f64,
    pub cd: f64,
    pub sigma: f64,
    pub count: u64,
    pub source: String,
}

#[derive(Debug, Clone, PartialEq)]
pub struct FitPredictedPoint {
    pub dose: f64,
    pub cd: f64,
}

#[derive(Debug, Clone, PartialEq)]
pub struct FitCompareGroup {
    pub defocus_nm: f64,
    pub measured: Vec<FitMeasuredPoint>,
    pub predicted: Vec<FitPredictedPoint>,
}

#[derive(Debug, Clone, PartialEq)]
pub struct FitCompareData {
    pub fidelity_level: String,
    pub axis: String,
    pub field_name: String,
    pub field_width: usize,
    pub field_height: usize,
    pub field_dx: f64,
    pub field_dy: f64,
    pub focus_groups: Vec<FitCompareGroup>,
    pub notes: Vec<String>,
}

/// PR4-07: 无标定数据时的统一提示文案（可测试，不含任何绝对 CD 数值）。
pub fn no_data_notice() -> &'static str {
    "无标定数据；仅显示趋势；不输出绝对 CD 预测。请粘贴量测 CSV 后提交对比。"
}

fn finite_f64(value: Option<&Value>) -> Option<f64> {
    let number = value?.as_f64()?;
    number.is_finite().then_some(number)
}

fn finite_meta(result: &Value, key: &str) -> Result<f64, String> {
    finite_f64(result.get(key))
        .ok_or_else(|| format!("fit_compare 结果字段 {} 缺失或非有限。", key))
}

fn positive_usize(result: &Value, key: &str) -> Result<usize, String> {
    let value = result
        .get(key)
        .and_then(Value::as_u64)
        .ok_or_else(|| format!("fit_compare 结果字段 {} 缺失或非整数。", key))?;
    if value == 0 {
        return Err(format!("fit_compare 结果字段 {} 必须大于 0。", key));
    }
    usize::try_from(value)
        .map_err(|_| format!("fit_compare 结果字段 {} 超出平台范围。", key))
}

/// 解析内核结果 envelope。ok:false 返回 Err；逐点非有限值跳过而不是污染绘图。
pub fn parse_fit_compare_json(text: &str) -> Result<FitCompareData, String> {
    let document: Value = serde_json::from_str(text)
        .map_err(|e| format!("fit_compare 结果不是合法 JSON：{}", e))?;
    if document.get("ok").and_then(Value::as_bool) != Some(true) {
        return Err("fit_compare 结果的 ok 必须为 true。".to_string());
    }
    let result = document
        .get("result")
        .ok_or_else(|| "fit_compare 结果缺少 result 对象。".to_string())?;
    if !result.is_object() {
        return Err("fit_compare 结果的 result 必须是对象。".to_string());
    }

    let required_string = |key: &str| -> Result<String, String> {
        result
            .get(key)
            .and_then(Value::as_str)
            .map(str::to_string)
            .ok_or_else(|| format!("fit_compare 结果缺少 result.{}。", key))
    };

    let groups_value = result
        .get("focus_groups")
        .and_then(Value::as_array)
        .ok_or_else(|| "fit_compare 结果缺少 result.focus_groups 数组。".to_string())?;

    let mut focus_groups = Vec::with_capacity(groups_value.len());
    for group in groups_value {
        let defocus_nm = match finite_f64(group.get("defocus_nm")) {
            Some(value) => value,
            None => continue,
        };

        let mut measured = Vec::new();
        if let Some(points) = group.get("measured").and_then(Value::as_array) {
            for point in points {
                let (Some(dose), Some(cd)) = (
                    finite_f64(point.get("dose")),
                    finite_f64(point.get("cd")),
                ) else {
                    continue;
                };
                measured.push(FitMeasuredPoint {
                    dose,
                    cd,
                    sigma: finite_f64(point.get("sigma")).unwrap_or(0.0),
                    count: point.get("count").and_then(Value::as_u64).unwrap_or(0),
                    source: point
                        .get("source")
                        .and_then(Value::as_str)
                        .unwrap_or("")
                        .to_string(),
                });
            }
        }

        let mut predicted = Vec::new();
        if let Some(points) = group.get("predicted").and_then(Value::as_array) {
            for point in points {
                let (Some(dose), Some(cd)) = (
                    finite_f64(point.get("dose")),
                    finite_f64(point.get("cd")),
                ) else {
                    continue;
                };
                predicted.push(FitPredictedPoint { dose, cd });
            }
        }

        focus_groups.push(FitCompareGroup {
            defocus_nm,
            measured,
            predicted,
        });
    }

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

    Ok(FitCompareData {
        fidelity_level: required_string("fidelity_level")?,
        axis: required_string("axis")?,
        field_name: required_string("field_name")?,
        field_width: positive_usize(result, "field_width")?,
        field_height: positive_usize(result, "field_height")?,
        field_dx: finite_meta(result, "field_dx")?,
        field_dy: finite_meta(result, "field_dy")?,
        focus_groups,
        notes,
    })
}

struct Series {
    defocus_nm: f64,
    predicted: Vec<(f64, f64)>,
    measured: Vec<(f64, f64)>,
}

/// 把 field 快照按 PR4-02 行布局拆成各组序列；尺寸不匹配时返回 None。
fn series_from_field(
    data: &FitCompareData,
    field: &FieldSnapshot,
) -> Option<(Vec<f64>, Vec<Series>)> {
    let groups = data.focus_groups.len();
    if field.width <= 0 || field.height <= 0 {
        return None;
    }
    let width = field.width as usize;
    let height = field.height as usize;
    if width != data.field_width || height != 1 + 2 * groups || groups == 0 {
        return None;
    }
    let expected = width.checked_mul(height)?;
    if field.data.len() < expected {
        return None;
    }

    let axis: Vec<f64> = field.data[..width]
        .iter()
        .filter_map(|value| value.is_finite().then_some(f64::from(*value)))
        .collect();
    if axis.len() != width {
        return None;
    }

    let mut series = Vec::with_capacity(groups);
    for (index, group) in data.focus_groups.iter().enumerate() {
        let measured_row = 1 + index;
        let predicted_row = 1 + groups + index;
        let measured = (0..width)
            .filter_map(|column| {
                let value = field.data[measured_row * width + column];
                value
                    .is_finite()
                    .then_some((axis[column], f64::from(value)))
            })
            .collect::<Vec<_>>();
        let predicted = (0..width)
            .filter_map(|column| {
                let value = field.data[predicted_row * width + column];
                value
                    .is_finite()
                    .then_some((axis[column], f64::from(value)))
            })
            .collect::<Vec<_>>();
        series.push(Series {
            defocus_nm: group.defocus_nm,
            predicted,
            measured,
        });
    }
    Some((axis, series))
}

fn series_from_json(data: &FitCompareData) -> (Vec<f64>, Vec<Series>) {
    let mut axis = Vec::new();
    if let Some(group) = data.focus_groups.first() {
        for point in &group.predicted {
            if point.dose.is_finite() {
                axis.push(point.dose);
            }
        }
    }
    let series = data
        .focus_groups
        .iter()
        .map(|group| Series {
            defocus_nm: group.defocus_nm,
            predicted: group
                .predicted
                .iter()
                .filter(|p| p.dose.is_finite() && p.cd.is_finite())
                .map(|p| (p.dose, p.cd))
                .collect(),
            measured: group
                .measured
                .iter()
                .filter(|p| p.dose.is_finite() && p.cd.is_finite())
                .map(|p| (p.dose, p.cd))
                .collect(),
        })
        .collect();
    (axis, series)
}

/// 同坐标系绘图：x 统一取 field row0（无快照时退化为第一组预测剂量轴）。
#[derive(Debug, Default)]
pub struct FitCompareView;

impl FitCompareView {
    pub fn ui(
        &mut self,
        ui: &mut egui::Ui,
        data: Option<&FitCompareData>,
        fit_field: Option<&FieldSnapshot>,
    ) {
        ui.colored_label(
            NOTICE_COLOR,
            "教学级近似/非工程级真值；实测 source 由调用方提供，不代表真实机台数据。",
        );
        let data = match data {
            Some(value) => value,
            None => {
                // 只给趋势并显著提示；此处直接返回，不渲染任何 CD 数值/坐标轴。
                ui.label(
                    egui::RichText::new(no_data_notice())
                        .color(NO_DATA_COLOR)
                        .size(15.0)
                        .strong(),
                );
                return;
            }
        };
        ui.label(format!(
            "fidelity_level：{} / axis：{} / field：{} ({}x{}) / dx={:.4} mJ/cm²",
            data.fidelity_level,
            data.axis,
            data.field_name,
            data.field_width,
            data.field_height,
            data.field_dx
        ));
        if data.focus_groups.is_empty() {
            ui.label("结果中没有 focus_groups，无法绘图。");
            return;
        }

        let (axis, series) = match fit_field.and_then(|field| series_from_field(data, field)) {
            Some(pair) => pair,
            None => series_from_json(data),
        };
        if axis.len() < 2 {
            ui.label("剂量轴不足两个格点，无法绘图。");
            return;
        }

        let mut x_min = f64::INFINITY;
        let mut x_max = f64::NEG_INFINITY;
        for &value in &axis {
            x_min = x_min.min(value);
            x_max = x_max.max(value);
        }
        let mut y_min = f64::INFINITY;
        let mut y_max = f64::NEG_INFINITY;
        for item in &series {
            for &(_, cd) in item.predicted.iter().chain(item.measured.iter()) {
                y_min = y_min.min(cd);
                y_max = y_max.max(cd);
            }
        }
        if !x_min.is_finite() || !x_max.is_finite() || x_max <= x_min {
            x_min = axis[0];
            x_max = axis[axis.len() - 1];
            if x_max <= x_min {
                x_max = x_min + 1.0;
            }
        }
        if !y_min.is_finite() || !y_max.is_finite() {
            y_min = 45.0;
            y_max = 60.0;
        }
        if y_max <= y_min {
            y_min -= 1.0;
            y_max += 1.0;
        }

        let width = ui.available_width().max(360.0).min(780.0);
        let (rect, _) =
            ui.allocate_exact_size(egui::vec2(width, PLOT_HEIGHT), egui::Sense::hover());
        let plot = egui::Rect::from_min_max(
            egui::pos2(rect.min.x + 58.0, rect.min.y + 18.0),
            egui::pos2(rect.max.x - 16.0, rect.max.y - 40.0),
        );
        let to_x = |x: f64| {
            plot.min.x + ((x - x_min) / (x_max - x_min)) as f32 * plot.width()
        };
        let to_y = |y: f64| {
            plot.max.y - ((y - y_min) / (y_max - y_min)) as f32 * plot.height()
        };

        let painter = ui.painter();
        painter.rect_filled(rect, 4.0, PLOT_BG);
        painter.rect_filled(plot, 0.0, egui::Color32::from_gray(18));

        for tick in 0..=4 {
            let cd = y_min + (y_max - y_min) * tick as f64 / 4.0;
            let y = to_y(cd);
            painter.line_segment(
                [egui::pos2(plot.min.x, y), egui::pos2(plot.max.x, y)],
                egui::Stroke::new(1.0_f32, GRID_COLOR),
            );
            painter.text(
                egui::pos2(plot.min.x - 6.0, y),
                egui::Align2::RIGHT_CENTER,
                format!("{:.1}", cd),
                egui::FontId::proportional(11.0),
                TEXT_COLOR,
            );
        }
        let x_step = (axis.len() / 5).max(1);
        for index in (0..axis.len()).step_by(x_step) {
            let x = to_x(axis[index]);
            painter.line_segment(
                [egui::pos2(x, plot.min.y), egui::pos2(x, plot.max.y)],
                egui::Stroke::new(1.0_f32, GRID_COLOR),
            );
            painter.text(
                egui::pos2(x, plot.max.y + 4.0),
                egui::Align2::CENTER_TOP,
                format!("{:.2}", axis[index]),
                egui::FontId::proportional(11.0),
                TEXT_COLOR,
            );
        }
        painter.line_segment(
            [
                egui::pos2(plot.min.x, plot.min.y),
                egui::pos2(plot.min.x, plot.max.y),
            ],
            egui::Stroke::new(1.0_f32, AXIS_COLOR),
        );
        painter.line_segment(
            [
                egui::pos2(plot.min.x, plot.max.y),
                egui::pos2(plot.max.x, plot.max.y),
            ],
            egui::Stroke::new(1.0_f32, AXIS_COLOR),
        );
        painter.text(
            egui::pos2(plot.min.x - 50.0, plot.min.y),
            egui::Align2::LEFT_TOP,
            "CD (nm)",
            egui::FontId::proportional(11.0),
            TEXT_COLOR,
        );
        painter.text(
            egui::pos2(plot.max.x, plot.max.y + 20.0),
            egui::Align2::RIGHT_TOP,
            "dose (mJ/cm²)",
            egui::FontId::proportional(11.0),
            TEXT_COLOR,
        );

        for (index, item) in series.iter().enumerate() {
            let color = GROUP_COLORS
                .get(index)
                .copied()
                .unwrap_or(egui::Color32::WHITE);
            for pair in item.predicted.windows(2) {
                let (x0, y0) = pair[0];
                let (x1, y1) = pair[1];
                if x0.is_finite() && x1.is_finite() && y0.is_finite() && y1.is_finite() {
                    painter.line_segment(
                        [
                            egui::pos2(to_x(x0), to_y(y0)),
                            egui::pos2(to_x(x1), to_y(y1)),
                        ],
                        egui::Stroke::new(2.0_f32, color),
                    );
                }
            }
            for (dose, cd) in &item.measured {
                if dose.is_finite() && cd.is_finite() {
                    let center = egui::pos2(to_x(*dose), to_y(*cd));
                    painter.circle_filled(center, 4.0, color);
                    painter.circle_stroke(
                        center,
                        5.5,
                        egui::Stroke::new(1.0_f32, egui::Color32::from_gray(20)),
                    );
                }
            }
            painter.text(
                egui::pos2(plot.min.x + 6.0, plot.min.y + 4.0 + index as f32 * 15.0),
                egui::Align2::LEFT_TOP,
                format!("defocus {:.1} nm（线=预测 / 点=实测）", item.defocus_nm),
                egui::FontId::proportional(11.0),
                color,
            );
        }
        ui.label("实测行中的 NaN（该剂量格点无实测点）已跳过；实测与预测共用 row0 剂量轴。");
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::path::PathBuf;

    fn sample_json() -> String {
        let doses = (0..11).map(|i| 24.0 + i as f64 * 1.2).collect::<Vec<_>>();
        let predicted = |base: f64| -> Vec<Value> {
            doses
                .iter()
                .enumerate()
                .map(|(i, dose)| {
                    serde_json::json!({"dose": dose, "cd": base + i as f64 * 0.15})
                })
                .collect()
        };
        let measured = |base: f64| -> Vec<Value> {
            vec![
                serde_json::json!({"dose":24.0,"cd":base,"sigma":0.5,"count":10,"source":"synthetic_test"}),
                serde_json::json!({"dose":30.0,"cd":base+0.4,"sigma":0.6,"count":12,"source":"synthetic_test"}),
                serde_json::json!({"dose":36.0,"cd":base+0.8,"sigma":0.7,"count":9,"source":"synthetic_test"}),
            ]
        };
        serde_json::json!({
            "ok": true,
            "result": {
                "status": "ok",
                "fidelity_level": "teaching_v0.1",
                "axis": "dose",
                "field_name": "fit_compare",
                "field_width": 11,
                "field_height": 5,
                "field_dx": 1.2,
                "field_dy": 1,
                "focus_groups": [
                    {"defocus_nm": -50.0, "measured": measured(52.0), "predicted": predicted(50.0)},
                    {"defocus_nm": 50.0, "measured": measured(53.0), "predicted": predicted(51.0)}
                ],
                "notes": ["teaching-scale / non-engineering-grade", "NaN means no measured point"]
            }
        })
        .to_string()
    }

    #[test]
    fn parse_sample_envelope_and_dose_axis() {
        let data = parse_fit_compare_json(&sample_json()).expect("内嵌样例应可解析");
        assert_eq!(data.fidelity_level, "teaching_v0.1");
        assert_eq!(data.axis, "dose");
        assert_eq!(data.field_name, "fit_compare");
        assert_eq!((data.field_width, data.field_height), (11, 5));
        assert!((data.field_dx - 1.2).abs() < 1e-12);
        assert_eq!(data.field_dy, 1.0);
        assert_eq!(data.focus_groups.len(), 2);
        for group in &data.focus_groups {
            assert_eq!(group.measured.len(), 3);
            assert_eq!(group.predicted.len(), 11);
            assert!(group.measured.iter().all(|p| p.source == "synthetic_test"));
            for pair in group.predicted.windows(2) {
                assert!(pair[1].dose > pair[0].dose);
            }
        }
        assert_eq!(data.focus_groups[0].defocus_nm, -50.0);
        assert_eq!(data.focus_groups[1].defocus_nm, 50.0);
    }

    #[test]
    fn parse_skips_non_finite_samples_and_rejects_failure() {
        let mut document: Value = serde_json::from_str(&sample_json()).unwrap();
        document["result"]["focus_groups"][0]["measured"][0]["dose"] = Value::Null;
        document["result"]["focus_groups"][1]["predicted"][3]["cd"] =
            Value::String("NaN".to_string());
        let data = parse_fit_compare_json(&document.to_string()).expect("跳过后仍应可解析");
        assert_eq!(data.focus_groups[0].measured.len(), 2);
        assert_eq!(data.focus_groups[1].predicted.len(), 10);

        document["result"]["field_dx"] = Value::String("NaN".to_string());
        assert!(parse_fit_compare_json(&document.to_string()).is_err());

        let failed = sample_json().replace("\"ok\":true", "\"ok\":false");
        assert!(parse_fit_compare_json(&failed).is_err());
    }

    #[test]
    fn no_data_notice_is_explicit_and_has_no_absolute_cd() {
        let notice = no_data_notice();
        assert!(notice.contains("无标定数据"));
        assert!(notice.contains("仅显示趋势"));
        assert!(notice.contains("不输出绝对 CD 预测"));
        assert!(!notice.contains("cd_nm="));
        assert!(!notice.contains("cd_nm"));
        assert!(!notice.chars().any(|c| c.is_ascii_digit()));
    }

    /// 真实内核输出探针：设置 EUV_DLL_PATH 时才执行，未设置直接跳过。
    #[test]
    fn real_dll_fit_compare_matches_parser() {
        let raw = match std::env::var_os("EUV_DLL_PATH") {
            Some(value) if !value.is_empty() => value,
            _ => {
                eprintln!("EUV_DLL_PATH 未设置，跳过 PR4-02 真实 DLL 探针");
                return;
            }
        };
        let kernel = match crate::ffi::EuvKernel::load(&PathBuf::from(raw)) {
            Ok(kernel) => kernel,
            Err(e) => panic!("加载内核 DLL 失败：{}", e),
        };
        let session = match kernel.session() {
            Ok(session) => session,
            Err(e) => panic!("创建会话失败：{}", e),
        };
        let config = r#"{
            "mode":"teaching",
            "source":{"shape":"circle","sigma":0.3,"dose":30.0,"wavelength":13.5},
            "mask":{"type":"1d_line_space","pitch":100.0,"cd":50.0},
            "optics":{"na":0.33,"defocus":0.0},
            "resist":{
                "dill":{"a":0.001,"b":0.05,"c":0.5,"thickness_nm":30.0},
                "peb":{"diffusion_nm":5.0,"reaction_rate":0.02,"dt":1.0},
                "develop":{"threshold":0.7,"mack_n":4.0,"mack_m":0.0,"develop_time":30.0},
                "shot_noise":{"enabled":true,"seed":12345}
            },
            "metrology":{
                "target_cd_nm":50.0,
                "cd":{"target_nm":50.0},
                "nils":{"threshold":0.3},
                "ler":{"seed":12345,"amplitude_nm":1.0,"edge_sample_nm":2.0,"correlation_length_nm":20.0}
            }
        }"#;
        let csv = "dose_mJ_cm2,defocus_nm,cd_nm,cd_sigma_nm,sample_count,source\n\
                   26,-50,55,0.8,10,synthetic_test\n\
                   30,-50,52,0.7,12,synthetic_test\n\
                   34,-50,54,0.6,9,synthetic_test\n\
                   26,50,55.5,0.8,10,synthetic_test\n\
                   30,50,52.5,0.7,12,synthetic_test\n\
                   34,50,54.5,0.6,9,synthetic_test\n";
        let request = serde_json::json!({
            "cmd": "fit_compare",
            "config": serde_json::from_str::<Value>(config).unwrap(),
            "measurements": csv,
        })
        .to_string();
        let json = match session.exec(&request) {
            Ok(json) => json,
            Err(e) => panic!("fit_compare 执行失败：{}", e),
        };
        let data = match parse_fit_compare_json(&json) {
            Ok(data) => data,
            Err(e) => panic!("真实 fit_compare 输出无法解析：{}", e),
        };
        assert_eq!(data.focus_groups.len(), 2);
        assert!(data.focus_groups.iter().all(|g| g.measured.len() == 3));
        assert!(data.focus_groups.iter().all(|g| g.predicted.len() == 11));
        let field = match session.field("fit_compare") {
            Ok(field) => field,
            Err(e) => panic!("euv_field(fit_compare) 失败：{}", e),
        };
        assert_eq!((field.width, field.height), (11, 5));
        assert_eq!(field.data.len(), 55);
    }
}
