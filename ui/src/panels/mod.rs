//! PR3-01: 参数面板、指标卡片与 Bossung 面板的模块入口。
//! PR3-04: 参数面板实现与主要类型在此 re-export。
#![allow(dead_code)]

pub mod params;

#[allow(unused_imports)]
pub use params::{
    tooltip_text, ParamGroup, ParamSpec, ParamsPanel, DEFAULT_EXPORT_PATH,
};
