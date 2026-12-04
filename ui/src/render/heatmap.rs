//! PR3-05: aerial 2D 热图渲染。
//!
//! CPU 把 `FieldSnapshot` 转成 RGBA8888，再由 egui 纹理绘制。
//! 色标含义：归一化强度、非绝对剂量、教学级 L0。只用于理解 1D 光栅
//! 在空间上的 aerial 强度分布，不表达工程级真值。

use crate::ffi::FieldSnapshot;
use eframe::egui;

/// 可解释的五段色标：深蓝 -> 青 -> 黄 -> 橙 -> 白。
/// 各通道随位置单调不减，便于从颜色直接读出归一化强度的顺序。
/// 归一化强度、非绝对剂量、教学级 L0。
pub const COLORMAP_STOPS: [(f32, [u8; 3]); 5] = [
    (0.0, [8, 24, 72]),
    (0.25, [16, 136, 168]),
    (0.5, [224, 200, 168]),
    (0.75, [255, 224, 192]),
    (1.0, [255, 255, 255]),
];

/// 校验快照并计算数据 min/max；rgba 与色标标注共用同一对值。
pub fn field_min_max(snapshot: &FieldSnapshot) -> Result<(f32, f32), String> {
    if snapshot.width <= 0 || snapshot.height <= 0 {
        return Err("场快照尺寸无效：width 和 height 必须为正".to_string());
    }
    let width = snapshot.width as usize;
    let height = snapshot.height as usize;
    let expected = width
        .checked_mul(height)
        .ok_or_else(|| "场快照尺寸相乘溢出".to_string())?;
    if snapshot.data.len() != expected {
        return Err(format!(
            "场快照数据长度与尺寸不匹配：期望 {}，实际 {}",
            expected,
            snapshot.data.len()
        ));
    }
    if snapshot.data.iter().any(|value| !value.is_finite()) {
        return Err("场快照包含非有限数据（NaN 或 Inf）".to_string());
    }

    let mut min = f32::INFINITY;
    let mut max = f32::NEG_INFINITY;
    for &value in &snapshot.data {
        if value < min {
            min = value;
        }
        if value > max {
            max = value;
        }
    }
    Ok((min, max))
}

/// 按五段色标线性插值采样；输入会被裁剪到 [0, 1]。
pub fn sample_colormap(t: f32) -> [u8; 3] {
    let t = if t.is_finite() {
        t.clamp(0.0, 1.0)
    } else {
        0.0
    };
    for pair in COLORMAP_STOPS.windows(2) {
        let (start, start_color) = pair[0];
        let (end, end_color) = pair[1];
        if t <= end {
            let fraction = ((t - start) / (end - start)).clamp(0.0, 1.0);
            return [
                lerp_u8(start_color[0], end_color[0], fraction),
                lerp_u8(start_color[1], end_color[1], fraction),
                lerp_u8(start_color[2], end_color[2], fraction),
            ];
        }
    }
    COLORMAP_STOPS[COLORMAP_STOPS.len() - 1].1
}

fn lerp_u8(from: u8, to: u8, fraction: f32) -> u8 {
    let value = from as f32 + (to as f32 - from as f32) * fraction;
    value.round().clamp(0.0, 255.0) as u8
}

/// CPU 生成 RGBA8888；max == min 时全部映射到色标中点。
pub fn rgba_from_field(
    snapshot: &FieldSnapshot,
) -> Result<(Vec<u8>, usize, usize), String> {
    let (min, max) = field_min_max(snapshot)?;
    let width = snapshot.width as usize;
    let height = snapshot.height as usize;
    let min64 = min as f64;
    let span = max as f64 - min64;
    let mut rgba = Vec::with_capacity(snapshot.data.len().saturating_mul(4));

    for &value in &snapshot.data {
        let normalized = if span == 0.0 {
            0.5
        } else {
            ((value as f64 - min64) / span) as f32
        };
        let [r, g, b] = sample_colormap(normalized);
        rgba.extend_from_slice(&[r, g, b, 255]);
    }
    Ok((rgba, width, height))
}

const FNV_OFFSET: u64 = 0xcbf2_9ce4_8422_2325;
const FNV_PRIME: u64 = 0x0000_0100_0000_01b3;

/// 简单 FNV-1a：覆盖尺寸、dx/dy 与 data 位，用于检测快照变化。
pub fn field_key(snapshot: &FieldSnapshot) -> u64 {
    let mut hash = FNV_OFFSET;
    for byte in (snapshot.width as u64).to_le_bytes() {
        hash = fnv_step(hash, byte);
    }
    for byte in (snapshot.height as u64).to_le_bytes() {
        hash = fnv_step(hash, byte);
    }
    for byte in snapshot.dx_nm.to_bits().to_le_bytes() {
        hash = fnv_step(hash, byte);
    }
    for byte in snapshot.dy_nm.to_bits().to_le_bytes() {
        hash = fnv_step(hash, byte);
    }
    for value in &snapshot.data {
        for byte in value.to_bits().to_le_bytes() {
            hash = fnv_step(hash, byte);
        }
    }
    hash
}

fn fnv_step(hash: u64, byte: u8) -> u64 {
    (hash ^ byte as u64).wrapping_mul(FNV_PRIME)
}

/// egui 侧热图视图：只在快照 key 变化时重建纹理。
pub struct HeatmapView {
    texture: Option<egui::TextureHandle>,
    zoom: f32,
    last_key: Option<(usize, usize, u64)>,
}

impl Default for HeatmapView {
    fn default() -> Self {
        Self {
            texture: None,
            zoom: 2.0,
            last_key: None,
        }
    }
}

impl HeatmapView {
    /// 绘制缩放滑块、可滚动热图、色标条与解释文字。
    pub fn ui(
        &mut self,
        ctx: &egui::Context,
        ui: &mut egui::Ui,
        snapshot: Option<&FieldSnapshot>,
    ) {
        ui.add(
            egui::Slider::new(&mut self.zoom, 0.5..=8.0)
                .text("缩放")
                .suffix("x"),
        );
        ui.label("平移：拖动滚动条或使用鼠标滚轮/触控板滚动。");

        let snapshot = match snapshot {
            Some(value) => value,
            None => {
                ui.label("尚无 aerial 场快照，请运行 simulate");
                return;
            }
        };

        let (min, max) = match field_min_max(snapshot) {
            Ok(value) => value,
            Err(err) => {
                ui.colored_label(egui::Color32::RED, format!("场快照无效：{}", err));
                self.texture = None;
                self.last_key = None;
                return;
            }
        };

        let key = field_key(snapshot);
        let width = snapshot.width as usize;
        let height = snapshot.height as usize;
        if self.last_key != Some((width, height, key)) {
            match rgba_from_field(snapshot) {
                Ok((rgba, image_width, image_height)) => {
                    let image = egui::ColorImage::from_rgba_unmultiplied(
                        [image_width, image_height],
                        &rgba,
                    );
                    self.texture = Some(ctx.load_texture(
                        "aerial_heatmap",
                        image,
                        egui::TextureOptions::NEAREST,
                    ));
                    self.last_key = Some((image_width, image_height, key));
                }
                Err(err) => {
                    ui.colored_label(egui::Color32::RED, format!("场快照无效：{}", err));
                    self.texture = None;
                    self.last_key = None;
                    return;
                }
            }
        }

        let texture = match self.texture.as_ref() {
            Some(value) => value,
            None => {
                ui.label("尚无可用的 aerial 热图纹理");
                return;
            }
        };
        let display_size = egui::vec2(width as f32 * self.zoom, height as f32 * self.zoom);
        // egui 0.31 将 scroll_bar(true) 拆成 scroll + scroll_bar_visibility。
        egui::ScrollArea::both()
            .id_salt("aerial_heatmap_scroll")
            .scroll(true)
            .scroll_bar_visibility(
                egui::containers::scroll_area::ScrollBarVisibility::AlwaysVisible,
            )
            .show(ui, |ui| {
                ui.add(
                    egui::Image::from_texture((texture.id(), texture.size_vec2()))
                        .fit_to_exact_size(display_size),
                );
            });

        ui.separator();
        draw_colorbar(ui);
        ui.label(format!(
            "强度范围：min = {:.6}, max = {:.6}",
            min, max
        ));
        ui.label("单位说明：相对强度，无量纲；归一化强度、非绝对剂量、教学级 L0。");
        ui.label("教学级归一化强度，非工程级真值。");
    }
}

fn draw_colorbar(ui: &mut egui::Ui) {
    let available = ui.available_width().max(80.0);
    let bar_width = available.min(360.0);
    let bar_height = 14.0;
    let (_, rect) = ui.allocate_space(egui::vec2(bar_width, bar_height));
    let steps = 32usize;
    let step_width = rect.width() / steps as f32;
    for index in 0..steps {
        let t = (index as f32 + 0.5) / steps as f32;
        let [r, g, b] = sample_colormap(t);
        let segment = egui::Rect::from_min_size(
            egui::pos2(rect.min.x + index as f32 * step_width, rect.min.y),
            egui::vec2(step_width, rect.height()),
        );
        ui.painter()
            .rect_filled(segment, 0.0, egui::Color32::from_rgb(r, g, b));
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn snapshot(data: Vec<f32>, width: i32, height: i32) -> FieldSnapshot {
        FieldSnapshot {
            data,
            width,
            height,
            dx_nm: 1.0,
            dy_nm: 1.0,
        }
    }

    fn rgba_pixel(rgba: &[u8], index: usize) -> [u8; 3] {
        [rgba[index * 4], rgba[index * 4 + 1], rgba[index * 4 + 2]]
    }

    #[test]
    fn rgba_4x1_follows_colormap_stops() {
        let field = snapshot(vec![0.0, 0.25, 0.5, 1.0], 4, 1);
        let (rgba, width, height) = match rgba_from_field(&field) {
            Ok(value) => value,
            Err(err) => panic!("4x1 场转换不应失败：{}", err),
        };
        assert_eq!(width, 4);
        assert_eq!(height, 1);
        assert_eq!(rgba.len(), 16);

        let expected = [
            COLORMAP_STOPS[0].1,
            COLORMAP_STOPS[1].1,
            COLORMAP_STOPS[2].1,
            COLORMAP_STOPS[4].1,
        ];
        for (index, color) in expected.iter().enumerate() {
            assert_eq!(rgba_pixel(&rgba, index), *color);
            assert_eq!(rgba[index * 4 + 3], 255);
        }
        for index in 1..4 {
            let previous = rgba_pixel(&rgba, index - 1);
            let current = rgba_pixel(&rgba, index);
            assert_ne!(previous, current, "相邻像素颜色应不同");
            for channel in 0..3 {
                assert!(
                    previous[channel] <= current[channel],
                    "色标各通道应单调不减：{:?} -> {:?}",
                    previous,
                    current
                );
            }
        }
    }

    #[test]
    fn constant_field_maps_to_midpoint() {
        let field = snapshot(vec![0.5; 4], 4, 1);
        let (rgba, _, _) = match rgba_from_field(&field) {
            Ok(value) => value,
            Err(err) => panic!("常量场不应失败：{}", err),
        };
        let midpoint = sample_colormap(0.5);
        for index in 0..4 {
            assert_eq!(rgba_pixel(&rgba, index), midpoint);
        }
    }

    #[test]
    fn invalid_fields_return_errors() {
        let nan = snapshot(vec![0.0, f32::NAN], 2, 1);
        assert!(rgba_from_field(&nan).is_err());
        let inf = snapshot(vec![0.0, f32::INFINITY], 2, 1);
        assert!(rgba_from_field(&inf).is_err());
        let mismatch = snapshot(vec![0.0, 1.0], 3, 2);
        assert!(rgba_from_field(&mismatch).is_err());
        let zero_size = snapshot(vec![0.0], 0, 1);
        assert!(field_min_max(&zero_size).is_err());
    }

    #[test]
    fn field_min_max_is_shared_with_rgba() {
        let field = snapshot(vec![2.0, -1.0, 0.5, 3.0], 2, 2);
        let (min, max) = match field_min_max(&field) {
            Ok(value) => value,
            Err(err) => panic!("min/max 计算不应失败：{}", err),
        };
        assert_eq!((min, max), (-1.0, 3.0));

        let (rgba, _, _) = match rgba_from_field(&field) {
            Ok(value) => value,
            Err(err) => panic!("场转换不应失败：{}", err),
        };
        assert_eq!(rgba_pixel(&rgba, 1), COLORMAP_STOPS[0].1);
        assert_eq!(rgba_pixel(&rgba, 3), COLORMAP_STOPS[4].1);
    }

    #[test]
    fn fnv_key_is_stable_and_data_sensitive() {
        let left = snapshot(vec![0.0, 0.25, 0.5, 1.0], 4, 1);
        let same = snapshot(vec![0.0, 0.25, 0.5, 1.0], 4, 1);
        let different = snapshot(vec![0.0, 0.25, 0.5, 0.9], 4, 1);
        assert_eq!(field_key(&left), field_key(&same));
        assert_ne!(field_key(&left), field_key(&different));
    }
}
