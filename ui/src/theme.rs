//! PR7-05：设计令牌、egui 样式与三字族注册。
//!
//! 颜色逐项来自 `docs/design/design_tokens.json`；布局常量来自 PR7 规划 §5.1。
//! 本模块只设置视觉样式与字体，不改 egui 的交互行为，也不引入新依赖。

#![allow(dead_code)]

use eframe::egui;
use std::sync::Arc;

// ---------------------------------------------------------------------------
// 颜色令牌（design_tokens.json → egui Color32）
// ---------------------------------------------------------------------------

pub const C_BG: egui::Color32 = egui::Color32::from_rgb(0x0B, 0x0F, 0x14);
pub const C_SURFACE: egui::Color32 = egui::Color32::from_rgb(0x12, 0x18, 0x21);
pub const C_SURFACE_ALT: egui::Color32 = egui::Color32::from_rgb(0x17, 0x20, 0x2B);
pub const C_SURFACE_HOVER: egui::Color32 = egui::Color32::from_rgb(0x1D, 0x28, 0x35);
pub const C_SURFACE_SUNKEN: egui::Color32 = egui::Color32::from_rgb(0x0D, 0x13, 0x1A);
pub const C_BORDER: egui::Color32 = egui::Color32::from_rgb(0x26, 0x32, 0x3F);
pub const C_BORDER_STRONG: egui::Color32 = egui::Color32::from_rgb(0x36, 0x47, 0x59);
pub const C_DIVIDER: egui::Color32 = egui::Color32::from_rgb(0x1C, 0x27, 0x34);
pub const C_TEXT: egui::Color32 = egui::Color32::from_rgb(0xE7, 0xEE, 0xF6);
pub const C_TEXT_SECONDARY: egui::Color32 = egui::Color32::from_rgb(0xA6, 0xB4, 0xC4);
pub const C_TEXT_MUTED: egui::Color32 = egui::Color32::from_rgb(0x7E, 0x8F, 0xA3);
pub const C_TEXT_DISABLED: egui::Color32 = egui::Color32::from_rgb(0x4C, 0x5A, 0x6B);
pub const C_PRIMARY: egui::Color32 = egui::Color32::from_rgb(0x43, 0xC6, 0xE6);
pub const C_PRIMARY_HOVER: egui::Color32 = egui::Color32::from_rgb(0x66, 0xD8, 0xF1);
pub const C_PRIMARY_PRESSED: egui::Color32 = egui::Color32::from_rgb(0x2E, 0xA8, 0xC4);
pub const C_PRIMARY_SOFT: egui::Color32 = egui::Color32::from_rgb(0x0F, 0x2E, 0x3A);
pub const C_ON_PRIMARY: egui::Color32 = egui::Color32::from_rgb(0x04, 0x1B, 0x22);
pub const C_FOCUS: egui::Color32 = egui::Color32::from_rgb(0x6F, 0xD9, 0xF2);
pub const C_SUCCESS: egui::Color32 = egui::Color32::from_rgb(0x5E, 0xD6, 0xA0);
pub const C_WARN: egui::Color32 = egui::Color32::from_rgb(0xF0, 0xB2, 0x4B);
pub const C_DANGER: egui::Color32 = egui::Color32::from_rgb(0xFF, 0x7A, 0x72);
pub const C_INFO: egui::Color32 = egui::Color32::from_rgb(0x7F, 0xB0, 0xFF);

// 光路 / 组件色；beam 为审阅 §3.2 要求补齐的令牌。
pub const C_BEAM: egui::Color32 = egui::Color32::from_rgb(0xA9, 0xCB, 0xE8);
pub const C_RAY_HIT: egui::Color32 = egui::Color32::from_rgb(0x67, 0xDE, 0x93);
pub const C_RAY_ABSORBED: egui::Color32 = egui::Color32::from_rgb(0xF5, 0x7C, 0x7C);
pub const C_RAY_MISSED: egui::Color32 = egui::Color32::from_rgb(0x8A, 0x99, 0xAC);
pub const C_VIZ_SOURCE: egui::Color32 = egui::Color32::from_rgb(0xFF, 0xD7, 0x5E);
pub const C_VIZ_DROPLET: egui::Color32 = egui::Color32::from_rgb(0x86, 0xDD, 0xFF);
pub const C_VIZ_LASER: egui::Color32 = egui::Color32::from_rgb(0xFF, 0x9A, 0x6B);
pub const C_VIZ_MIRROR: egui::Color32 = egui::Color32::from_rgb(0x84, 0xAC, 0xE4);
pub const C_VIZ_MASK: egui::Color32 = egui::Color32::from_rgb(0xC4, 0x9B, 0xFF);
pub const C_VIZ_WAFER: egui::Color32 = egui::Color32::from_rgb(0x9B, 0xD3, 0xB0);
pub const C_VIZ_STAGE: egui::Color32 = egui::Color32::from_rgb(0x93, 0xA2, 0xB5);
pub const C_VIZ_HIT: egui::Color32 = egui::Color32::from_rgb(0xFF, 0xE0, 0x66);
pub const C_GRID: egui::Color32 = egui::Color32::from_rgb(0x1A, 0x25, 0x31);
pub const C_GRID_STRONG: egui::Color32 = egui::Color32::from_rgb(0x24, 0x32, 0x40);
pub const C_AXIS: egui::Color32 = egui::Color32::from_rgb(0x6B, 0x7C, 0x8E);

/// 测试与联调用：把 Color32 还原为设计令牌的 6 位大写 HEX。
pub fn color_hex(color: egui::Color32) -> String {
    format!("#{:02X}{:02X}{:02X}", color.r(), color.g(), color.b())
}

/// 胶囊底色：surface 向 primary 混 5%，不做渐变。
pub fn mix_color(a: egui::Color32, b: egui::Color32, t: f32) -> egui::Color32 {
    let t = t.clamp(0.0, 1.0);
    let channel = |from: u8, to: u8| -> u8 {
        (from as f32 * (1.0 - t) + to as f32 * t).round().clamp(0.0, 255.0) as u8
    };
    egui::Color32::from_rgb(
        channel(a.r(), b.r()),
        channel(a.g(), b.g()),
        channel(a.b(), b.b()),
    )
}

// ---------------------------------------------------------------------------
// 两档布局令牌（规划 §5.1 / 视觉设计 §3.1 / §3.2）
// ---------------------------------------------------------------------------

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct LayoutTokens {
    pub margin: f32,
    pub top_h: f32,
    pub bottom_h: f32,
    pub left_w: f32,
    pub right_w: f32,
    pub gap: f32,
    pub canvas_header_h: f32,
    pub canvas_footer_h: f32,
    pub panel_pad: f32,
    pub row_h: f32,
    pub group_gap: f32,
    pub card_gap: f32,
}

pub const LAYOUT_1920: LayoutTokens = LayoutTokens {
    margin: 12.0,
    top_h: 56.0,
    bottom_h: 56.0,
    left_w: 272.0,
    right_w: 288.0,
    gap: 12.0,
    canvas_header_h: 44.0,
    canvas_footer_h: 64.0,
    panel_pad: 16.0,
    row_h: 50.0,
    group_gap: 18.0,
    card_gap: 8.0,
};

pub const LAYOUT_1366: LayoutTokens = LayoutTokens {
    margin: 10.0,
    top_h: 52.0,
    bottom_h: 52.0,
    left_w: 208.0,
    right_w: 216.0,
    gap: 8.0,
    canvas_header_h: 40.0,
    canvas_footer_h: 64.0,
    panel_pad: 12.0,
    row_h: 42.0,
    group_gap: 10.0,
    card_gap: 8.0,
};

/// 两档断点：低于 1600px 采用 1366 降级档；更窄窗口不在本卡适配承诺内。
pub const fn layout_for_width(width: f32) -> LayoutTokens {
    if width >= 1600.0 {
        LAYOUT_1920
    } else {
        LAYOUT_1366
    }
}

// ---------------------------------------------------------------------------
// 字号 / 圆角 / 描边
// ---------------------------------------------------------------------------

pub const FONT_MICRO: f32 = 10.0; // 仅刻度、单位与拉丁数字
pub const FONT_CAPTION: f32 = 11.0; // 辅助数字、拉丁文本
pub const FONT_BODY: f32 = 12.0; // 正文与中文标签（中文下限）
pub const FONT_TITLE: f32 = 13.0;
pub const FONT_HEADING: f32 = 16.0;
pub const FONT_METRIC: f32 = 22.0;
pub const MIN_CHINESE_FONT: f32 = 12.0;

pub const RADIUS_XS: u8 = 4;
pub const RADIUS_CONTROL: u8 = 6;
pub const RADIUS_CARD: u8 = 8;
pub const RADIUS_PANEL: u8 = 10;
pub const RADIUS_PILL: u8 = 255; // 设计稿 999 表示全圆角，u8 上限

pub const STROKE_BORDER: f32 = 1.0;
pub const STROKE_DIVIDER: f32 = 1.0;
pub const STROKE_CONTROL: f32 = 1.5;
pub const STROKE_RAY: f32 = 1.5;

// ---------------------------------------------------------------------------
// 诚实性红线（不可删改）
// ---------------------------------------------------------------------------

pub const BADGE_2D: &str = "2D 前视图 XZ / 教学单位 du·tu / 教学级 L0 · 非工程级";
pub const CANVAS_FOOTER_LINES: [&str; 3] = [
    "真实光路：驱动激光 → 锡滴 → 收集镜 → IF → 照明（场/光瞳） → 掩模 6° → 投影 6 镜 4× → 晶圆",
    "教学简化：照明以 1 片、投影以 2 片代表；角度与比例为可读性放大，不计算真实倍率。",
    "du 长度抽象单位 · tu 时间抽象单位 · intensity 教学相对值 [0,1]（非功率/反射率）；光学引导非严格物理追迹。",
];
pub const FORBIDDEN_PHRASES: [&str; 6] = [
    "真实机台尺寸",
    "真实功率",
    "工程级精度",
    "可流片",
    "绝对精度",
    "真值",
];

pub fn contains_forbidden_phrase(text: &str) -> bool {
    FORBIDDEN_PHRASES.iter().any(|phrase| text.contains(phrase))
}

// ---------------------------------------------------------------------------
// egui Style / Visuals
// ---------------------------------------------------------------------------

/// 只应用颜色、圆角、描边与字号；不改变交互、滚动或布局行为。
pub fn apply_style(ctx: &egui::Context) {
    let mut style = (*ctx.style()).clone();
    let visuals = &mut style.visuals;
    visuals.dark_mode = true;
    visuals.window_fill = C_BG;
    visuals.panel_fill = C_SURFACE;
    visuals.extreme_bg_color = C_SURFACE_SUNKEN;
    visuals.faint_bg_color = C_SURFACE_ALT;
    visuals.code_bg_color = C_SURFACE_ALT;
    visuals.window_stroke = egui::Stroke::new(STROKE_BORDER, C_BORDER);
    visuals.selection.bg_fill = C_PRIMARY_SOFT;
    visuals.selection.stroke = egui::Stroke::new(STROKE_CONTROL, C_PRIMARY);

    let widgets = &mut visuals.widgets;
    widgets.noninteractive.weak_bg_fill = C_SURFACE;
    widgets.noninteractive.bg_fill = C_SURFACE;
    widgets.noninteractive.bg_stroke = egui::Stroke::new(STROKE_BORDER, C_BORDER);
    widgets.noninteractive.fg_stroke = egui::Stroke::new(STROKE_BORDER, C_TEXT_SECONDARY);
    widgets.inactive.weak_bg_fill = C_SURFACE_ALT;
    widgets.inactive.bg_fill = C_SURFACE_ALT;
    widgets.inactive.bg_stroke = egui::Stroke::new(STROKE_BORDER, C_BORDER_STRONG);
    widgets.inactive.fg_stroke = egui::Stroke::new(STROKE_BORDER, C_TEXT);
    widgets.hovered.weak_bg_fill = C_SURFACE_HOVER;
    widgets.hovered.bg_fill = C_SURFACE_HOVER;
    widgets.hovered.bg_stroke = egui::Stroke::new(STROKE_BORDER, C_PRIMARY);
    widgets.hovered.fg_stroke = egui::Stroke::new(STROKE_BORDER, C_TEXT);
    widgets.active.weak_bg_fill = C_SURFACE_ALT;
    widgets.active.bg_fill = C_PRIMARY_PRESSED;
    widgets.active.bg_stroke = egui::Stroke::new(STROKE_BORDER, C_PRIMARY);
    widgets.active.fg_stroke = egui::Stroke::new(STROKE_BORDER, C_ON_PRIMARY);
    widgets.open.weak_bg_fill = C_SURFACE_ALT;
    widgets.open.bg_fill = C_SURFACE_ALT;
    widgets.open.bg_stroke = egui::Stroke::new(STROKE_BORDER, C_PRIMARY);
    widgets.open.fg_stroke = egui::Stroke::new(STROKE_BORDER, C_TEXT);

    for widget in [
        &mut widgets.noninteractive,
        &mut widgets.inactive,
        &mut widgets.hovered,
        &mut widgets.active,
        &mut widgets.open,
    ] {
        widget.corner_radius = egui::CornerRadius::same(RADIUS_CONTROL);
    }

    let bold = egui::FontId::new(FONT_HEADING, egui::FontFamily::Name(FONT_FAMILY_BOLD.into()));
    let title = egui::FontId::new(FONT_TITLE, egui::FontFamily::Name(FONT_FAMILY_BOLD.into()));
    let metric = egui::FontId::new(FONT_METRIC, egui::FontFamily::Monospace);
    style.text_styles.insert(
        egui::TextStyle::Small,
        egui::FontId::new(FONT_MICRO, egui::FontFamily::Monospace),
    );
    style.text_styles.insert(
        egui::TextStyle::Monospace,
        egui::FontId::new(FONT_CAPTION, egui::FontFamily::Monospace),
    );
    style.text_styles.insert(
        egui::TextStyle::Body,
        egui::FontId::new(FONT_BODY, egui::FontFamily::Proportional),
    );
    style.text_styles.insert(
        egui::TextStyle::Button,
        egui::FontId::new(FONT_BODY, egui::FontFamily::Proportional),
    );
    style.text_styles.insert(egui::TextStyle::Heading, bold);
    style
        .text_styles
        .insert(egui::TextStyle::Name("WorkbenchTitle".into()), title);
    style
        .text_styles
        .insert(egui::TextStyle::Name("WorkbenchMetric".into()), metric);
    ctx.set_style(style);
}

// ---------------------------------------------------------------------------
// 三字族注册
// ---------------------------------------------------------------------------

pub const FONT_KEY_REGULAR: &str = "euvlab_regular";
pub const FONT_KEY_BOLD: &str = "euvlab_bold";
pub const FONT_KEY_MONO: &str = "euvlab_mono";
pub const FONT_FAMILY_BOLD: &str = "EuvBold";

const REGULAR_CANDIDATES: [&str; 4] = [
    "C:/Windows/Fonts/msyh.ttc",
    "C:/Windows/Fonts/Deng.ttf",
    "C:/Windows/Fonts/simhei.ttf",
    "C:/Windows/Fonts/simsun.ttc",
];
const BOLD_CANDIDATES: [&str; 3] = [
    "C:/Windows/Fonts/msyhbd.ttc",
    "C:/Windows/Fonts/simhei.ttf",
    "C:/Windows/Fonts/simsun.ttc",
];
const MONO_CANDIDATES: [&str; 2] = [
    "C:/Windows/Fonts/consola.ttf",
    "C:/Windows/Fonts/CascadiaMono.ttf",
];

fn load_font(candidates: &[&str], index: u32) -> Option<egui::FontData> {
    for path in candidates {
        match std::fs::read(path) {
            Ok(bytes) => {
                let mut data = egui::FontData::from_owned(bytes);
                data.index = index; // TTC 面索引；egui 0.31 支持
                return Some(data);
            }
            Err(_) => continue,
        }
    }
    None
}

/// 在现有中文安装逻辑上扩展为三字族：Regular/Bold 使用真实字体文件，Mono 用 Consolas。
/// 路径缺失时逐项降级到系统候选，再缺失则保留 egui 默认字体并打印提示，不 panic。
pub fn install_fonts(ctx: &egui::Context) {
    let mut fonts = egui::FontDefinitions::default();
    let default_proportional = fonts
        .families
        .get(&egui::FontFamily::Proportional)
        .cloned()
        .unwrap_or_default();
    let default_mono = fonts
        .families
        .get(&egui::FontFamily::Monospace)
        .cloned()
        .unwrap_or_default();

    let regular = load_font(&REGULAR_CANDIDATES, 0);
    let bold = load_font(&BOLD_CANDIDATES, 0);
    let mono = load_font(&MONO_CANDIDATES, 0);

    let mut proportional = default_proportional.clone();
    if let Some(data) = regular {
        fonts.font_data.insert(FONT_KEY_REGULAR.to_owned(), Arc::new(data));
        proportional.insert(0, FONT_KEY_REGULAR.to_owned());
    }
    fonts
        .families
        .insert(egui::FontFamily::Proportional, proportional.clone());

    let mut bold_family = Vec::new();
    if let Some(data) = bold {
        fonts.font_data.insert(FONT_KEY_BOLD.to_owned(), Arc::new(data));
        bold_family.push(FONT_KEY_BOLD.to_owned());
    }
    if fonts.font_data.contains_key(FONT_KEY_REGULAR) {
        bold_family.push(FONT_KEY_REGULAR.to_owned());
    }
    bold_family.extend(proportional);
    fonts
        .families
        .insert(egui::FontFamily::Name(FONT_FAMILY_BOLD.into()), bold_family);

    let mut mono_family = default_mono;
    if let Some(data) = mono {
        fonts.font_data.insert(FONT_KEY_MONO.to_owned(), Arc::new(data));
        mono_family.insert(0, FONT_KEY_MONO.to_owned());
    }
    fonts
        .families
        .insert(egui::FontFamily::Monospace, mono_family);

    if !fonts.font_data.contains_key(FONT_KEY_REGULAR) {
        eprintln!("未找到 msyh.ttc / 等线 / 黑体，界面中文可能显示为方框；三字族已保留 egui 默认降级。");
    }
    if !fonts.font_data.contains_key(FONT_KEY_BOLD) {
        eprintln!("未找到 msyhbd.ttc，粗体已降级为 Regular 字族，不使用合成粗体。");
    }
    if !fonts.font_data.contains_key(FONT_KEY_MONO) {
        eprintln!("未找到 consola.ttf，等宽字体已降级为 egui 默认 Mono。");
    }
    ctx.set_fonts(fonts);
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn token_colors_match_design_json_including_beam() {
        let cases = [
            (C_BG, "#0B0F14"),
            (C_SURFACE, "#121821"),
            (C_SURFACE_ALT, "#17202B"),
            (C_SURFACE_HOVER, "#1D2835"),
            (C_SURFACE_SUNKEN, "#0D131A"),
            (C_BORDER, "#26323F"),
            (C_BORDER_STRONG, "#364759"),
            (C_DIVIDER, "#1C2734"),
            (C_TEXT, "#E7EEF6"),
            (C_TEXT_SECONDARY, "#A6B4C4"),
            (C_TEXT_MUTED, "#7E8FA3"),
            (C_TEXT_DISABLED, "#4C5A6B"),
            (C_PRIMARY, "#43C6E6"),
            (C_PRIMARY_HOVER, "#66D8F1"),
            (C_PRIMARY_PRESSED, "#2EA8C4"),
            (C_PRIMARY_SOFT, "#0F2E3A"),
            (C_ON_PRIMARY, "#041B22"),
            (C_FOCUS, "#6FD9F2"),
            (C_SUCCESS, "#5ED6A0"),
            (C_WARN, "#F0B24B"),
            (C_DANGER, "#FF7A72"),
            (C_INFO, "#7FB0FF"),
            (C_BEAM, "#A9CBE8"),
            (C_RAY_HIT, "#67DE93"),
            (C_RAY_ABSORBED, "#F57C7C"),
            (C_RAY_MISSED, "#8A99AC"),
            (C_VIZ_SOURCE, "#FFD75E"),
            (C_VIZ_DROPLET, "#86DDFF"),
            (C_VIZ_LASER, "#FF9A6B"),
            (C_VIZ_MIRROR, "#84ACE4"),
            (C_VIZ_MASK, "#C49BFF"),
            (C_VIZ_WAFER, "#9BD3B0"),
            (C_VIZ_STAGE, "#93A2B5"),
            (C_VIZ_HIT, "#FFE066"),
            (C_GRID, "#1A2531"),
            (C_GRID_STRONG, "#243240"),
            (C_AXIS, "#6B7C8E"),
        ];
        for (color, expected) in cases {
            assert_eq!(color_hex(color), expected);
        }
    }

    #[test]
    fn layout_tokens_match_frozen_two_tiers() {
        assert_eq!(
            (
                LAYOUT_1920.margin,
                LAYOUT_1920.top_h,
                LAYOUT_1920.left_w,
                LAYOUT_1920.right_w,
                LAYOUT_1920.gap,
                LAYOUT_1920.canvas_header_h
            ),
            (12.0, 56.0, 272.0, 288.0, 12.0, 44.0)
        );
        assert_eq!(
            (
                LAYOUT_1366.margin,
                LAYOUT_1366.top_h,
                LAYOUT_1366.left_w,
                LAYOUT_1366.right_w,
                LAYOUT_1366.gap,
                LAYOUT_1366.canvas_header_h
            ),
            (10.0, 52.0, 208.0, 216.0, 8.0, 40.0)
        );
        assert_eq!(layout_for_width(1920.0), LAYOUT_1920);
        assert_eq!(layout_for_width(1366.0), LAYOUT_1366);
    }

    #[test]
    fn font_sizes_and_chinese_floor_are_valid() {
        assert_eq!(
            [FONT_MICRO, FONT_CAPTION, FONT_BODY, FONT_TITLE, FONT_HEADING, FONT_METRIC],
            [10.0, 11.0, 12.0, 13.0, 16.0, 22.0]
        );
        assert_eq!(MIN_CHINESE_FONT, FONT_BODY);
        assert!(FONT_BODY >= MIN_CHINESE_FONT);
    }

    #[test]
    fn redline_badge_and_footer_are_exact() {
        assert_eq!(BADGE_2D, "2D 前视图 XZ / 教学单位 du·tu / 教学级 L0 · 非工程级");
        assert_eq!(CANVAS_FOOTER_LINES.len(), 3);
        assert!(CANVAS_FOOTER_LINES[0].contains("驱动激光"));
        assert!(CANVAS_FOOTER_LINES[1].contains("不计算真实倍率"));
        assert!(CANVAS_FOOTER_LINES[2].contains("非功率/反射率"));
        for text in std::iter::once(BADGE_2D).chain(CANVAS_FOOTER_LINES.iter().copied()) {
            assert!(!contains_forbidden_phrase(text), "红线文案含禁用词：{}", text);
        }
    }

    #[test]
    fn apply_style_uses_design_tokens() {
        let ctx = egui::Context::default();
        apply_style(&ctx);
        let style = ctx.style();
        assert_eq!(style.visuals.window_fill, C_BG);
        assert_eq!(style.visuals.panel_fill, C_SURFACE);
        assert_eq!(style.visuals.extreme_bg_color, C_SURFACE_SUNKEN);
        assert_eq!(style.visuals.selection.bg_fill, C_PRIMARY_SOFT);
        assert_eq!(style.visuals.selection.stroke.color, C_PRIMARY);
        assert_eq!(style.visuals.widgets.inactive.bg_stroke.color, C_BORDER_STRONG);
        assert_eq!(
            style.visuals.widgets.inactive.corner_radius,
            egui::CornerRadius::same(RADIUS_CONTROL)
        );
    }
}
