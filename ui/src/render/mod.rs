//! PR3-01 / PR3-05: 热图与轮廓渲染的模块入口。
#![allow(dead_code)]

pub mod heatmap;
pub mod profile;

#[allow(unused_imports)]
pub use heatmap::{
    field_key, field_min_max, rgba_from_field, sample_colormap, HeatmapView, COLORMAP_STOPS,
};

#[allow(unused_imports)]
pub use profile::{cd_from_profile, ProfileView};
