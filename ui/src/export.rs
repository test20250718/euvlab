//! PR3-10: 导出功能。
//!
//! 所有 CSV 数值都取自 UI 当前持有的数据结构，不重新调用内核；
//! 文件名携带配置哈希，便于把导出文件与当时的参数一一对应。
//! 导出只追加到目录，不覆盖用户已有文件。

use eframe::egui;
use std::ffi::OsStr;
use std::fs::{self, File};
use std::path::{Path, PathBuf};

use crate::ffi::FieldSnapshot;
use crate::panels::bossung::BossungData;
use crate::panels::metrics::MetricsData;
use crate::panels::params::ParamsPanel;
use crate::panels::scenarios::SweepResult;
use crate::render::heatmap::rgba_from_field;

const FNV_OFFSET: u64 = 0xcbf2_9ce4_8422_2325;
const FNV_PRIME: u64 = 0x0000_0100_0000_01b3;

/// FNV-1a 64 位：对规范化配置文本的字节逐字节混合。
fn fnv1a(text: &str) -> u64 {
    let mut hash = FNV_OFFSET;
    for byte in text.as_bytes() {
        hash = (hash ^ (*byte as u64)).wrapping_mul(FNV_PRIME);
    }
    hash
}

/// 用参数面板当前配置生成 16 位小写十六进制哈希。
pub fn config_hash(params: &ParamsPanel) -> Result<String, String> {
    let text = params.to_config_json()?;
    Ok(format!("{:016x}", fnv1a(&text)))
}

/// 统一命名：euvlab_<hash>_<stem>.<ext>。
pub fn export_filename(hash: &str, stem: &str, ext: &str) -> String {
    format!("euvlab_{}_{}.{}", hash, stem, ext)
}

/// 目标文件已存在时依次追加 _2、_3 ……，不覆盖已有文件。
pub fn unique_path(dir: &Path, filename: &str) -> PathBuf {
    let first = dir.join(filename);
    if !first.exists() {
        return first;
    }
    let candidate = Path::new(filename);
    let stem = candidate
        .file_stem()
        .and_then(OsStr::to_str)
        .unwrap_or(filename);
    let extension = candidate.extension().and_then(OsStr::to_str);
    for index in 2.. {
        let name = match extension {
            Some(ext) => format!("{}_{}.{}", stem, index, ext),
            None => format!("{}_{}", stem, index),
        };
        let path = dir.join(name);
        if !path.exists() {
            return path;
        }
    }
    first
}

fn ensure_parent(path: &Path) -> Result<(), String> {
    if let Some(parent) = path.parent() {
        if !parent.as_os_str().is_empty() && !parent.exists() {
            fs::create_dir_all(parent).map_err(|e| {
                format!("创建导出目录 {} 失败：{}", parent.display(), e)
            })?;
        }
    }
    Ok(())
}

/// 写文本导出文件；IO 错误带完整路径。
pub fn write_text(path: &Path, text: &str) -> Result<(), String> {
    ensure_parent(path)?;
    fs::write(path, text.as_bytes())
        .map_err(|e| format!("写入导出文件 {} 失败：{}", path.display(), e))
}

/// CSV 数值统一用 17 位小数的科学计数法，保证解析回 f64 与源值逐位一致。
fn csv_number(value: f64) -> String {
    format!("{:.17e}", value)
}

/// 指标卡片四行：CD / NILS / EPE / LER，与 MetricsData 同源。
pub fn metrics_csv(metrics: &MetricsData, fidelity: &str) -> String {
    let rows = [
        ("CD", metrics.cd_nm, "nm"),
        ("NILS", metrics.nils, "无量纲"),
        ("EPE", metrics.epe_nm, "nm"),
        ("LER", metrics.ler_3sigma_nm, "nm"),
    ];
    let mut lines = vec!["metric,value,unit,fidelity_level".to_string()];
    for (metric, value, unit) in rows {
        lines.push(format!(
            "{},{},{},{}",
            metric,
            csv_number(value),
            unit,
            fidelity
        ));
    }
    lines.join("\n") + "\n"
}

/// 扫描 CSV：索引、真实扫描轴位置、CD。轴位置由 from/to/steps 线性还原。
pub fn sweep_csv(sweep: &SweepResult) -> String {
    let mut lines = vec!["index,axis_position,cd_nm".to_string()];
    for (index, &cd) in sweep.cd_nm.iter().enumerate() {
        lines.push(format!(
            "{},{},{}",
            index,
            csv_number(sweep.axis_position(index)),
            csv_number(cd)
        ));
    }
    lines.join("\n") + "\n"
}

/// Bossung CSV：首行注释记录面板显示的 fidelity_level，列数取自 doses。
pub fn bossung_csv(data: &BossungData) -> String {
    let mut lines = vec![format!("# fidelity_level={}", data.fidelity_level)];
    let header = std::iter::once("defocus_nm".to_string())
        .chain((1..=data.doses.len()).map(|index| format!("dose_{}", index)))
        .collect::<Vec<_>>()
        .join(",");
    lines.push(header);
    for (focus_index, &focus) in data.defocus_nm.iter().enumerate() {
        let mut cells = vec![csv_number(focus)];
        for dose_index in 0..data.doses.len() {
            let value = data
                .cd_nm
                .get(focus_index)
                .and_then(|row| row.get(dose_index))
                .copied()
                .unwrap_or(f64::NAN);
            cells.push(csv_number(value));
        }
        lines.push(cells.join(","));
    }
    lines.join("\n") + "\n"
}

/// 使用与界面热图完全相同的 RGBA 生成逻辑写 PNG。
pub fn write_heatmap_png(path: &Path, snapshot: &FieldSnapshot) -> Result<(), String> {
    let (rgba, width, height) = rgba_from_field(snapshot)?;
    ensure_parent(path)?;
    let file = File::create(path)
        .map_err(|e| format!("创建 PNG 文件 {} 失败：{}", path.display(), e))?;
    let mut encoder = png::Encoder::new(file, width as u32, height as u32);
    encoder.set_color(png::ColorType::Rgba);
    encoder.set_depth(png::BitDepth::Eight);
    let mut writer = encoder
        .write_header()
        .map_err(|e| format!("写入 PNG 头 {} 失败：{}", path.display(), e))?;
    writer
        .write_image_data(&rgba)
        .map_err(|e| format!("写入 PNG 像素 {} 失败：{}", path.display(), e))?;
    Ok(())
}

fn export_text(
    dir: &str,
    status: &mut Option<Result<String, String>>,
    params: &ParamsPanel,
    stem: &str,
    ext: &str,
    text: String,
) {
    let hash = match config_hash(params) {
        Ok(hash) => hash,
        Err(error) => {
            *status = Some(Err(error));
            return;
        }
    };
    let path = unique_path(Path::new(dir), &export_filename(&hash, stem, ext));
    *status = Some(write_text(&path, &text).map(|()| format!("已导出：{}", path.display())));
}

fn export_png(
    dir: &str,
    status: &mut Option<Result<String, String>>,
    params: &ParamsPanel,
    snapshot: &FieldSnapshot,
) {
    let hash = match config_hash(params) {
        Ok(hash) => hash,
        Err(error) => {
            *status = Some(Err(error));
            return;
        }
    };
    let path = unique_path(Path::new(dir), &export_filename(&hash, "heatmap", "png"));
    *status = Some(
        write_heatmap_png(&path, snapshot).map(|()| format!("已导出：{}", path.display())),
    );
}

/// 底部导出区 UI。目录默认由 main.rs 传 "exports"；没有数据时显示"尚无数据"。
pub fn ui(
    ui: &mut egui::Ui,
    dir: &mut String,
    status: &mut Option<Result<String, String>>,
    params: &ParamsPanel,
    metrics: Option<&MetricsData>,
    sweep: Option<&SweepResult>,
    bossung: Option<&BossungData>,
    field: Option<&FieldSnapshot>,
) {
    ui.horizontal(|ui| {
        ui.label("导出目录：");
        ui.add(
            egui::TextEdit::singleline(dir)
                .id_source("pr3_10_export_dir")
                .desired_width(240.0),
        );
    });
    ui.horizontal_wrapped(|ui| {
        if ui.button("导出指标 CSV").clicked() {
            match metrics {
                Some(data) => export_text(
                    dir,
                    status,
                    params,
                    "metrics",
                    "csv",
                    metrics_csv(data, &data.fidelity_level),
                ),
                None => *status = Some(Err("尚无数据：请先运行 simulate。".to_string())),
            }
        }
        if ui.button("导出扫描 CSV").clicked() {
            match sweep {
                Some(data) => {
                    export_text(dir, status, params, "sweep", "csv", sweep_csv(data))
                }
                None => *status = Some(Err("尚无数据：请先运行 sweep 场景。".to_string())),
            }
        }
        if ui.button("导出 Bossung CSV").clicked() {
            match bossung {
                Some(data) => {
                    export_text(dir, status, params, "bossung", "csv", bossung_csv(data))
                }
                None => {
                    *status = Some(Err("尚无数据：请先运行 process-window。".to_string()))
                }
            }
        }
        if ui.button("导出热图 PNG").clicked() {
            match field {
                Some(data) => export_png(dir, status, params, data),
                None => *status = Some(Err("尚无数据：请先运行 simulate。".to_string())),
            }
        }
    });
    match status {
        Some(Ok(message)) => {
            ui.colored_label(egui::Color32::from_rgb(40, 150, 70), message);
        }
        Some(Err(message)) => {
            ui.colored_label(egui::Color32::from_rgb(200, 60, 60), message);
        }
        None => {
            ui.label("导出状态：尚未导出。文件名包含当前配置哈希。");
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::{SystemTime, UNIX_EPOCH};

    struct TempDirGuard(PathBuf);

    impl TempDirGuard {
        fn new() -> Self {
            let nanos = SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .unwrap()
                .as_nanos();
            let path = std::env::temp_dir().join(format!(
                "euvlab_pr3_10_{}_{}",
                std::process::id(),
                nanos
            ));
            fs::create_dir_all(&path).expect("创建临时目录失败");
            Self(path)
        }
    }

    impl Drop for TempDirGuard {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.0);
        }
    }

    fn sample_metrics() -> MetricsData {
        MetricsData {
            cd_nm: 49.80348895,
            nils: 8.332517913,
            epe_nm: -0.19651105,
            ler_3sigma_nm: 3.0,
            fidelity_level: "teaching_v0.1".to_string(),
            notes: Vec::new(),
        }
    }

    fn sample_sweep() -> SweepResult {
        SweepResult {
            axis: "dose".to_string(),
            cd_nm: vec![
                48.04142149,
                48.73325615,
                49.28143844,
                49.80348895,
                50.3048023,
                50.78926142,
                51.25973468,
            ],
            steps: 7,
            fidelity_level: "teaching_v0.1".to_string(),
            from: 24.0,
            to: 36.0,
        }
    }

    fn sample_bossung() -> BossungData {
        BossungData {
            doses: vec![24.0, 27.0, 30.0, 33.0, 36.0],
            defocus_nm: vec![-100.0, -50.0, 0.0, 50.0, 100.0],
            cd_nm: vec![
                vec![54.62140224, 56.69336861, 58.69506863, 60.61344343, 62.43049627],
                vec![49.49184642, 50.75001234, 51.88067448, 52.77966555, 53.66140647],
                vec![48.04142149, 49.0110292, 49.80348895, 50.54893994, 51.25973468],
                vec![49.49184642, 50.75001234, 51.88067448, 52.77966555, 53.66140647],
                vec![54.62140224, 56.69336861, 58.69506863, 60.61344343, 62.43049627],
            ],
            dof_nm: 200.0,
            el_percent: 40.0,
            best_dose: 30.57651571,
            best_focus: 0.0,
            fidelity_level: "teaching_v0.1".to_string(),
        }
    }

    #[test]
    fn config_hash_is_stable_and_dose_sensitive() {
        let params = ParamsPanel::default();
        let hash = config_hash(&params).expect("默认参数 hash 应成功");
        assert_eq!(hash.len(), 16);
        assert!(hash.chars().all(|c| c.is_ascii_digit() || ('a'..='f').contains(&c)));
        assert_eq!(hash, config_hash(&params).unwrap());

        let mut changed = params.clone();
        changed.set_value("source.dose", 33.0).expect("剂量可修改");
        assert_ne!(hash, config_hash(&changed).unwrap());
    }

    #[test]
    fn export_filename_contains_hash_and_extension() {
        let name = export_filename("0123456789abcdef", "metrics", "csv");
        assert_eq!(name, "euvlab_0123456789abcdef_metrics.csv");
        assert_eq!(Path::new(&name).extension().and_then(OsStr::to_str), Some("csv"));
        assert!(name.contains("0123456789abcdef"));
    }

    #[test]
    fn unique_path_appends_suffix_without_overwrite() {
        let temp = TempDirGuard::new();
        let first = unique_path(&temp.0, "euvlab_ab_metrics.csv");
        assert_eq!(first.file_name().unwrap(), "euvlab_ab_metrics.csv");
        fs::write(&first, "old").expect("写入首次文件");
        let second = unique_path(&temp.0, "euvlab_ab_metrics.csv");
        assert_eq!(second.file_name().unwrap(), "euvlab_ab_metrics_2.csv");
        fs::write(&second, "old2").expect("写入第二文件");
        let third = unique_path(&temp.0, "euvlab_ab_metrics.csv");
        assert_eq!(third.file_name().unwrap(), "euvlab_ab_metrics_3.csv");
        assert_eq!(fs::read_to_string(&first).unwrap(), "old");
        assert_eq!(fs::read_to_string(&second).unwrap(), "old2");
    }

    #[test]
    fn metrics_csv_matches_source_values_exactly() {
        let data = sample_metrics();
        let text = metrics_csv(&data, &data.fidelity_level);
        let lines: Vec<&str> = text.trim_end().lines().collect();
        assert_eq!(lines[0], "metric,value,unit,fidelity_level");
        assert_eq!(lines.len(), 5);
        let expected = [
            ("CD", data.cd_nm, "nm"),
            ("NILS", data.nils, "无量纲"),
            ("EPE", data.epe_nm, "nm"),
            ("LER", data.ler_3sigma_nm, "nm"),
        ];
        for (line, (metric, value, unit)) in lines[1..].iter().zip(expected.iter()) {
            let cells: Vec<&str> = line.split(',').collect();
            assert_eq!(cells.len(), 4);
            assert_eq!(cells[0], *metric);
            assert_eq!(cells[1].parse::<f64>().unwrap(), *value);
            assert_eq!(cells[2], *unit);
            assert_eq!(cells[3], data.fidelity_level);
            assert!(cells[1].contains('e'), "数值精度应高于界面四位显示");
        }
    }

    #[test]
    fn sweep_csv_restores_real_axis_positions() {
        let data = sample_sweep();
        let text = sweep_csv(&data);
        let lines: Vec<&str> = text.trim_end().lines().collect();
        assert_eq!(lines[0], "index,axis_position,cd_nm");
        assert_eq!(lines.len(), data.cd_nm.len() + 1);
        for (index, line) in lines[1..].iter().enumerate() {
            let cells: Vec<&str> = line.split(',').collect();
            assert_eq!(cells.len(), 3);
            assert_eq!(cells[0].parse::<usize>().unwrap(), index);
            assert_eq!(cells[1].parse::<f64>().unwrap(), data.axis_position(index));
            assert_eq!(cells[2].parse::<f64>().unwrap(), data.cd_nm[index]);
        }
        assert_eq!(lines[1].split(',').nth(1).unwrap().parse::<f64>().unwrap(), 24.0);
        assert_eq!(lines[7].split(',').nth(1).unwrap().parse::<f64>().unwrap(), 36.0);

        let mut focus = data;
        focus.axis = "focus".to_string();
        focus.from = -100.0;
        focus.to = 100.0;
        let focus_text = sweep_csv(&focus);
        let lines: Vec<&str> = focus_text.trim_end().lines().collect();
        assert_eq!(lines[1].split(',').nth(1).unwrap().parse::<f64>().unwrap(), -100.0);
        assert_eq!(lines[7].split(',').nth(1).unwrap().parse::<f64>().unwrap(), 100.0);
    }

    #[test]
    fn bossung_csv_matches_cd_matrix_and_fidelity() {
        let data = sample_bossung();
        let text = bossung_csv(&data);
        let lines: Vec<&str> = text.trim_end().lines().collect();
        assert_eq!(lines[0], "# fidelity_level=teaching_v0.1");
        assert_eq!(
            lines[1],
            "defocus_nm,dose_1,dose_2,dose_3,dose_4,dose_5"
        );
        assert_eq!(lines.len(), data.defocus_nm.len() + 2);
        for (focus_index, line) in lines[2..].iter().enumerate() {
            let cells: Vec<&str> = line.split(',').collect();
            assert_eq!(cells.len(), data.doses.len() + 1);
            assert_eq!(cells[0].parse::<f64>().unwrap(), data.defocus_nm[focus_index]);
            for (dose_index, cell) in cells[1..].iter().enumerate() {
                assert_eq!(
                    cell.parse::<f64>().unwrap(),
                    data.cd_nm[focus_index][dose_index]
                );
            }
        }
    }

    #[test]
    fn write_text_reports_path_on_failure() {
        let temp = TempDirGuard::new();
        let missing_parent = temp.0.join("nested").join("file.csv");
        fs::write(&temp.0.join("blocker"), "x").unwrap();
        let blocker = temp.0.join("blocker");
        assert!(write_text(&blocker.join("child.csv"), "x")
            .unwrap_err()
            .contains(&blocker.display().to_string()));
        assert!(write_text(&missing_parent, "ok").is_ok());
    }

    /// 可选：真实 DLL 跑三种命令后导出并读回；未设置 EUV_DLL_PATH 则跳过。
    #[test]
    fn real_dll_exports_roundtrip_when_env_set() {
        let raw = match std::env::var_os("EUV_DLL_PATH") {
            Some(value) if !value.is_empty() => value,
            _ => {
                eprintln!("EUV_DLL_PATH 未设置，跳过 PR3-10 真实 DLL 导出探针");
                return;
            }
        };
        let kernel = crate::ffi::EuvKernel::load(&PathBuf::from(raw))
            .expect("加载内核 DLL 失败");
        let session = kernel.session().expect("创建会话失败");
        let params = ParamsPanel::default();
        let config: serde_json::Value = serde_json::from_str(
            &params.to_config_json().expect("配置导出失败"),
        )
        .expect("配置 JSON 解析失败");
        let temp = TempDirGuard::new();
        let hash = config_hash(&params).expect("配置哈希失败");
        assert!(hash.len() == 16);

        let json = session
            .exec(&serde_json::json!({ "cmd": "simulate", "config": config }).to_string())
            .expect("simulate 失败");
        let metrics = crate::panels::parse_metrics_json(&json).expect("指标解析失败");
        let path = unique_path(&temp.0, &export_filename(&hash, "metrics", "csv"));
        write_text(&path, &metrics_csv(&metrics, &metrics.fidelity_level)).unwrap();
        let text = fs::read_to_string(&path).unwrap();
        let value = text.lines().nth(1).unwrap().split(',').nth(1).unwrap();
        assert_eq!(value.parse::<f64>().unwrap(), metrics.cd_nm);

        let json = session
            .exec(
                &serde_json::json!({
                    "cmd": "sweep", "config": config,
                    "axis": "dose", "from": 24.0, "to": 36.0, "steps": 7
                })
                .to_string(),
            )
            .expect("sweep 失败");
        let mut sweep = crate::panels::parse_sweep_result_json(&json).expect("扫描解析失败");
        sweep.from = 24.0;
        sweep.to = 36.0;
        let path = unique_path(&temp.0, &export_filename(&hash, "sweep", "csv"));
        write_text(&path, &sweep_csv(&sweep)).unwrap();
        let text = fs::read_to_string(&path).unwrap();
        let cells: Vec<&str> = text.lines().nth(1).unwrap().split(',').collect();
        assert_eq!(cells[1].parse::<f64>().unwrap(), 24.0);
        assert_eq!(cells[2].parse::<f64>().unwrap(), sweep.cd_nm[0]);

        let json = session
            .exec(&serde_json::json!({ "cmd": "process_window", "config": config }).to_string())
            .expect("process_window 失败");
        let bossung = crate::panels::bossung::parse_result_json(&json).expect("Bossung 解析失败");
        let path = unique_path(&temp.0, &export_filename(&hash, "bossung", "csv"));
        write_text(&path, &bossung_csv(&bossung)).unwrap();
        let text = fs::read_to_string(&path).unwrap();
        let cells: Vec<&str> = text.lines().nth(2).unwrap().split(',').collect();
        assert_eq!(cells[0].parse::<f64>().unwrap(), bossung.defocus_nm[0]);
        assert_eq!(cells[1].parse::<f64>().unwrap(), bossung.cd_nm[0][0]);
    }

    #[test]
    fn png_roundtrip_preserves_rgba_pixels() {
        let temp = TempDirGuard::new();
        let snapshot = FieldSnapshot {
            data: vec![0.0, 0.25, 0.5, 1.0],
            width: 2,
            height: 2,
            dx_nm: 1.5625,
            dy_nm: 1.5625,
        };
        let path = temp.0.join("nested").join("heatmap.png");
        write_heatmap_png(&path, &snapshot).expect("PNG 写入失败");

        let file = File::open(&path).expect("PNG 读回失败");
        let decoder = png::Decoder::new(std::io::BufReader::new(file));
        let mut reader = decoder.read_info().expect("PNG 解码失败");
        let mut buffer = vec![0_u8; reader.output_buffer_size().expect("PNG 缓冲区大小未知")];
        let info = reader.next_frame(&mut buffer).expect("PNG 帧读取失败");
        assert_eq!((info.width, info.height), (2, 2));
        assert_eq!(info.color_type, png::ColorType::Rgba);
        assert_eq!(info.bit_depth, png::BitDepth::Eight);
        let (expected, width, height) = rgba_from_field(&snapshot).unwrap();
        assert_eq!((width, height), (2, 2));
        assert_eq!(&buffer[..info.buffer_size()], &expected[..]);
    }
}
