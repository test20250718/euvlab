//! PR0-08: minimal eframe shell for EUV Lab.
//!
//! The only job of this card is to prove the UI -> kernel link: load the DLL
//! through `ffi::EuvKernel`, show the kernel version in the window, and show a
//! readable in-app error when the DLL is missing. No panels, no rendering and
//! no worker queue are added here (those belong to PR3).
//!
//! Independently written; no code or assets are copied from latticeKernel.

mod ffi;

use eframe::egui;
use ffi::EuvKernel;
use std::path::{Path, PathBuf};

fn main() -> eframe::Result<()> {
    let dll_path = resolve_dll_path();

    // Load at startup and keep the outcome as data for the UI. Any failure is
    // rendered as text; it never panics or aborts the application.
    let kernel_status: Result<String, String> = match EuvKernel::load(&dll_path) {
        Ok(kernel) => match kernel.kernel_version() {
            Ok(version) => Ok(version),
            Err(e) => Err(e),
        },
        Err(e) => Err(e),
    };

    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_title("EUV Lab · PR0-08 内核加载")
            .with_inner_size([720.0, 420.0]),
        ..Default::default()
    };

    eframe::run_native(
        "EUV Lab",
        options,
        Box::new(move |_cc| {
            Ok(Box::new(EuvLabApp {
                dll_path,
                kernel_status,
            }))
        }),
    )
}

struct EuvLabApp {
    dll_path: PathBuf,
    kernel_status: Result<String, String>,
}

impl eframe::App for EuvLabApp {
    fn update(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        egui::CentralPanel::default().show(ctx, |ui| {
            ui.heading("EUV Lab — Rust / eframe 空壳 (PR0-08)");
            ui.separator();

            ui.label(format!("内核 DLL：{}", self.dll_path.display()));
            match &self.kernel_status {
                Ok(version) => {
                    ui.colored_label(
                        egui::Color32::from_rgb(40, 150, 70),
                        format!("内核版本：{}", version),
                    );
                }
                Err(err) => {
                    ui.colored_label(
                        egui::Color32::from_rgb(200, 60, 60),
                        format!("内核加载失败：{}", err),
                    );
                    ui.label("请设置环境变量 EUV_DLL_PATH 指向 euv.dll，或将 DLL 放到上述路径。");
                }
            }

            ui.separator();
            ui.label("本界面仅验证 FFI 链路；参数面板、渲染与物理逻辑将在 PR3+ 实现。");
        });
    }
}

/// DLL lookup order: `EUV_DLL_PATH` > same directory as the executable >
/// `../core/build/euv.dll` relative to the `ui` crate manifest directory.
/// An explicitly set but missing path is returned as-is so the UI reports the
/// exact path the user provided.
fn resolve_dll_path() -> PathBuf {
    if let Some(value) = std::env::var_os("EUV_DLL_PATH") {
        if !value.is_empty() {
            return PathBuf::from(value);
        }
    }

    if let Ok(exe) = std::env::current_exe() {
        if let Some(dir) = exe.parent() {
            let beside_exe = dir.join("euv.dll");
            if beside_exe.is_file() {
                return beside_exe;
            }
        }
    }

    // Manifest dir is `.../ui`; `../core/build/euv.dll` is the C++ build output.
    Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("..")
        .join("core")
        .join("build")
        .join("euv.dll")
}
