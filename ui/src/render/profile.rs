//! PR3-06: 胶轮廓叠加与 CD 标尺。
//!
//! CD 算法逐行对齐 `core/src/physics/Develop.cpp` 的
//! `EuvDevelopment::cd_from_profile`（教学级 L0、非工程级）；本模块只做可视化
//! 与同口径复核，不产出工程级真值或可流片结论。

use crate::ffi::FieldSnapshot;
use eframe::egui;

const PLOT_HEIGHT: f32 = 200.0;
const FOOTER_HEIGHT: f32 = 20.0;
const RESIST_COLOR: egui::Color32 = egui::Color32::from_rgb(80, 210, 140);
const AERIAL_COLOR: egui::Color32 = egui::Color32::from_rgb(255, 175, 70);
const THRESHOLD_COLOR: egui::Color32 = egui::Color32::from_rgb(235, 225, 90);
const CD_COLOR: egui::Color32 = egui::Color32::from_rgb(120, 190, 255);
const GRID_COLOR: egui::Color32 = egui::Color32::from_gray(100);
const PLOT_BG: egui::Color32 = egui::Color32::from_gray(28);

fn safe(value: f32) -> f64 {
    if value.is_finite() {
        value as f64
    } else {
        0.0
    }
}

/// 与 C++ 一致的穿越点搜索：左侧取 <= center 的最大 x，右侧取 >= center 的最小 x。
fn crossing_pair(snapshot: &FieldSnapshot, threshold: f64) -> (Option<f64>, Option<f64>) {
    let width = snapshot.width as usize;
    let center = 0.5 * (snapshot.width as f64 - 1.0);
    let mut left: Option<f64> = None;
    let mut right: Option<f64> = None;

    for i in 0..width.saturating_sub(1) {
        let a = safe(snapshot.data[i]);
        let b = safe(snapshot.data[i + 1]);
        // 与 C++ 的 above() 相同：安全值 >= 阈值视为同一侧。
        if (a >= threshold) == (b >= threshold) {
            continue;
        }
        let span = b - a;
        let mut fraction = if span != 0.0 {
            (threshold - a) / span
        } else {
            0.0
        };
        if !fraction.is_finite() {
            fraction = 0.0;
        }
        fraction = fraction.clamp(0.0, 1.0);
        let x = i as f64 + fraction;
        if x <= center && left.map_or(true, |value| x > value) {
            left = Some(x);
        }
        if x >= center && right.map_or(true, |value| x < value) {
            right = Some(x);
        }
    }
    (left, right)
}

/// 逐行复刻 `Develop.cpp::EuvDevelopment::cd_from_profile` 的语义。
///
/// 教学级 L0、非工程级：只用于 UI 与内核报告 CD 的同口径核对。
pub fn cd_from_profile(snapshot: &FieldSnapshot, threshold: f64) -> Result<f64, String> {
    if snapshot.width <= 0 {
        return Err(format!("胶轮廓宽度无效：width={}", snapshot.width));
    }
    if snapshot.height != 1 {
        return Err(format!(
            "胶轮廓高度无效：期望 1 行，实际 {}",
            snapshot.height
        ));
    }
    if snapshot.data.len() < snapshot.width as usize {
        return Err(format!(
            "胶轮廓数据不足：width={}，data.len()={}",
            snapshot.width,
            snapshot.data.len()
        ));
    }
    if !snapshot.dx_nm.is_finite() || snapshot.dx_nm <= 0.0 {
        return Err(format!("dx_nm 无效：{}", snapshot.dx_nm));
    }
    if !threshold.is_finite() || !(0.0..=1.0).contains(&threshold) {
        return Err(format!("显影阈值越界：{}，应在 [0, 1] 内", threshold));
    }

    match crossing_pair(snapshot, threshold) {
        (Some(left), Some(right)) if right > left => {
            Ok((right - left) * snapshot.dx_nm as f64)
        }
        // 与 C++ 一致：穿越点不足或左右重合时返回 0，而不是报错。
        _ => Ok(0.0),
    }
}

/// 胶轮廓视图：1D 剩余胶厚曲线、阈值虚线、CD 标尺与可选 aerial 上下文。
pub struct ProfileView {
    pub show_aerial_overlay: bool,
}

impl Default for ProfileView {
    fn default() -> Self {
        Self {
            show_aerial_overlay: true,
        }
    }
}

impl ProfileView {
    pub fn ui(
        &mut self,
        ui: &mut egui::Ui,
        resist: Option<&FieldSnapshot>,
        aerial_row: Option<&FieldSnapshot>,
        threshold: f64,
        reported_cd_nm: Option<f64>,
    ) {
        ui.colored_label(
            egui::Color32::from_rgb(255, 205, 80),
            "教学级近似：薄掩模 + 标量成像 + 单层胶模型，非工程级真值",
        );
        ui.checkbox(&mut self.show_aerial_overlay, "叠加 aerial 行（仅上下文）");

        let resist = match resist {
            Some(value) => value,
            None => {
                ui.label("尚无胶轮廓，请运行 simulate");
                return;
            }
        };
        if resist.width <= 0 || resist.height != 1 || resist.data.len() < resist.width as usize {
            ui.colored_label(
                egui::Color32::RED,
                format!(
                    "胶轮廓快照无效：width={}, height={}, data.len()={}",
                    resist.width,
                    resist.height,
                    resist.data.len()
                ),
            );
            return;
        }
        if !resist.dx_nm.is_finite() || resist.dx_nm <= 0.0 {
            ui.colored_label(
                egui::Color32::RED,
                format!("胶轮廓 dx_nm 无效：{}", resist.dx_nm),
            );
            return;
        }

        let cd = match cd_from_profile(resist, threshold) {
            Ok(value) => value,
            Err(err) => {
                ui.colored_label(egui::Color32::RED, format!("CD 计算失败：{}", err));
                return;
            }
        };

        let available = ui.available_width().max(320.0);
        let (_, area) = ui.allocate_space(egui::vec2(available, PLOT_HEIGHT));
        let rect = egui::Rect::from_min_max(
            area.min,
            egui::pos2(area.max.x, area.max.y - FOOTER_HEIGHT),
        );
        // painter 持有 ui 的不可变借用，aerial 说明文字延后到绘制结束后再提交。
        let mut aerial_note: Option<String> = None;
        let painter = ui.painter();
        painter.rect_filled(rect, 3.0, PLOT_BG);

        let x_max_nm = (resist.width as f64 - 1.0) * resist.dx_nm as f64;
        let to_px_x = |x_nm: f64| -> f32 {
            if x_max_nm > 0.0 {
                rect.min.x + (x_nm / x_max_nm) as f32 * rect.width()
            } else {
                rect.min.x
            }
        };
        let to_px_y = |value: f64| -> f32 {
            rect.max.y - (value.clamp(0.0, 1.0)) as f32 * rect.height()
        };

        // 网格：y = 0 / 0.5 / 1，x = 0 / x_max。
        for level in [0.0_f64, 0.5, 1.0] {
            let y = to_px_y(level);
            painter.line_segment(
                [egui::pos2(rect.min.x, y), egui::pos2(rect.max.x, y)],
                egui::Stroke::new(1.0_f32, GRID_COLOR),
            );
        }
        painter.line_segment(
            [
                egui::pos2(to_px_x(0.0), rect.min.y),
                egui::pos2(to_px_x(0.0), rect.max.y),
            ],
            egui::Stroke::new(1.0_f32, GRID_COLOR),
        );

        // 阈值水平虚线。
        let threshold_y = to_px_y(threshold);
        dashed_line(
            painter,
            egui::pos2(rect.min.x, threshold_y),
            egui::pos2(rect.max.x, threshold_y),
            egui::Stroke::new(1.5_f32, THRESHOLD_COLOR),
            6.0,
            4.0,
        );
        painter.text(
            egui::pos2(rect.max.x - 4.0, threshold_y - 2.0),
            egui::Align2::RIGHT_BOTTOM,
            format!("阈值 {:.3}", threshold),
            egui::FontId::proportional(11.0),
            THRESHOLD_COLOR,
        );

        // 剩余胶厚曲线（x 轴单位 nm，y 轴归一化厚度）。
        let width = resist.width as usize;
        for i in 0..width.saturating_sub(1) {
            let x0 = to_px_x(i as f64 * resist.dx_nm as f64);
            let x1 = to_px_x((i + 1) as f64 * resist.dx_nm as f64);
            painter.line_segment(
                [
                    egui::pos2(x0, to_px_y(safe(resist.data[i]))),
                    egui::pos2(x1, to_px_y(safe(resist.data[i + 1]))),
                ],
                egui::Stroke::new(2.0_f32, RESIST_COLOR),
            );
        }
        painter.text(
            rect.min + egui::vec2(6.0, 4.0),
            egui::Align2::LEFT_TOP,
            "剩余胶厚（归一化） / x (nm)",
            egui::FontId::proportional(11.0),
            RESIST_COLOR,
        );
        painter.text(
            egui::pos2(rect.min.x + 4.0, rect.max.y + 2.0),
            egui::Align2::LEFT_TOP,
            "0 nm",
            egui::FontId::proportional(11.0),
            egui::Color32::from_gray(170),
        );
        painter.text(
            egui::pos2(rect.max.x - 4.0, rect.max.y + 2.0),
            egui::Align2::RIGHT_TOP,
            format!("{:.1} nm", x_max_nm),
            egui::FontId::proportional(11.0),
            egui::Color32::from_gray(170),
        );

        // aerial 仅作上下文：归一化后以另一颜色虚线叠加。
        if self.show_aerial_overlay {
            match aerial_row {
                Some(aerial) if aerial.width > 0 && aerial.height == 1 && aerial.data.len() >= aerial.width as usize => {
                    let count = aerial.width as usize;
                    let mut min = f64::INFINITY;
                    let mut max = f64::NEG_INFINITY;
                    for &value in &aerial.data[..count] {
                        let safe_value = safe(value);
                        min = min.min(safe_value);
                        max = max.max(safe_value);
                    }
                    let span = max - min;
                    let normalize = |value: f64| -> f64 {
                        if span > 0.0 {
                            (value - min) / span
                        } else {
                            0.5
                        }
                    };
                    for i in 0..count.saturating_sub(1) {
                        let x0 = to_px_x(i as f64 * aerial.dx_nm as f64);
                        let x1 = to_px_x((i + 1) as f64 * aerial.dx_nm as f64);
                        dashed_line(
                            painter,
                            egui::pos2(x0, to_px_y(normalize(safe(aerial.data[i])))),
                            egui::pos2(x1, to_px_y(normalize(safe(aerial.data[i + 1])))),
                            egui::Stroke::new(1.5_f32, AERIAL_COLOR),
                            5.0,
                            3.0,
                        );
                    }
                    aerial_note = Some("aerial 行：仅作上下文，CD 以胶轮廓为准".to_string());
                }
                _ => {
                    aerial_note = Some("尚无 aerial 行快照；轮廓与 CD 不受影响。".to_string());
                }
            }
        }

        // CD 标尺：两条竖直标记 + 横向双向箭头。
        let (left, right) = crossing_pair(resist, threshold);
        if let (Some(left), Some(right)) = (left, right) {
            if right > left {
                let x_left = to_px_x(left * resist.dx_nm as f64);
                let x_right = to_px_x(right * resist.dx_nm as f64);
                let cd_stroke = egui::Stroke::new(1.5_f32, CD_COLOR);
                dashed_line(
                    painter,
                    egui::pos2(x_left, rect.min.y),
                    egui::pos2(x_left, rect.max.y),
                    cd_stroke,
                    5.0,
                    4.0,
                );
                dashed_line(
                    painter,
                    egui::pos2(x_right, rect.min.y),
                    egui::pos2(x_right, rect.max.y),
                    cd_stroke,
                    5.0,
                    4.0,
                );
                let arrow_y = rect.max.y - 14.0;
                painter.line_segment(
                    [egui::pos2(x_left, arrow_y), egui::pos2(x_right, arrow_y)],
                    egui::Stroke::new(2.0_f32, CD_COLOR),
                );
                if x_right - x_left > 14.0 {
                    for (tip, sign) in [(x_left, 1.0_f32), (x_right, -1.0_f32)] {
                        let wing = tip + sign * 6.0;
                        painter.line_segment(
                            [egui::pos2(wing, arrow_y - 4.0), egui::pos2(tip, arrow_y)],
                            cd_stroke,
                        );
                        painter.line_segment(
                            [egui::pos2(tip, arrow_y), egui::pos2(wing, arrow_y + 4.0)],
                            cd_stroke,
                        );
                    }
                }
                painter.text(
                    egui::pos2((x_left + x_right) * 0.5, arrow_y - 5.0),
                    egui::Align2::CENTER_BOTTOM,
                    format!("CD = {:.3} nm", cd),
                    egui::FontId::proportional(12.0),
                    CD_COLOR,
                );
            }
        }

        if let Some(note) = aerial_note {
            ui.colored_label(AERIAL_COLOR, note);
        }

        // 不允许静默不一致：差值超过 0.05 nm 必须用红字提示。
        match reported_cd_nm {
            Some(reported) if (cd - reported).abs() > 0.05 => {
                ui.colored_label(
                    egui::Color32::RED,
                    format!(
                        "轮廓计算 CD={:.4} nm / 内核报告 CD={:.4} nm / 差值={:.4} nm；不一致，请检查参数与快照",
                        cd,
                        reported,
                        (cd - reported).abs()
                    ),
                );
            }
            Some(reported) => {
                ui.label(format!(
                    "轮廓计算 CD={:.4} nm / 内核报告 CD={:.4} nm / 差值={:.4} nm",
                    cd,
                    reported,
                    (cd - reported).abs()
                ));
            }
            None => {
                ui.label(format!("轮廓计算 CD={:.4} nm（内核报告 CD 未解析）", cd));
            }
        }
        if cd == 0.0 {
            ui.label("未发现有效左右穿越：按与内核相同口径返回 CD=0 nm。");
        }
    }
}

/// 手写虚线，避免依赖 egui 版本的 Stroke 虚线 API。
fn dashed_line(
    painter: &egui::Painter,
    from: egui::Pos2,
    to: egui::Pos2,
    stroke: egui::Stroke,
    dash: f32,
    gap: f32,
) {
    let delta = to - from;
    let length = delta.length();
    if !length.is_finite() || length <= 0.0 || dash <= 0.0 {
        return;
    }
    let direction = delta / length;
    let mut offset = 0.0_f32;
    while offset < length {
        let end = (offset + dash).min(length);
        painter.line_segment([from + direction * offset, from + direction * end], stroke);
        offset += dash + gap;
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::ffi::EuvKernel;
    use std::path::PathBuf;

    fn snapshot(data: Vec<f32>, width: i32, height: i32, dx_nm: f32) -> FieldSnapshot {
        FieldSnapshot {
            data,
            width,
            height,
            dx_nm,
            dy_nm: dx_nm,
        }
    }

    #[test]
    fn cd_from_profile_plateau_step_is_four_nm() {
        // 四像素宽的平台：两次穿越 x=1.5 与 x=5.5，与 C++ 同一口径，CD=4.0 nm。
        let field = snapshot(vec![0.0, 0.0, 1.0, 1.0, 1.0, 1.0, 0.0, 0.0], 8, 1, 1.0);
        let cd = cd_from_profile(&field, 0.5).expect("合法剖面不应失败");
        assert!((cd - 4.0).abs() < 1e-12, "期望 4.0 nm，实际 {}", cd);
    }

    #[test]
    fn cd_from_profile_single_boundary_edge_collapses_to_zero() {
        // 边界紧邻的单次穿越：C++ 中 left 与 right 同为 3.5，right>left 不成立，故 CD=0。
        // 这与 Develop.cpp::cd_from_profile 的判定完全一致（不是"线宽 4"的直觉口径）。
        let field = snapshot(vec![1.0, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0, 0.0], 8, 1, 1.0);
        let cd = cd_from_profile(&field, 0.5).expect("合法剖面不应失败");
        assert_eq!(cd, 0.0);
    }

    #[test]
    fn cd_from_profile_linear_crossings_match_hand_calculation() {
        // 左穿越 i=0: (0->0.75) fraction=2/3 => x=2/3；
        // 右穿越 i=5: (0.75->0.25) fraction=0.5 => x=5.5；CD=(5.5-2/3)*1=29/6。
        let field = snapshot(
            vec![0.0, 0.75, 1.0, 1.0, 1.0, 0.75, 0.25, 0.0],
            8,
            1,
            1.0,
        );
        let cd = cd_from_profile(&field, 0.5).expect("合法剖面不应失败");
        assert!(
            (cd - 29.0 / 6.0).abs() < 1e-12,
            "期望 {:.6} nm，实际 {:.6} nm",
            29.0 / 6.0,
            cd
        );
    }

    #[test]
    fn cd_from_profile_rejects_invalid_inputs() {
        let good = snapshot(vec![0.0, 1.0, 1.0, 0.0], 4, 1, 1.0);
        assert!(cd_from_profile(&snapshot(vec![0.0], 0, 1, 1.0), 0.5).is_err());
        assert!(cd_from_profile(&snapshot(vec![0.0; 4], 4, 2, 1.0), 0.5).is_err());
        assert!(cd_from_profile(&snapshot(vec![0.0, 1.0], 4, 1, 1.0), 0.5).is_err());
        assert!(cd_from_profile(&snapshot(vec![0.0; 4], 4, 1, f32::NAN), 0.5).is_err());
        assert!(cd_from_profile(&snapshot(vec![0.0; 4], 4, 1, 0.0), 0.5).is_err());
        assert!(cd_from_profile(&good, f64::NAN).is_err());
        assert!(cd_from_profile(&good, -0.1).is_err());
        assert!(cd_from_profile(&good, 1.1).is_err());
    }

    #[test]
    fn cd_from_profile_without_two_crossings_returns_zero() {
        let flat = snapshot(vec![0.0, 0.0, 0.0, 0.0], 4, 1, 1.0);
        assert_eq!(cd_from_profile(&flat, 0.5).unwrap(), 0.0);
    }

    /// 真实 DLL 端到端：resist 快照尺寸与 CD 数值必须和内核报告一致。
    #[test]
    fn real_dll_resist_profile_cd_matches_reported() {
        let raw = match std::env::var_os("EUV_DLL_PATH") {
            Some(value) if !value.is_empty() => value,
            _ => {
                eprintln!("EUV_DLL_PATH 未设置，跳过 PR3-06 真实 DLL 端到端测试");
                return;
            }
        };
        let kernel = match EuvKernel::load(&PathBuf::from(raw)) {
            Ok(value) => value,
            Err(e) => panic!("加载内核 DLL 失败：{}", e),
        };
        let session = match kernel.session() {
            Ok(value) => value,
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
        let request = format!("{{\"cmd\":\"simulate\",\"config\":{}}}", config);
        let json = match session.exec(&request) {
            Ok(value) => value,
            Err(e) => panic!("simulate 失败：{}", e),
        };
        let resist = match session.field("resist") {
            Ok(value) => value,
            Err(e) => panic!("取 resist 快照失败：{}", e),
        };
        assert_eq!(resist.width, 64);
        assert_eq!(resist.height, 1);
        assert_eq!(resist.data.len(), 64);

        let document: serde_json::Value =
            serde_json::from_str(&json).expect("simulate 结果应为合法 JSON");
        let reported = document["result"]["metrics"]["cd_nm"]
            .as_f64()
            .expect("结果应包含 result.metrics.cd_nm");
        let cd = cd_from_profile(&resist, 0.7).expect("真实胶轮廓应可计算 CD");
        eprintln!("PR3-06 CD 对齐：轮廓={:.6} nm，内核={:.6} nm，差值={:.6} nm", cd, reported, (cd - reported).abs());
        assert!(
            (cd - reported).abs() < 0.05,
            "轮廓 CD 与内核报告 CD 不一致：{:.6} vs {:.6}",
            cd,
            reported
        );
    }
}
