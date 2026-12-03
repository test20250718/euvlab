//! PR0-08 FFI wrapper for the frozen C ABI declared in `core/include/euv/api.h`.
//!
//! This is an independent implementation written from scratch for EUV Lab.
//! No code, data structure, shader or file is copied from latticeKernel; the
//! only contract used here is the frozen `euv_*` C ABI.
//!
//! Design rules (ADR-04 / task card §0):
//!   - Only POD types cross the ABI.
//!   - Every pointer returned by the kernel is copied into an owned Rust value
//!     immediately; no borrowed pointer is ever stored or returned.
//!   - Missing DLL / missing symbols yield readable `Err(String)` values that
//!     include the DLL path. No `unwrap`/`expect` on the FFI path, no panics.

use libloading::{Library, Symbol};
use std::ffi::{CStr, CString};
use std::os::raw::c_char;
use std::path::Path;

/// Owns the loaded DLL. Dropping it unloads the library via `libloading`.
/// All function pointers are resolved eagerly in `load` so a bad DLL fails
/// fast with a clear, path-tagged error rather than crashing later.
pub struct EuvKernel {
    lib: Library,
    version: extern "C" fn() -> *const c_char,
    create: extern "C" fn() -> i32,
    destroy: extern "C" fn(i32),
    exec: extern "C" fn(i32, *const c_char, *mut *const c_char) -> i32,
    last_error: extern "C" fn(i32) -> *const c_char,
}

impl EuvKernel {
    /// Load the DLL at `path` and resolve every symbol needed by this card.
    ///
    /// # Errors
    /// Returns a human-readable message containing `path` when the file is
    /// missing / unloadable, or when any required export is absent.
    pub fn load(path: &Path) -> Result<Self, String> {
        let shown = path.display();
        // SAFETY: loading an arbitrary DLL is inherently unsafe; errors are
        // converted to String, and we never call into it until symbols resolve.
        let lib = unsafe { Library::new(path) }
            .map_err(|e| format!("无法加载内核 DLL '{}': {}", shown, e))?;

        macro_rules! resolve {
            ($name:literal, $ty:ty) => {{
                // SAFETY: symbol type must match the frozen C ABI signature in
                // core/include/euv/api.h. We only call it after a successful get.
                let sym: Symbol<$ty> = unsafe { lib.get::<$ty>($name.as_bytes()) }
                    .map_err(|e| {
                        format!("内核 DLL '{}' 缺少符号 '{}': {}", shown, $name, e)
                    })?;
                *sym
            }};
        }

        let version = resolve!("euv_version", extern "C" fn() -> *const c_char);
        let create = resolve!("euv_create", extern "C" fn() -> i32);
        let destroy = resolve!("euv_destroy", extern "C" fn(i32));
        let exec = resolve!(
            "euv_exec",
            extern "C" fn(i32, *const c_char, *mut *const c_char) -> i32
        );
        let last_error = resolve!("euv_last_error", extern "C" fn(i32) -> *const c_char);

        Ok(Self {
            lib,
            version,
            create,
            destroy,
            exec,
            last_error,
        })
    }

    /// Call `euv_version()` and immediately copy the C string into an owned
    /// `String`. The returned pointer is valid only at the instant of the call.
    pub fn kernel_version(&self) -> Result<String, String> {
        // SAFETY: `euv_version` returns a static NUL-terminated string owned by
        // the DLL (frozen ABI); we copy it at once and never keep the pointer.
        let ptr = (self.version)();
        unsafe { copy_cstr(ptr, "euv_version") }
    }

    /// `euv_create`: returns a non-negative integer session handle.
    ///
    /// This wrapper only maps the raw status into a `Result`, preparing the
    /// RAII session type for PR3. It does not manage the handle lifetime here.
    pub fn create(&self) -> Result<i32, String> {
        let handle = (self.create)();
        if handle < 0 {
            Err(format!("euv_create 返回错误码 {}", handle))
        } else {
            Ok(handle)
        }
    }

    /// `euv_destroy`: releases a session handle. The C ABI returns void.
    pub fn destroy(&self, handle: i32) {
        (self.destroy)(handle);
    }

    /// `euv_exec`: send a JSON command and immediately copy the result string.
    ///
    /// The `const char** result` pointer from the kernel is only valid until
    /// the next `euv_exec`; we copy it into a Rust `String` before returning,
    /// so no borrowed pointer escapes this function.
    pub fn exec(&self, handle: i32, json: &str) -> Result<String, String> {
        let request =
            CString::new(json).map_err(|e| format!("命令包含内部 NUL 字节: {}", e))?;
        let mut result_ptr: *const c_char = std::ptr::null();
        let status = (self.exec)(handle, request.as_ptr(), &mut result_ptr);
        // Copy the result immediately (ADR-04: next exec may invalidate it).
        // SAFETY: pointer comes from the frozen ABI and is copied at once.
        let result = unsafe { copy_cstr(result_ptr, "euv_exec result") }.unwrap_or_default();
        if status == 0 {
            Ok(result)
        } else {
            let detail = self.last_error(handle).unwrap_or_default();
            Err(format!(
                "euv_exec 返回错误码 {}（handle {}）: {} [result: {}]",
                status, handle, detail, result
            ))
        }
    }

    /// `euv_last_error`: immediately copy the current error string.
    pub fn last_error(&self, handle: i32) -> Result<String, String> {
        // SAFETY: frozen ABI returns a pointer to a NUL-terminated string (or
        // an empty string); copied at once, never retained.
        let ptr = (self.last_error)(handle);
        unsafe { copy_cstr(ptr, "euv_last_error") }
    }
}

/// Copy a possibly-null C string into an owned `String` right away.
/// A null pointer becomes a readable `Err` instead of undefined behaviour.
unsafe fn copy_cstr(ptr: *const c_char, what: &str) -> Result<String, String> {
    if ptr.is_null() {
        return Err(format!("{} 返回空指针", what));
    }
    // SAFETY: caller guarantees `ptr` points to a NUL-terminated C string,
    // which holds for the frozen ABI functions invoked above.
    Ok(unsafe { CStr::from_ptr(ptr) }.to_string_lossy().into_owned())
}

/// Smoke test: loads the DLL named by `EUV_DLL_PATH` and asserts a non-empty
/// version string. Skips (returns Ok) when the variable is unset so that the
/// suite is portable. No latticeKernel path is hardcoded anywhere.
#[cfg(test)]
mod tests {
    use super::EuvKernel;
    use std::path::PathBuf;

    #[test]
    fn load_kernel_via_env_and_read_version() {
        let raw = match std::env::var_os("EUV_DLL_PATH") {
            Some(v) => v,
            None => {
                eprintln!("EUV_DLL_PATH 未设置，跳过 FFI 冒烟测试");
                return;
            }
        };
        let path = PathBuf::from(raw);
        let kernel = match EuvKernel::load(&path) {
            Ok(k) => k,
            Err(e) => panic!("加载内核失败: {}", e),
        };
        let version = match kernel.kernel_version() {
            Ok(v) => v,
            Err(e) => panic!("读取内核版本失败: {}", e),
        };
        assert!(!version.is_empty(), "内核版本字符串不应为空");
        eprintln!("FFI 冒烟测试通过，内核版本 = {}", version);
    }

    /// A missing DLL must produce a readable Err containing the path, not a
    /// panic. This exercises the error path without needing a real DLL.
    #[test]
    fn missing_dll_reports_readable_error() {
        let missing = PathBuf::from("__definitely_missing_euv_kernel__.dll");
        let err = match EuvKernel::load(&missing) {
            Ok(_) => panic!("缺失 DLL 不应加载成功"),
            Err(e) => e,
        };
        assert!(err.contains("__definitely_missing_euv_kernel__.dll"));
        assert!(err.contains("无法加载内核 DLL"));
    }
}
