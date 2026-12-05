//! PR3-01: 参数面板、指标卡片与 Bossung 面板的模块入口。
//! PR3-04: 参数面板实现与主要类型在此 re-export。
#![allow(dead_code)]

pub mod bossung;
pub mod device_view;
pub mod fit_compare;
pub mod metrics;
pub mod params;
pub mod scenarios;
pub mod timeline;
pub mod workbench_canvas;

#[allow(unused_imports)]
pub use bossung::{
    parse_result_json, BossungData, BossungView, DOSE_GRID_MJ,
};
#[allow(unused_imports)]
pub use device_view::{
    device_view_request_json, fault_index, parse_device_view_json, DeviceAnimation,
    DeviceComponent, DeviceHit, DeviceMetrics, DeviceRay, DeviceViewAction, DeviceViewControls,
    DeviceViewData, DeviceViewPanel, Pick, Playback, XzPoint, DEVICE_VIEW_NOTICE,
    FAULT_OPTIONS,
};
#[allow(unused_imports)]
pub use fit_compare::{
    parse_fit_compare_json, FitCompareData, FitCompareGroup, FitCompareView,
    FitMeasuredPoint, FitPredictedPoint,
};
#[allow(unused_imports)]
pub use metrics::{
    parse_result_json as parse_metrics_json, source_keys, MetricsData, MetricsView,
    TEACHING_NOTICE,
};
#[allow(unused_imports)]
pub use params::{
    tooltip_text, ParamGroup, ParamSpec, ParamsPanel, DEFAULT_EXPORT_PATH,
};
#[allow(unused_imports)]
pub use scenarios::{
    parse_sweep_result_json, scenario_matches, Scenario, ScenarioPanel, SweepResult, SweepSpec,
};
#[allow(unused_imports)]
pub use timeline::{
    parse_scenario_json, ScenarioData, ScenarioEvent, ScenarioSample, TimelineData,
    TimelineTraceEvent, TimelineView, TIMELINE_NOTICE,
};
