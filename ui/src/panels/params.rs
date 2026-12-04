//! PR3-04: 参数面板。
//!
//! 只负责参数的展示、校验与配置导出；不触碰热图 / 轮廓 / Bossung / 指标卡片，
//! 也不依赖真实 DLL。所有默认值与 `data/examples/config_fullchain.json` 一致，
//! 尤其保留教学可见胶参数 Dill C=0.5 / develop.threshold=0.7 /
//! peb.reaction_rate=0.02，避免退回到会导致 CD=0 的内核裸默认值。

use eframe::egui;
use serde_json::{json, Value};
use std::collections::BTreeMap;
use std::fmt;
use std::fs;
use std::path::Path;

pub const DEFAULT_EXPORT_PATH: &str = "ui_export_config.json";

const SHAPES: [&str; 3] = ["circle", "annulus", "dipole"];
const INTEGER_KEYS: [&str; 2] = ["resist.shot_noise.seed", "metrology.ler.seed"];

/// 单个参数规格。
///
/// PR3-04 五字段要求：`key`（或中文 `label`）、`value`、`unit`、`source`、
/// `fidelity_level` 必须在面板中同时可见；`reference` / `warning` 放入 hover
/// tooltip，避免挤压主表格。
#[derive(Debug, Clone, PartialEq)]
pub struct ParamSpec {
    pub key: String,
    pub label: String,
    pub value: f64,
    pub min: f64,
    pub max: f64,
    pub unit: String,
    pub source: String,
    pub fidelity_level: String,
    pub reference: String,
    pub warning: String,
}

impl ParamSpec {
    #[allow(clippy::too_many_arguments)]
    fn new(
        key: &str,
        label: &str,
        value: f64,
        min: f64,
        max: f64,
        unit: &str,
        source: &str,
        fidelity_level: &str,
        reference: &str,
        warning: &str,
    ) -> Self {
        Self {
            key: key.to_string(),
            label: label.to_string(),
            value,
            min,
            max,
            unit: unit.to_string(),
            source: source.to_string(),
            fidelity_level: fidelity_level.to_string(),
            reference: reference.to_string(),
            warning: warning.to_string(),
        }
    }
}

/// 参数分组：source / mask / optics / resist / metrology。
#[derive(Debug, Clone, PartialEq)]
pub struct ParamGroup {
    pub name: String,
    pub specs: Vec<ParamSpec>,
}

/// tooltip 文本生成函数：即使 reference / warning 为空也给出可读提示。
pub fn tooltip_text(spec: &ParamSpec) -> String {
    format!(
        "参数：{} ({})\n范围：[{}, {}] {}\n来源：{}\n等级：{}\n参考：{}\n警告：{}",
        spec.label,
        spec.key,
        spec.min,
        spec.max,
        spec.unit,
        spec.source,
        spec.fidelity_level,
        if spec.reference.is_empty() {
            "（无）"
        } else {
            &spec.reference
        },
        if spec.warning.is_empty() {
            "（无）"
        } else {
            &spec.warning
        },
    )
}

/// 参数面板状态。所有可变数值都在 `groups` 中，`edit_buffers` 保存尚未提交的
/// 文本，`edit_errors` 保存最后一次非法编辑的中文错误。
#[derive(Debug, Clone, PartialEq)]
pub struct ParamsPanel {
    pub groups: Vec<ParamGroup>,
    pub export_path: String,
    pub export_status: Option<Result<String, String>>,
    edit_buffers: BTreeMap<String, String>,
    edit_errors: BTreeMap<String, String>,
}

impl fmt::Display for ParamsPanel {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "参数面板（{} 组）", self.groups.len())
    }
}

impl Default for ParamsPanel {
    fn default() -> Self {
        let cfg = "config_fullchain.json";
        let teaching = "teaching";
        let visible = "teaching-visible";
        let kernel = "kernel-default";
        let visible_warning =
            "教学可见参数，改动可能使 CD=0；默认值 C=0.5 / threshold=0.7 / reaction_rate=0.02。";

        let groups = vec![
            ParamGroup {
                name: "光源 source".to_string(),
                specs: vec![
                    ParamSpec::new(
                        "source.shape",
                        "光源形状 shape",
                        0.0,
                        0.0,
                        2.0,
                        "枚举",
                        cfg,
                        teaching,
                        "离散选择：0=circle, 1=annulus, 2=dipole；导出为字符串。",
                        "仅接受 circle / annulus / dipole。",
                    ),
                    ParamSpec::new(
                        "source.sigma",
                        "照明 sigma",
                        0.3,
                        0.0,
                        1.0,
                        "归一化",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: source.sigma",
                        "需在 (0, 1] 内才能形成有效照明。",
                    ),
                    ParamSpec::new(
                        "source.dose",
                        "曝光剂量 dose",
                        30.0,
                        0.001,
                        1000.0,
                        "mJ/cm²",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: source.dose",
                        "剂量必须为正；过高或过低都会影响显影阈值 crossing。",
                    ),
                    ParamSpec::new(
                        "source.wavelength",
                        "波长 wavelength",
                        13.5,
                        0.1,
                        100.0,
                        "nm",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: source.wavelength",
                        "EUV 教学默认值为 13.5 nm。",
                    ),
                ],
            },
            ParamGroup {
                name: "掩模 mask".to_string(),
                specs: vec![
                    ParamSpec::new(
                        "mask.pitch",
                        "线条周期 pitch",
                        100.0,
                        1.0,
                        10000.0,
                        "nm",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: mask.pitch",
                        "导出字段名为 pitch；内核也接受 pitch_nm。",
                    ),
                    ParamSpec::new(
                        "mask.cd",
                        "线条宽度 cd",
                        50.0,
                        0.001,
                        10000.0,
                        "nm",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: mask.cd",
                        "建议小于 pitch，否则线条占空比失去意义。",
                    ),
                ],
            },
            ParamGroup {
                name: "光学 optics".to_string(),
                specs: vec![
                    ParamSpec::new(
                        "optics.na",
                        "数值孔径 na",
                        0.33,
                        0.01,
                        1.5,
                        "无量纲",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: optics.na",
                        "教学用 NA=0.33。",
                    ),
                    ParamSpec::new(
                        "optics.defocus",
                        "离焦 defocus",
                        0.0,
                        -500.0,
                        500.0,
                        "nm",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: optics.defocus",
                        "导出字段名为 defocus；内核也接受 defocus_nm。",
                    ),
                ],
            },
            ParamGroup {
                name: "光刻胶 resist".to_string(),
                specs: vec![
                    ParamSpec::new(
                        "resist.dill.a",
                        "Dill A",
                        0.001,
                        0.0,
                        10.0,
                        "1/nm",
                        cfg,
                        kernel,
                        "data/examples/config_fullchain.json: resist.dill.a",
                        "内核裸默认值；允许 0。",
                    ),
                    ParamSpec::new(
                        "resist.dill.b",
                        "Dill B",
                        0.05,
                        0.0,
                        10.0,
                        "cm²/mJ",
                        cfg,
                        kernel,
                        "data/examples/config_fullchain.json: resist.dill.b",
                        "内核裸默认值；允许 0。",
                    ),
                    ParamSpec::new(
                        "resist.dill.c",
                        "Dill C（教学可见）",
                        0.5,
                        0.0001,
                        10.0,
                        "无量纲",
                        cfg,
                        visible,
                        "data/examples/config_fullchain.json: resist.dill.c",
                        visible_warning,
                    ),
                    ParamSpec::new(
                        "resist.dill.thickness_nm",
                        "胶厚 thickness",
                        30.0,
                        0.1,
                        1000.0,
                        "nm",
                        cfg,
                        kernel,
                        "data/examples/config_fullchain.json: resist.dill.thickness_nm",
                        "过薄会导致剩余厚度低于显影阈值。",
                    ),
                    ParamSpec::new(
                        "resist.peb.diffusion_nm",
                        "PEB 扩散长度",
                        5.0,
                        0.0,
                        1000.0,
                        "nm",
                        cfg,
                        kernel,
                        "data/examples/config_fullchain.json: resist.peb.diffusion_nm",
                        "允许 0，表示不扩散。",
                    ),
                    ParamSpec::new(
                        "resist.peb.reaction_rate",
                        "PEB 反应速率（教学可见）",
                        0.02,
                        0.0,
                        10.0,
                        "1/s",
                        cfg,
                        visible,
                        "data/examples/config_fullchain.json: resist.peb.reaction_rate",
                        visible_warning,
                    ),
                    ParamSpec::new(
                        "resist.peb.dt",
                        "PEB 时间步 dt",
                        1.0,
                        0.001,
                        100.0,
                        "s",
                        cfg,
                        kernel,
                        "data/examples/config_fullchain.json: resist.peb.dt",
                        "必须为正。",
                    ),
                    ParamSpec::new(
                        "resist.develop.threshold",
                        "显影阈值 threshold（教学可见）",
                        0.7,
                        0.0001,
                        1.0,
                        "归一化",
                        cfg,
                        visible,
                        "data/examples/config_fullchain.json: resist.develop.threshold",
                        visible_warning,
                    ),
                    ParamSpec::new(
                        "resist.develop.mack_n",
                        "Mack N",
                        4.0,
                        0.1,
                        100.0,
                        "无量纲",
                        cfg,
                        kernel,
                        "data/examples/config_fullchain.json: resist.develop.mack_n",
                        "显影对比度参数。",
                    ),
                    ParamSpec::new(
                        "resist.develop.mack_m",
                        "Mack M",
                        0.0,
                        0.0,
                        10.0,
                        "无量纲",
                        cfg,
                        kernel,
                        "data/examples/config_fullchain.json: resist.develop.mack_m",
                        "内核裸默认值；允许 0。",
                    ),
                    ParamSpec::new(
                        "resist.develop.develop_time",
                        "显影时间",
                        30.0,
                        0.001,
                        10000.0,
                        "s",
                        cfg,
                        kernel,
                        "data/examples/config_fullchain.json: resist.develop.develop_time",
                        "必须为正。",
                    ),
                    ParamSpec::new(
                        "resist.shot_noise.enabled",
                        "随机噪声 enabled",
                        1.0,
                        0.0,
                        1.0,
                        "布尔",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: resist.shot_noise.enabled",
                        "导出为 JSON bool，不使用 0/1 数字。",
                    ),
                    ParamSpec::new(
                        "resist.shot_noise.seed",
                        "随机噪声 seed",
                        12345.0,
                        0.0,
                        i32::MAX as f64,
                        "整数",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: resist.shot_noise.seed",
                        "只允许非负整数，导出为 JSON 整数。",
                    ),
                ],
            },
            ParamGroup {
                name: "量测 metrology".to_string(),
                specs: vec![
                    ParamSpec::new(
                        "metrology.target_cd_nm",
                        "目标 CD",
                        50.0,
                        0.001,
                        10000.0,
                        "nm",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: metrology.target_cd_nm",
                        "同时用于 metrics.target_cd_nm 与 EPE 计算。",
                    ),
                    ParamSpec::new(
                        "metrology.cd.target_nm",
                        "目标 CD（兼容字段）",
                        50.0,
                        0.001,
                        10000.0,
                        "nm",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: metrology.cd.target_nm",
                        "保留嵌套兼容字段，导出 schema 与示例文件一致。",
                    ),
                    ParamSpec::new(
                        "metrology.nils.threshold",
                        "NILS 阈值",
                        0.3,
                        0.0001,
                        0.9999,
                        "归一化",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: metrology.nils.threshold",
                        "内核要求严格位于 (0, 1) 区间。",
                    ),
                    ParamSpec::new(
                        "metrology.ler.seed",
                        "LER seed",
                        12345.0,
                        0.0,
                        i32::MAX as f64,
                        "整数",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: metrology.ler.seed",
                        "只允许非负整数，导出为 JSON 整数。",
                    ),
                    ParamSpec::new(
                        "metrology.ler.amplitude_nm",
                        "LER 幅度",
                        1.0,
                        0.0,
                        1000.0,
                        "nm",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: metrology.ler.amplitude_nm",
                        "教学合成边缘幅度；允许 0。",
                    ),
                    ParamSpec::new(
                        "metrology.ler.edge_sample_nm",
                        "边缘采样间距",
                        2.0,
                        0.001,
                        1000.0,
                        "nm",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: metrology.ler.edge_sample_nm",
                        "决定 LER 测量的采样密度。",
                    ),
                    ParamSpec::new(
                        "metrology.ler.correlation_length_nm",
                        "LER 相关长度",
                        20.0,
                        0.001,
                        10000.0,
                        "nm",
                        cfg,
                        teaching,
                        "data/examples/config_fullchain.json: metrology.ler.correlation_length_nm",
                        "教学合成边缘的相关长度，必须为正。",
                    ),
                ],
            },
        ];

        let edit_buffers = groups
            .iter()
            .flat_map(|group| group.specs.iter())
            .map(|spec| (spec.key.clone(), format_number(spec.value)))
            .collect();

        Self {
            groups,
            export_path: DEFAULT_EXPORT_PATH.to_string(),
            export_status: None,
            edit_buffers,
            edit_errors: BTreeMap::new(),
        }
    }
}

fn format_number(value: f64) -> String {
    format!("{}", value)
}

fn requires_integer(key: &str) -> bool {
    INTEGER_KEYS.contains(&key) || key == "source.shape" || key == "resist.shot_noise.enabled"
}

/// 递归收集 JSON 叶子，键名用点号连接，例如 resist.dill.c。
fn collect_config_entries(value: &Value, prefix: &str, out: &mut Vec<(String, Value)>) {
    match value {
        Value::Object(map) => {
            for (key, child) in map {
                let path = if prefix.is_empty() {
                    key.clone()
                } else {
                    format!("{}.{}", prefix, key)
                };
                collect_config_entries(child, &path, out);
            }
        }
        _ => out.push((prefix.to_string(), value.clone())),
    }
}

impl ParamsPanel {
    pub fn new() -> Self {
        Self::default()
    }

    fn all_specs(&self) -> impl Iterator<Item = &ParamSpec> + '_ {
        self.groups.iter().flat_map(|group| group.specs.iter())
    }

    pub fn spec(&self, key: &str) -> Option<&ParamSpec> {
        self.all_specs().find(|spec| spec.key == key)
    }

    pub fn value(&self, key: &str) -> Result<f64, String> {
        self.spec(key)
            .map(|spec| spec.value)
            .ok_or_else(|| format!("未找到参数：{}", key))
    }

    /// 0=circle, 1=annulus, 2=dipole；始终返回合法枚举值。
    pub fn shape(&self) -> &'static str {
        let index = self.value("source.shape").unwrap_or(0.0).round() as usize;
        SHAPES.get(index).copied().unwrap_or("circle")
    }

    pub fn shot_noise_enabled(&self) -> bool {
        self.value("resist.shot_noise.enabled")
            .unwrap_or(1.0)
            > 0.5
    }

    pub fn set_shape(&mut self, shape: &str) -> Result<(), String> {
        let index = SHAPES
            .iter()
            .position(|candidate| *candidate == shape)
            .ok_or_else(|| {
                format!("未知光源形状：{}，可选 circle / annulus / dipole。", shape)
            })?;
        self.set_value("source.shape", index as f64)
    }

    pub fn set_bool(&mut self, key: &str, enabled: bool) -> Result<(), String> {
        if key != "resist.shot_noise.enabled" {
            return Err(format!("参数 {} 不是布尔开关。", key));
        }
        self.set_value(key, if enabled { 1.0 } else { 0.0 })
    }

    /// 设置数值：先校验有限性与 [min, max]，非法时返回中文错误且不修改原值。
    pub fn set_value(&mut self, key: &str, value: f64) -> Result<(), String> {
        {
            let spec = self
                .groups
                .iter_mut()
                .flat_map(|group| group.specs.iter_mut())
                .find(|spec| spec.key == key)
                .ok_or_else(|| format!("未找到参数：{}", key))?;

            if !value.is_finite() {
                return Err(format!("参数 {} 必须为有限数值。", spec.label));
            }
            if value < spec.min || value > spec.max {
                return Err(format!(
                    "参数 {} 的值 {} 超出范围 [{}, {}]。",
                    spec.label, value, spec.min, spec.max
                ));
            }
            if requires_integer(key) && value.fract() != 0.0 {
                return Err(format!("参数 {} 必须为整数。", spec.label));
            }
            spec.value = value;
        }
        self.edit_buffers
            .insert(key.to_string(), format_number(value));
        self.edit_errors.remove(key);
        Ok(())
    }

    /// 返回当前不合法的参数 key，供调用方高亮或拦截提交。
    pub fn invalid_keys(&self) -> Vec<String> {
        let mut keys = Vec::new();
        for spec in self.all_specs() {
            let bad = !spec.value.is_finite()
                || spec.value < spec.min
                || spec.value > spec.max
                || (requires_integer(&spec.key) && spec.value.fract() != 0.0);
            if bad || self.edit_errors.contains_key(&spec.key) {
                keys.push(spec.key.clone());
            }
        }
        keys
    }

    /// 提交前统一拦截：既检查已提交值，也检查尚未改正的输入框文本。
    pub fn validate(&self) -> Result<(), Vec<String>> {
        let mut errors = Vec::new();
        for spec in self.all_specs() {
            if !spec.value.is_finite() {
                errors.push(format!("参数 {} 不是有限数值。", spec.label));
            } else if spec.value < spec.min || spec.value > spec.max {
                errors.push(format!(
                    "参数 {} 的值 {} 超出范围 [{}, {}]。",
                    spec.label, spec.value, spec.min, spec.max
                ));
            } else if requires_integer(&spec.key) && spec.value.fract() != 0.0 {
                errors.push(format!("参数 {} 必须为整数。", spec.label));
            }
        }
        for (key, message) in &self.edit_errors {
            let label = self
                .spec(key)
                .map(|spec| spec.label.clone())
                .unwrap_or_else(|| key.clone());
            errors.push(format!("参数 {} 输入非法：{}", label, message));
        }
        if errors.is_empty() {
            Ok(())
        } else {
            Err(errors)
        }
    }

    fn config_value(&self) -> Result<Value, String> {
        let num = |key: &str| -> Result<f64, String> { self.value(key) };
        let int = |key: &str| -> Result<i64, String> { Ok(num(key)?.round() as i64) };

        Ok(json!({
            "mode": "teaching",
            "source": {
                "shape": self.shape(),
                "sigma": num("source.sigma")?,
                "dose": num("source.dose")?,
                "wavelength": num("source.wavelength")?,
            },
            "mask": {
                "type": "1d_line_space",
                "pitch": num("mask.pitch")?,
                "cd": num("mask.cd")?,
            },
            "optics": {
                "na": num("optics.na")?,
                "defocus": num("optics.defocus")?,
            },
            "resist": {
                "dill": {
                    "a": num("resist.dill.a")?,
                    "b": num("resist.dill.b")?,
                    "c": num("resist.dill.c")?,
                    "thickness_nm": num("resist.dill.thickness_nm")?,
                },
                "peb": {
                    "diffusion_nm": num("resist.peb.diffusion_nm")?,
                    "reaction_rate": num("resist.peb.reaction_rate")?,
                    "dt": num("resist.peb.dt")?,
                },
                "develop": {
                    "threshold": num("resist.develop.threshold")?,
                    "mack_n": num("resist.develop.mack_n")?,
                    "mack_m": num("resist.develop.mack_m")?,
                    "develop_time": num("resist.develop.develop_time")?,
                },
                "shot_noise": {
                    "enabled": self.shot_noise_enabled(),
                    "seed": int("resist.shot_noise.seed")?,
                },
            },
            "metrology": {
                "target_cd_nm": num("metrology.target_cd_nm")?,
                "cd": {
                    "target_nm": num("metrology.cd.target_nm")?,
                },
                "nils": {
                    "threshold": num("metrology.nils.threshold")?,
                },
                "ler": {
                    "seed": int("metrology.ler.seed")?,
                    "amplitude_nm": num("metrology.ler.amplitude_nm")?,
                    "edge_sample_nm": num("metrology.ler.edge_sample_nm")?,
                    "correlation_length_nm": num("metrology.ler.correlation_length_nm")?,
                },
            },
        }))
    }

    /// 导出与 `config_fullchain.json` 同 schema 的 JSON；非法参数直接拒绝。
    pub fn to_config_json(&self) -> Result<String, String> {
        self.validate()
            .map_err(|errors| format!("参数校验失败：{}", errors.join("；")))?;
        serde_json::to_string_pretty(&self.config_value()?)
            .map_err(|e| format!("配置序列化失败：{}", e))
    }

    /// 生成内核 exec 可直接接收的 simulate 请求。
    pub fn simulate_request_json(&self) -> Result<String, String> {
        self.validate()
            .map_err(|errors| format!("参数校验失败：{}", errors.join("；")))?;
        let request = json!({
            "cmd": "simulate",
            "config": self.config_value()?,
        });
        serde_json::to_string(&request).map_err(|e| format!("请求序列化失败：{}", e))
    }

    /// PR3-09：把场景 config 的 key 映射到已有参数。数值走 set_value，
    /// source.shape 走 set_shape，resist.shot_noise.enabled 走 set_bool；
    /// 导入或最终校验失败时回滚到导入前的参数状态。
    pub fn import_config_json(&mut self, text: &str) -> Result<(), String> {
        let document: Value =
            serde_json::from_str(text).map_err(|e| format!("场景配置不是合法 JSON：{}", e))?;
        if !document.is_object() {
            return Err("场景配置的根节点必须是对象。".to_string());
        }

        let backup = self.clone();
        let result = (|| -> Result<(), String> {
            let mut entries = Vec::new();
            collect_config_entries(&document, "", &mut entries);
            for (key, value) in entries {
                match key.as_str() {
                    "source.shape" => {
                        let shape = value.as_str().ok_or_else(|| {
                            "source.shape 必须是 circle / annulus / dipole 字符串。".to_string()
                        })?;
                        self.set_shape(shape)?;
                    }
                    "resist.shot_noise.enabled" => {
                        let enabled = value.as_bool().ok_or_else(|| {
                            "resist.shot_noise.enabled 必须是布尔值。".to_string()
                        })?;
                        self.set_bool(&key, enabled)?;
                    }
                    "mode" | "mask.type" => {
                        if value.as_str().is_none() {
                            return Err(format!("配置项 {} 必须是字符串。", key));
                        }
                    }
                    _ => {
                        if self.spec(&key).is_none() {
                            return Err(format!("场景配置包含未知参数：{}。", key));
                        }
                        let number = value
                            .as_f64()
                            .ok_or_else(|| format!("配置项 {} 必须是数值。", key))?;
                        self.set_value(&key, number)?;
                    }
                }
            }
            Ok(())
        })();

        if let Err(error) = result {
            *self = backup;
            return Err(format!("场景参数导入失败：{}", error));
        }
        if let Err(errors) = self.validate() {
            *self = backup;
            return Err(format!("场景参数校验失败：{}", errors.join("；")));
        }
        Ok(())
    }

    /// 写配置文件；IO 错误给出包含路径的中文说明。
    pub fn save_config_json(&self, path: &Path) -> Result<(), String> {
        let text = self.to_config_json()?;
        fs::write(path, text.as_bytes())
            .map_err(|e| format!("写入配置文件 {} 失败：{}", path.display(), e))
    }

    /// 面板 UI：每个参数显示 key/label、value、unit、source、fidelity_level 五字段，
    /// reference/warning 通过 tooltip 展示。
    pub fn ui(&mut self, ui: &mut egui::Ui) {
        ui.label("五字段：参数 / 值 / 单位 / 来源 / 等级；悬停查看参考与警告。");
        egui::Grid::new("params_panel_grid")
            .num_columns(6)
            .striped(true)
            .show(ui, |ui| {
                ui.strong("参数");
                ui.strong("值");
                ui.strong("单位");
                ui.strong("来源");
                ui.strong("等级");
                ui.strong("说明");
                ui.end_row();

                for group_index in 0..self.groups.len() {
                    let name = self.groups[group_index].name.clone();
                    let specs = self.groups[group_index].specs.clone();
                    ui.strong(format!("【{}】", name));
                    for _ in 0..5 {
                        ui.label("");
                    }
                    ui.end_row();
                    for spec in &specs {
                        self.ui_spec_row(ui, spec);
                    }
                }
            });

        ui.separator();
        ui.horizontal(|ui| {
            ui.label("导出路径：");
            ui.add(
                egui::TextEdit::singleline(&mut self.export_path)
                    .id_source("params_export_path")
                    .desired_width(240.0),
            );
            if ui.button("导出 JSON").clicked() {
                match self.validate() {
                    Err(errors) => {
                        self.export_status = Some(Err(format!(
                            "参数校验失败，未导出：{}",
                            errors.join("；")
                        )));
                    }
                    Ok(()) => {
                        let path = Path::new(&self.export_path);
                        self.export_status = match self.save_config_json(path) {
                            Ok(()) => Some(Ok(format!("已导出：{}", path.display()))),
                            Err(e) => Some(Err(e)),
                        };
                    }
                }
            }
        });
        match &self.export_status {
            Some(Ok(message)) => {
                ui.colored_label(egui::Color32::from_rgb(40, 150, 70), message);
            }
            Some(Err(message)) => {
                ui.colored_label(egui::Color32::from_rgb(200, 60, 60), message);
            }
            None => {
                ui.label("导出状态：尚未导出。");
            }
        }
    }

    fn ui_spec_row(&mut self, ui: &mut egui::Ui, spec: &ParamSpec) {
        let tooltip = tooltip_text(spec);
        ui.label(&spec.label).on_hover_text(tooltip.clone());

        match spec.key.as_str() {
            "source.shape" => {
                let current = self.shape().to_string();
                let mut chosen = None;
                egui::ComboBox::from_id_salt(spec.key.as_str())
                    .selected_text(current.clone())
                    .width(110.0)
                    .show_ui(ui, |ui| {
                        for shape in SHAPES {
                            if ui.selectable_label(current == shape, shape).clicked() {
                                chosen = Some(shape);
                            }
                        }
                    });
                if let Some(shape) = chosen {
                    if let Err(e) = self.set_shape(shape) {
                        self.edit_errors.insert(spec.key.clone(), e);
                    }
                }
                ui.label(&spec.unit);
                ui.label(&spec.source);
                ui.label(&spec.fidelity_level);
                ui.label("离散选择");
            }
            "resist.shot_noise.enabled" => {
                let mut enabled = self.shot_noise_enabled();
                if ui.checkbox(&mut enabled, "").changed() {
                    if let Err(e) = self.set_bool(&spec.key, enabled) {
                        self.edit_errors.insert(spec.key.clone(), e);
                    }
                }
                ui.label(&spec.unit);
                ui.label(&spec.source);
                ui.label(&spec.fidelity_level);
                ui.label("导出为 bool");
            }
            _ => {
                ui.vertical(|ui| {
                    let mut candidate = None;
                    {
                        let buffer = self
                            .edit_buffers
                            .entry(spec.key.clone())
                            .or_insert_with(|| format_number(spec.value));
                        let response = ui.add(
                            egui::TextEdit::singleline(buffer)
                                .id_source(spec.key.as_str())
                                .desired_width(90.0),
                        );
                        if response.changed() {
                            candidate = Some(buffer.clone());
                        }
                    }
                    if let Some(text) = candidate {
                        match text.trim().parse::<f64>() {
                            Ok(value) => {
                                if let Err(e) = self.set_value(&spec.key, value) {
                                    self.edit_errors.insert(spec.key.clone(), e);
                                }
                            }
                            Err(_) => {
                                self.edit_errors.insert(
                                    spec.key.clone(),
                                    format!("参数 {} 不是有效数字。", spec.label),
                                );
                            }
                        }
                    }
                    if let Some(error) = self.edit_errors.get(&spec.key) {
                        ui.colored_label(egui::Color32::from_rgb(200, 60, 60), error);
                    } else {
                        ui.label(&spec.key);
                    }
                });
                ui.label(&spec.unit);
                ui.label(&spec.source);
                ui.label(&spec.fidelity_level);
                ui.label("悬停看参考");
            }
        }
        ui.end_row();
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::Value;
    use std::path::PathBuf;
    use std::time::{SystemTime, UNIX_EPOCH};

    fn close(actual: f64, expected: f64) {
        assert!(
            (actual - expected).abs() < 1e-12,
            "期望 {}，实际 {}",
            expected,
            actual
        );
    }

    fn as_f64(value: &Value) -> f64 {
        value.as_f64().expect("应为 JSON 数字")
    }

    struct TempFileGuard(PathBuf);

    impl Drop for TempFileGuard {
        fn drop(&mut self) {
            let _ = fs::remove_file(&self.0);
        }
    }

    #[test]
    fn default_export_matches_fullchain_example() {
        let panel = ParamsPanel::new();
        let text = panel.to_config_json().expect("默认参数应可导出");
        let cfg: Value = serde_json::from_str(&text).expect("导出应为合法 JSON");

        assert_eq!(cfg["mode"].as_str(), Some("teaching"));
        assert_eq!(cfg["source"]["shape"].as_str(), Some("circle"));
        assert_eq!(as_f64(&cfg["source"]["sigma"]), 0.3);
        assert_eq!(as_f64(&cfg["source"]["dose"]), 30.0);
        assert_eq!(as_f64(&cfg["source"]["wavelength"]), 13.5);
        assert_eq!(cfg["mask"]["type"].as_str(), Some("1d_line_space"));
        assert_eq!(as_f64(&cfg["mask"]["pitch"]), 100.0);
        assert_eq!(as_f64(&cfg["mask"]["cd"]), 50.0);
        assert_eq!(as_f64(&cfg["optics"]["na"]), 0.33);
        assert_eq!(as_f64(&cfg["optics"]["defocus"]), 0.0);
        assert_eq!(as_f64(&cfg["resist"]["dill"]["a"]), 0.001);
        assert_eq!(as_f64(&cfg["resist"]["dill"]["b"]), 0.05);
        close(as_f64(&cfg["resist"]["dill"]["c"]), 0.5);
        assert_eq!(as_f64(&cfg["resist"]["dill"]["thickness_nm"]), 30.0);
        assert_eq!(as_f64(&cfg["resist"]["peb"]["diffusion_nm"]), 5.0);
        close(as_f64(&cfg["resist"]["peb"]["reaction_rate"]), 0.02);
        assert_eq!(as_f64(&cfg["resist"]["peb"]["dt"]), 1.0);
        close(as_f64(&cfg["resist"]["develop"]["threshold"]), 0.7);
        assert_eq!(as_f64(&cfg["resist"]["develop"]["mack_n"]), 4.0);
        assert_eq!(as_f64(&cfg["resist"]["develop"]["mack_m"]), 0.0);
        assert_eq!(as_f64(&cfg["resist"]["develop"]["develop_time"]), 30.0);
        assert_eq!(
            cfg["resist"]["shot_noise"]["enabled"].as_bool(),
            Some(true)
        );
        assert_eq!(cfg["resist"]["shot_noise"]["seed"].as_i64(), Some(12345));
        assert!(cfg["resist"]["shot_noise"]["seed"].is_i64());
        assert_eq!(as_f64(&cfg["metrology"]["target_cd_nm"]), 50.0);
        assert_eq!(as_f64(&cfg["metrology"]["cd"]["target_nm"]), 50.0);
        assert_eq!(as_f64(&cfg["metrology"]["nils"]["threshold"]), 0.3);
        assert_eq!(cfg["metrology"]["ler"]["seed"].as_i64(), Some(12345));
        assert_eq!(as_f64(&cfg["metrology"]["ler"]["amplitude_nm"]), 1.0);
        assert_eq!(as_f64(&cfg["metrology"]["ler"]["edge_sample_nm"]), 2.0);
        assert_eq!(
            as_f64(&cfg["metrology"]["ler"]["correlation_length_nm"]),
            20.0
        );
    }

    #[test]
    fn every_spec_has_five_fields_and_tooltip_text() {
        let panel = ParamsPanel::new();
        let mut count = 0usize;
        for group in &panel.groups {
            for spec in &group.specs {
                count += 1;
                assert!(!spec.key.is_empty());
                assert!(!spec.label.is_empty());
                assert!(!spec.unit.is_empty());
                assert!(!spec.source.is_empty());
                assert!(!spec.fidelity_level.is_empty());
                let tip = tooltip_text(spec);
                assert!(tip.contains("参数："));
                assert!(tip.contains("参考："));
                assert!(tip.contains("警告："));
            }
        }
        assert!(count >= 20, "参数数量不足：{}", count);
        let keys: Vec<&str> = panel
            .all_specs()
            .map(|spec| spec.key.as_str())
            .collect();
        let mut unique = keys.clone();
        unique.sort_unstable();
        unique.dedup();
        assert_eq!(keys.len(), unique.len(), "参数 key 必须唯一");
    }

    #[test]
    fn set_value_rejects_invalid_without_mutating() {
        let mut panel = ParamsPanel::new();
        let before = panel.value("source.dose").unwrap();
        assert!(panel.set_value("source.dose", f64::NAN).is_err());
        assert_eq!(panel.value("source.dose").unwrap(), before);
        assert!(panel.set_value("source.dose", f64::INFINITY).is_err());
        assert_eq!(panel.value("source.dose").unwrap(), before);
        assert!(panel.set_value("source.dose", f64::NEG_INFINITY).is_err());
        assert_eq!(panel.value("source.dose").unwrap(), before);
        assert!(panel.set_value("source.dose", 1.0e9).is_err());
        assert_eq!(panel.value("source.dose").unwrap(), before);
        assert!(panel.set_value("resist.shot_noise.seed", 1.5).is_err());
        assert_eq!(panel.value("resist.shot_noise.seed").unwrap(), 12345.0);
        assert!(panel.set_value("missing.key", 1.0).is_err());

        assert!(panel.set_value("source.dose", 33.5).is_ok());
        assert_eq!(panel.value("source.dose").unwrap(), 33.5);
        assert!(panel.validate().is_ok());
        assert!(panel.invalid_keys().is_empty());
    }

    #[test]
    fn json_shape_and_request_are_well_formed() {
        let panel = ParamsPanel::new();
        let config: Value =
            serde_json::from_str(&panel.to_config_json().unwrap()).expect("配置对象");
        assert!(config.is_object());
        assert!(config["source"].is_object());
        assert!(config["mask"].is_object());
        assert!(config["optics"].is_object());
        assert!(config["resist"].is_object());
        assert!(config["resist"]["dill"].is_object());
        assert!(config["resist"]["peb"].is_object());
        assert!(config["resist"]["develop"].is_object());
        assert!(config["resist"]["shot_noise"].is_object());
        assert!(config["metrology"].is_object());
        assert!(config["metrology"]["cd"].is_object());
        assert!(config["metrology"]["nils"].is_object());
        assert!(config["metrology"]["ler"].is_object());

        let request: Value = serde_json::from_str(&panel.simulate_request_json().unwrap())
            .expect("simulate 请求");
        assert_eq!(request["cmd"].as_str(), Some("simulate"));
        assert!(request["config"].is_object());
        assert_eq!(request["config"]["source"]["shape"].as_str(), Some("circle"));
    }

    #[test]
    fn save_config_json_roundtrip_in_temp_dir() {
        let panel = ParamsPanel::new();
        let nanos = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .unwrap()
            .as_nanos();
        let path = std::env::temp_dir().join(format!(
            "euvlab_pr3_04_{}_{}.json",
            std::process::id(),
            nanos
        ));
        let guard = TempFileGuard(path.clone());

        panel.save_config_json(&guard.0).expect("应能写入临时文件");
        let written = fs::read_to_string(&guard.0).expect("应能读回临时文件");
        assert_eq!(written, panel.to_config_json().unwrap());
        let parsed: Value = serde_json::from_str(&written).expect("读回应为合法 JSON");
        assert_eq!(parsed["mode"].as_str(), Some("teaching"));
        assert_eq!(parsed["resist"]["develop"]["threshold"].as_f64(), Some(0.7));
    }
}
