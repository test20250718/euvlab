//! PR3-07: Bossung 曲线面板。
//!
//! 数据来自内核 `process_window` 的 JSON envelope：result.csv 是 Bossung 表，
//! result 中同时给出 DoF / EL / best dose / best focus / fidelity_level。
//! 本模块只做解析、绘制与点击命中回写；不修改内核，也不产出工程级结论。

use eframe::egui;
use serde_json::Value;

/// 内核 `command_process_window` 的固定教学剂量网格（mJ/cm²）。
///
/// 这是 `core/src/api/Session.cpp::command_process_window` 中写死的
/// `{24, 27, 30, 33, 36}` 固定教学网格，不是用户在参数面板自由输入的剂量；
/// CSV 表头只有 dose_1..dose_5，剂量值必须按此网格还原。
pub const DOSE_GRID_MJ: [f64; 5] = [24.0, 27.0, 30.0, 33.0, 36.0];

/// 内核 CSV 注释中的教学目标 CD 与容差：target_cd_nm=50，tolerance_nm=+/-5。
pub const TARGET_CD_NM: f64 = 50.0;
pub const CD_TOLERANCE_NM: f64 = 5.0;

const PLOT_HEIGHT: f32 = 300.0;
const PLOT_BG: egui::Color32 = egui::Color32::from_gray(24);
const AXIS_COLOR: egui::Color32 = egui::Color32::from_gray(160);
const GRID_COLOR: egui::Color32 = egui::Color32::from_gray(70);
const TEXT_COLOR: egui::Color32 = egui::Color32::from_gray(190);
const TARGET_COLOR: egui::Color32 = egui::Color32::from_rgb(235, 225, 90);
const BEST_COLOR: egui::Color32 = egui::Color32::from_rgb(255, 140, 200);
const CURVE_COLORS: [egui::Color32; 5] = [
    egui::Color32::from_rgb(90, 190, 255),
    egui::Color32::from_rgb(120, 225, 150),
    egui::Color32::from_rgb(255, 180, 90),
    egui::Color32::from_rgb(200, 150, 255),
    egui::Color32::from_rgb(255, 120, 120),
];

/// 解析后的 Bossung 数据。`cd_nm` 按行存放离焦、按列存放剂量：
/// `cd_nm[focus_index][dose_index]`。
#[derive(Debug, Clone, PartialEq)]
pub struct BossungData {
    pub doses: Vec<f64>,
    pub defocus_nm: Vec<f64>,
    pub cd_nm: Vec<Vec<f64>>,
    pub dof_nm: f64,
    pub el_percent: f64,
    pub best_dose: f64,
    pub best_focus: f64,
    pub fidelity_level: String,
}

impl BossungData {
    /// 取指定剂量列、离焦行的 CD；索引越界返回 None。
    pub fn cd_at(&self, dose_index: usize, focus_index: usize) -> Option<f64> {
        let row = self.cd_nm.get(focus_index)?;
        if dose_index >= self.doses.len() || dose_index >= row.len() {
            return None;
        }
        let value = row[dose_index];
        value.is_finite().then_some(value)
    }

    /// 找到与图中数据坐标 (x_nm=离焦, y_cd=CD) 最近的采样点。
    ///
    /// 查询点先按当前绘图域映射到屏幕，再与所有采样点的屏幕坐标比较；
    /// 图外（映射后不在 `plot` 内）返回 None。返回值为 (dose, defocus)。
    pub fn nearest_point(
        &self,
        x_nm: f64,
        y_cd: f64,
        plot: egui::Rect,
    ) -> Option<(f64, f64)> {
        if plot.width() <= 0.0 || plot.height() <= 0.0 {
            return None;
        }
        let bounds = self.plot_bounds();
        let query = to_screen(x_nm, y_cd, bounds, plot);
        if !plot.contains(query) {
            return None;
        }

        let mut best: Option<(f64, f64, f64)> = None; // dist², dose, defocus
        for (focus_index, &focus) in self.defocus_nm.iter().enumerate() {
            for (dose_index, &dose) in self.doses.iter().enumerate() {
                let cd = match self.cd_at(dose_index, focus_index) {
                    Some(value) => value,
                    None => continue,
                };
                let screen = to_screen(focus, cd, bounds, plot);
                let dx = screen.x - query.x;
                let dy = screen.y - query.y;
                let distance = (dx * dx + dy * dy) as f64;
                if best.map_or(true, |(current, _, _)| distance < current) {
                    best = Some((distance, dose, focus));
                }
            }
        }
        best.map(|(_, dose, focus)| (dose, focus))
    }

    /// 绘图域：x 为实际离焦采样范围，y 同时覆盖 CD 数据与目标 ±容差带。
    fn plot_bounds(&self) -> (f64, f64, f64, f64) {
        let mut x_min = f64::INFINITY;
        let mut x_max = f64::NEG_INFINITY;
        for &value in &self.defocus_nm {
            x_min = x_min.min(value);
            x_max = x_max.max(value);
        }
        let mut y_min = f64::INFINITY;
        let mut y_max = f64::NEG_INFINITY;
        for row in &self.cd_nm {
            for &value in row {
                y_min = y_min.min(value);
                y_max = y_max.max(value);
            }
        }
        if !x_min.is_finite() || !x_max.is_finite() {
            x_min = -100.0;
            x_max = 100.0;
        }
        if !y_min.is_finite() || !y_max.is_finite() {
            y_min = TARGET_CD_NM - CD_TOLERANCE_NM;
            y_max = TARGET_CD_NM + CD_TOLERANCE_NM;
        }
        y_min = y_min.min(TARGET_CD_NM - CD_TOLERANCE_NM);
        y_max = y_max.max(TARGET_CD_NM + CD_TOLERANCE_NM);
        if x_max <= x_min {
            x_min -= 1.0;
            x_max += 1.0;
        }
        if y_max <= y_min {
            y_min -= 1.0;
            y_max += 1.0;
        }
        (x_min, x_max, y_min, y_max)
    }

    /// best dose 不在固定网格上时，在剂量维度线性插值，仅用于画标记。
    fn cd_at_dose(&self, focus_index: usize, dose: f64) -> Option<f64> {
        let row = self.cd_nm.get(focus_index)?;
        if self.doses.len() != row.len() || self.doses.is_empty() || !dose.is_finite() {
            return None;
        }
        if dose <= self.doses[0] {
            return row[0].into();
        }
        let last = self.doses.len() - 1;
        if dose >= self.doses[last] {
            return row[last].into();
        }
        for i in 0..last {
            let left = self.doses[i];
            let right = self.doses[i + 1];
            if dose >= left && dose <= right && right > left {
                let fraction = (dose - left) / (right - left);
                return Some(row[i] * (1.0 - fraction) + row[i + 1] * fraction);
            }
        }
        None
    }
}

fn to_screen(
    x_nm: f64,
    y_cd: f64,
    (x_min, x_max, y_min, y_max): (f64, f64, f64, f64),
    plot: egui::Rect,
) -> egui::Pos2 {
    // 不在这里 clamp：nearest_point 需要靠映射后的屏幕坐标判断"图外"。
    let nx = (x_nm - x_min) / (x_max - x_min);
    let ny = (y_cd - y_min) / (y_max - y_min);
    egui::pos2(
        plot.min.x + nx as f32 * plot.width(),
        plot.max.y - ny as f32 * plot.height(),
    )
}

fn from_screen(
    pos: egui::Pos2,
    (x_min, x_max, y_min, y_max): (f64, f64, f64, f64),
    plot: egui::Rect,
) -> (f64, f64) {
    let nx = (pos.x - plot.min.x) / plot.width();
    let ny = (plot.max.y - pos.y) / plot.height();
    (
        x_min + nx as f64 * (x_max - x_min),
        y_min + ny as f64 * (y_max - y_min),
    )
}

/// 解析内核结果 envelope。失败时返回中文错误，调用方可保留旧数据。
pub fn parse_result_json(text: &str) -> Result<BossungData, String> {
    let document: Value = serde_json::from_str(text)
        .map_err(|e| format!("Bossung 结果不是合法 JSON：{}", e))?;
    if document.get("ok").and_then(Value::as_bool) != Some(true) {
        return Err("Bossung 结果的 ok 必须为 true。".to_string());
    }
    let result = document
        .get("result")
        .ok_or_else(|| "Bossung 结果缺少 result 对象。".to_string())?;
    if !result.is_object() {
        return Err("Bossung 结果的 result 必须是对象。".to_string());
    }

    let csv = result
        .get("csv")
        .and_then(Value::as_str)
        .ok_or_else(|| "Bossung 结果缺少 result.csv 字符串。".to_string())?;
    let dof_nm = finite_field(result, "dof_nm")?;
    let el_percent = finite_field(result, "el_percent")?;
    let best_dose = finite_field(result, "best_dose")?;
    let best_focus = finite_field(result, "best_focus")?;
    let fidelity_level = result
        .get("fidelity_level")
        .and_then(Value::as_str)
        .ok_or_else(|| "Bossung 结果缺少 result.fidelity_level。".to_string())?
        .to_string();

    let (defocus_nm, cd_nm) = parse_bossung_csv(csv)?;
    Ok(BossungData {
        doses: DOSE_GRID_MJ.to_vec(),
        defocus_nm,
        cd_nm,
        dof_nm,
        el_percent,
        best_dose,
        best_focus,
        fidelity_level,
    })
}

fn finite_field(result: &Value, key: &str) -> Result<f64, String> {
    let value = result
        .get(key)
        .and_then(Value::as_f64)
        .ok_or_else(|| format!("Bossung 结果缺少数值字段 {}。", key))?;
    if !value.is_finite() {
        return Err(format!("Bossung 结果字段 {} 不是有限数值。", key));
    }
    Ok(value)
}

fn parse_bossung_csv(csv: &str) -> Result<(Vec<f64>, Vec<Vec<f64>>), String> {
    let expected_columns = DOSE_GRID_MJ.len() + 1;
    let mut header_seen = false;
    let mut defocus_nm = Vec::with_capacity(DOSE_GRID_MJ.len());
    let mut cd_nm = Vec::with_capacity(DOSE_GRID_MJ.len());

    for (index, raw_line) in csv.lines().enumerate() {
        let line = raw_line.trim();
        if line.is_empty() || line.starts_with('#') {
            continue;
        }
        let cells: Vec<&str> = line.split(',').map(str::trim).collect();
        if cells.len() != expected_columns {
            return Err(format!(
                "Bossung CSV 第 {} 行列数错误：期望 {}，实际 {}。",
                index + 1,
                expected_columns,
                cells.len()
            ));
        }

        if !header_seen {
            if cells[0] != "defocus_nm" {
                return Err(format!(
                    "Bossung CSV 表头首列应为 defocus_nm，实际为 {}。",
                    cells[0]
                ));
            }
            for (dose_index, cell) in cells[1..].iter().enumerate() {
                let expected = format!("dose_{}", dose_index + 1);
                if *cell != expected {
                    return Err(format!(
                        "Bossung CSV 表头第 {} 列应为 {}，实际为 {}。",
                        dose_index + 2,
                        expected,
                        cell
                    ));
                }
            }
            header_seen = true;
            continue;
        }

        let focus = parse_csv_number(cells[0], index + 1, "defocus_nm")?;
        let mut row = Vec::with_capacity(DOSE_GRID_MJ.len());
        for (dose_index, cell) in cells[1..].iter().enumerate() {
            row.push(parse_csv_number(
                cell,
                index + 1,
                &format!("dose_{}", dose_index + 1),
            )?);
        }
        defocus_nm.push(focus);
        cd_nm.push(row);
    }

    if !header_seen {
        return Err("Bossung CSV 缺少表头。".to_string());
    }
    if defocus_nm.len() != DOSE_GRID_MJ.len() || cd_nm.len() != DOSE_GRID_MJ.len() {
        return Err(format!(
            "Bossung CSV 行数错误：期望 {} 行离焦数据，实际 {} 行。",
            DOSE_GRID_MJ.len(),
            defocus_nm.len()
        ));
    }
    Ok((defocus_nm, cd_nm))
}

fn parse_csv_number(cell: &str, line: usize, column: &str) -> Result<f64, String> {
    let value = cell
        .parse::<f64>()
        .map_err(|_| format!("Bossung CSV 第 {} 行 {} 列不是数值：{}。", line, column, cell))?;
    if !value.is_finite() {
        return Err(format!(
            "Bossung CSV 第 {} 行 {} 列不是有限数值：{}。",
            line, column, cell
        ));
    }
    Ok(value)
}

/// Bossung 视图：五条剂量曲线、目标 CD 容差带、best dose/focus 标记。
#[derive(Debug, Default)]
pub struct BossungView;

impl BossungView {
    pub fn ui(
        &mut self,
        ui: &mut egui::Ui,
        data: Option<&BossungData>,
        on_point: &mut dyn FnMut(f64, f64),
    ) {
        ui.colored_label(
            TARGET_COLOR,
            "教学级近似、非工程级真值；仅作教学观察，不作为工程判据或流片依据。",
        );
        let data = match data {
            Some(value) => value,
            None => {
                ui.label("尚无 Bossung 数据，请运行 process-window");
                return;
            }
        };

        ui.label(format!(
            "DoF={:.1} nm / EL={:.1} % / best dose={:.4} mJ/cm² / best focus={:.1} nm",
            data.dof_nm, data.el_percent, data.best_dose, data.best_focus
        ));
        ui.label(format!("fidelity_level：{}", data.fidelity_level));

        let width = ui.available_width().max(360.0).min(760.0);
        let (rect, response) =
            ui.allocate_exact_size(egui::vec2(width, PLOT_HEIGHT), egui::Sense::click());
        let plot = egui::Rect::from_min_max(
            egui::pos2(rect.min.x + 58.0, rect.min.y + 18.0),
            egui::pos2(rect.max.x - 16.0, rect.max.y - 34.0),
        );
        let bounds = data.plot_bounds();
        let (x_min, _x_max, y_min, y_max) = bounds;
        let to_x = |x_nm: f64| to_screen(x_nm, y_min, bounds, plot).x;
        let to_y = |y_cd: f64| to_screen(x_min, y_cd, bounds, plot).y;

        let painter = ui.painter();
        painter.rect_filled(rect, 4.0, PLOT_BG);
        painter.rect_filled(plot, 0.0, egui::Color32::from_gray(18));

        // 目标 CD ± tolerance 带（target=50 / tol=5，来自内核 CSV 注释）。
        let band_top = to_y(TARGET_CD_NM + CD_TOLERANCE_NM);
        let band_bottom = to_y(TARGET_CD_NM - CD_TOLERANCE_NM);
        painter.rect_filled(
            egui::Rect::from_min_max(
                egui::pos2(plot.min.x, band_top),
                egui::pos2(plot.max.x, band_bottom),
            ),
            0.0,
            egui::Color32::from_rgba_unmultiplied(70, 190, 120, 48),
        );

        for &y_tick in &[45.0_f64, 50.0, 55.0, 60.0] {
            if y_tick < y_min || y_tick > y_max {
                continue;
            }
            let y = to_y(y_tick);
            let color = if (y_tick - TARGET_CD_NM).abs() < 1e-9 {
                TARGET_COLOR
            } else {
                GRID_COLOR
            };
            painter.line_segment(
                [egui::pos2(plot.min.x, y), egui::pos2(plot.max.x, y)],
                egui::Stroke::new(1.0_f32, color),
            );
            painter.text(
                egui::pos2(plot.min.x - 6.0, y),
                egui::Align2::RIGHT_CENTER,
                format!("{:.0}", y_tick),
                egui::FontId::proportional(11.0),
                TEXT_COLOR,
            );
        }
        for &focus in &data.defocus_nm {
            let x = to_x(focus);
            painter.line_segment(
                [egui::pos2(x, plot.min.y), egui::pos2(x, plot.max.y)],
                egui::Stroke::new(1.0_f32, GRID_COLOR),
            );
            painter.text(
                egui::pos2(x, plot.max.y + 4.0),
                egui::Align2::CENTER_TOP,
                format!("{:.0}", focus),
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
            egui::pos2(plot.max.x, plot.max.y + 18.0),
            egui::Align2::RIGHT_TOP,
            "defocus (nm)",
            egui::FontId::proportional(11.0),
            TEXT_COLOR,
        );

        // 五条固定剂量曲线：x=离焦，y=CD；采样点画小圆点，便于点击回写。
        for (dose_index, &dose) in data.doses.iter().enumerate() {
            let color = CURVE_COLORS
                .get(dose_index)
                .copied()
                .unwrap_or(egui::Color32::WHITE);
            for focus_index in 0..data.defocus_nm.len().saturating_sub(1) {
                let cd_a = match data.cd_at(dose_index, focus_index) {
                    Some(value) => value,
                    None => continue,
                };
                let cd_b = match data.cd_at(dose_index, focus_index + 1) {
                    Some(value) => value,
                    None => continue,
                };
                painter.line_segment(
                    [
                        egui::pos2(to_x(data.defocus_nm[focus_index]), to_y(cd_a)),
                        egui::pos2(to_x(data.defocus_nm[focus_index + 1]), to_y(cd_b)),
                    ],
                    egui::Stroke::new(2.0_f32, color),
                );
            }
            for focus_index in 0..data.defocus_nm.len() {
                if let Some(cd) = data.cd_at(dose_index, focus_index) {
                    painter.circle_filled(
                        egui::pos2(to_x(data.defocus_nm[focus_index]), to_y(cd)),
                        2.5,
                        color,
                    );
                }
            }
            let legend_step = plot.width() / (data.doses.len() as f32 + 1.0);
            painter.text(
                egui::pos2(
                    plot.min.x + 6.0 + dose_index as f32 * legend_step,
                    plot.min.y + 4.0,
                ),
                egui::Align2::LEFT_TOP,
                format!("{:.0}", dose),
                egui::FontId::proportional(11.0),
                color,
            );
        }

        // best dose/focus 标记：best dose 可能落在网格之间，按剂量维度插值定位。
        let nearest_focus = data
            .defocus_nm
            .iter()
            .enumerate()
            .min_by(|(_, a), (_, b)| {
                (**a - data.best_focus)
                    .abs()
                    .total_cmp(&(**b - data.best_focus).abs())
            });
        if let Some((focus_index, &focus)) = nearest_focus {
            if let Some(cd) = data.cd_at_dose(focus_index, data.best_dose) {
                let pos = egui::pos2(to_x(focus), to_y(cd));
                dashed_line(
                    painter,
                    egui::pos2(pos.x, plot.min.y),
                    egui::pos2(pos.x, plot.max.y),
                    egui::Stroke::new(1.0_f32, BEST_COLOR),
                    5.0,
                    4.0,
                );
                dashed_line(
                    painter,
                    egui::pos2(plot.min.x, pos.y),
                    egui::pos2(plot.max.x, pos.y),
                    egui::Stroke::new(1.0_f32, BEST_COLOR),
                    5.0,
                    4.0,
                );
                painter.circle_filled(pos, 5.0, BEST_COLOR);
                painter.text(
                    pos + egui::vec2(8.0, -8.0),
                    egui::Align2::LEFT_BOTTOM,
                    "best",
                    egui::FontId::proportional(11.0),
                    BEST_COLOR,
                );
            }
        }

        // painter 借用在此结束，之后可安全使用 response / ui。
        if response.clicked() {
            if let Some(pos) = response.interact_pointer_pos() {
                if plot.contains(pos) {
                    let (x_nm, y_cd) = from_screen(pos, bounds, plot);
                    if let Some((dose, focus)) = data.nearest_point(x_nm, y_cd, plot) {
                        on_point(dose, focus);
                    }
                }
            }
        }
        ui.label("图例为固定剂量网格；点击曲线点可把剂量/离焦写回参数面板。");
    }
}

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

    // 与 data/examples/cli_outputs/process_window.json 一致的内嵌片段。
    const SAMPLE_JSON: &str = r##"{"ok":true,"result":{"best_dose":30.57651571,"best_focus":0,"csv":"# PR2-07 Bossung CSV; teaching-scale L0 / non-engineering-grade; fidelity_level=teaching_v0.1\n# target_cd_nm=50; tolerance_nm=+/-5; cd unit=nm; columns=dose, rows=defocus; index=defocus*dose_count+dose\ndefocus_nm,dose_1,dose_2,dose_3,dose_4,dose_5\n-100,54.62140224,56.69336861,58.69506863,60.61344343,62.43049627\n-50,49.49184642,50.75001234,51.88067448,52.77966555,53.66140647\n0,48.04142149,49.0110292,49.80348895,50.54893994,51.25973468\n50,49.49184642,50.75001234,51.88067448,52.77966555,53.66140647\n100,54.62140224,56.69336861,58.69506863,60.61344343,62.43049627","dof_nm":200,"el_percent":40,"fidelity_level":"teaching_v0.1","notes":["teaching-scale / non-engineering-grade","Bossung CSV: fixed teaching grid dose {24,27,30,33,36}, defocus {-100,-50,0,50,100}; non-engineering-grade"],"status":"ok"},"notes":[]}"##;

    fn envelope(csv: &str) -> String {
        serde_json::json!({
            "ok": true,
            "result": {
                "csv": csv,
                "dof_nm": 200.0,
                "el_percent": 40.0,
                "best_dose": 30.57651571,
                "best_focus": 0.0,
                "fidelity_level": "teaching_v0.1"
            }
        })
        .to_string()
    }

    #[test]
    fn parse_real_cli_sample_matches_kernel_numbers() {
        let data = parse_result_json(SAMPLE_JSON).expect("CLI 样例应可解析");
        assert_eq!(data.doses, DOSE_GRID_MJ.to_vec());
        assert_eq!(data.defocus_nm, vec![-100.0, -50.0, 0.0, 50.0, 100.0]);
        assert_eq!(data.dof_nm, 200.0);
        assert_eq!(data.el_percent, 40.0);
        assert!((data.best_dose - 30.5765).abs() < 1e-4);
        assert_eq!(data.best_focus, 0.0);
        assert_eq!(data.fidelity_level, "teaching_v0.1");
        let center = data.cd_at(2, 2).expect("中心采样点存在");
        assert!((center - 49.80348895).abs() < 1e-8);
        assert_eq!(data.cd_nm.len(), 5);
        assert!(data.cd_nm.iter().all(|row| row.len() == 5));
    }

    #[test]
    fn parse_rejects_bad_ok_row_count_and_nan() {
        let bad_ok = SAMPLE_JSON.replace("\"ok\":true", "\"ok\":false");
        assert!(parse_result_json(&bad_ok).is_err());

        let four_rows = "# comment\ndefocus_nm,dose_1,dose_2,dose_3,dose_4,dose_5\n0,48,49,49.8,50.5,51.2\n50,49,50,51,52,53\n100,54,56,58,60,62";
        assert!(parse_result_json(&envelope(four_rows)).is_err());

        let nan_cell = "# comment\ndefocus_nm,dose_1,dose_2,dose_3,dose_4,dose_5\n-100,54,56,58,60,62\n-50,49,50,51,52,53\n0,48,49,NaN,50,51\n50,49,50,51,52,53\n100,54,56,58,60,62";
        assert!(parse_result_json(&envelope(nan_cell)).is_err());

        let wrong_columns = "# comment\ndefocus_nm,dose_1,dose_2\n0,48,49";
        assert!(parse_result_json(&envelope(wrong_columns)).is_err());
    }

    #[test]
    fn nearest_point_maps_inside_plot_and_rejects_outside() {
        let data = parse_result_json(SAMPLE_JSON).expect("CLI 样例应可解析");
        let plot = egui::Rect::from_min_max(egui::pos2(0.0, 0.0), egui::pos2(400.0, 200.0));

        assert_eq!(data.nearest_point(0.0, 49.80348895, plot), Some((30.0, 0.0)));
        assert_eq!(
            data.nearest_point(-100.0, 54.62140224, plot),
            Some((24.0, -100.0))
        );
        assert_eq!(data.nearest_point(-200.0, 50.0, plot), None);
        assert_eq!(data.nearest_point(0.0, 100.0, plot), None);
    }

    /// 真实内核输出探针：确认解析器吃的是 process_window 的真实 JSON，而不是只靠内嵌样例。
    #[test]
    fn real_dll_process_window_matches_parser() {
        let raw = match std::env::var_os("EUV_DLL_PATH") {
            Some(value) if !value.is_empty() => value,
            _ => {
                eprintln!("EUV_DLL_PATH 未设置，跳过 Bossung 真实 DLL 探针");
                return;
            }
        };
        let kernel = match crate::ffi::EuvKernel::load(&std::path::PathBuf::from(raw)) {
            Ok(kernel) => kernel,
            Err(e) => panic!("加载内核失败：{}", e),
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
        let request = format!("{{\"cmd\":\"process_window\",\"config\":{}}}", config);
        let json = match session.exec(&request) {
            Ok(json) => json,
            Err(e) => panic!("process_window 执行失败：{}", e),
        };
        let data = match parse_result_json(&json) {
            Ok(data) => data,
            Err(e) => panic!("真实 process_window 输出无法解析：{}", e),
        };
        assert_eq!(data.dof_nm, 200.0);
        assert_eq!(data.el_percent, 40.0);
        assert_eq!(data.fidelity_level, "teaching_v0.1");
        assert_eq!(data.cd_at(2, 2), Some(49.80348895));
        assert_eq!(data.nearest_point(0.0, 49.80348895, egui::Rect::from_min_max(egui::pos2(0.0, 0.0), egui::pos2(400.0, 200.0))), Some((30.0, 0.0)));
    }
}
