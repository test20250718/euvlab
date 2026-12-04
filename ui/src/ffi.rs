//! PR0-08 / PR3-02 FFI wrapper for the frozen C ABI in `core/include/euv/api.h`.
//!
//! 独立实现，只依赖冻结的 `euv_*` C ABI。设计约束：
//!   - 只有 POD 类型跨 ABI；所有 C 字符串/场数据在返回前立即拷贝为 Rust 拥有值。
//!   - 所有符号在 `load` 时 eager resolve；缺失符号返回带 DLL 路径的可读错误。
//!   - FFI 路径不使用会 panic 的解包方法，不保存任何 C 指针。
#![allow(dead_code)]

use libloading::{Library, Symbol};
use std::ffi::{CStr, CString};
use std::fmt;
use std::os::raw::c_char;
use std::path::Path;
use std::ptr;

/// 与 `EuvField` 一一对应的 C 布局，仅供立即拷贝使用。
#[repr(C)]
#[derive(Debug, Clone, Copy)]
struct RawEuvField {
    data: *const f32,
    width: i32,
    height: i32,
    dx_nm: f32,
    dy_nm: f32,
}

/// 冻结 ABI 状态码的 Rust 表达。
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum EuvErrorCode {
    Ok,
    InvalidArg,
    NotImplemented,
    Io,
    Divergence,
    Cancelled,
    Internal,
    Unknown(i32),
}

impl EuvErrorCode {
    /// 将 C 状态码逐项映射；未知码保留原值。
    pub fn from_status(status: i32) -> Self {
        match status {
            0 => Self::Ok,
            -1 => Self::InvalidArg,
            -2 => Self::NotImplemented,
            -3 => Self::Io,
            -4 => Self::Divergence,
            -5 => Self::Cancelled,
            -99 => Self::Internal,
            other => Self::Unknown(other),
        }
    }

    /// 错误路径专用：0 不能作为 `Err` 的 code，遇到时归入 `Unknown(0)`。
    fn for_failure(status: i32) -> Self {
        match Self::from_status(status) {
            Self::Ok => Self::Unknown(status),
            other => other,
        }
    }

    fn fallback_message(&self) -> &'static str {
        match self {
            Self::Ok => "成功",
            Self::InvalidArg => "参数无效",
            Self::NotImplemented => "内核未实现该操作",
            Self::Io => "输入输出错误",
            Self::Divergence => "求解发散",
            Self::Cancelled => "操作已取消",
            Self::Internal => "内核内部错误",
            Self::Unknown(_) => "未知状态码",
        }
    }
}

/// 带明确状态码与即时错误文本的 FFI 错误。
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct EuvError {
    pub code: EuvErrorCode,
    pub message: String,
}

impl fmt::Display for EuvError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{:?}: {}", self.code, self.message)
    }
}

impl std::error::Error for EuvError {}

/// 场快照：数据已在 `euv_field` 返回后立即复制，不依赖内核指针寿命。
#[derive(Debug, Clone, PartialEq)]
pub struct FieldSnapshot {
    pub data: Vec<f32>,
    pub width: i32,
    pub height: i32,
    pub dx_nm: f32,
    pub dy_nm: f32,
}

/// 立即把原始 `EuvField` 拷贝为拥有数据；空指针/非正尺寸返回错误而非 UB。
///
/// # Safety
/// `raw.data` 必须为空或指向至少 `width * height` 个已初始化的 `f32`，
/// 且满足 `slice::from_raw_parts` 的对齐要求。冻结 ABI 在 `euv_field` 成功时保证这一点。
unsafe fn copy_field(raw: RawEuvField) -> Result<FieldSnapshot, EuvError> {
    if raw.data.is_null() {
        return Err(EuvError {
            code: EuvErrorCode::InvalidArg,
            message: "euv_field 返回空数据指针".to_string(),
        });
    }
    if raw.width <= 0 || raw.height <= 0 {
        return Err(EuvError {
            code: EuvErrorCode::InvalidArg,
            message: format!(
                "euv_field 返回非正尺寸：width={}, height={}",
                raw.width, raw.height
            ),
        });
    }
    let width = raw.width as usize;
    let height = raw.height as usize;
    let len = match width.checked_mul(height) {
        Some(v) => v,
        None => {
            return Err(EuvError {
                code: EuvErrorCode::InvalidArg,
                message: "euv_field 尺寸相乘溢出".to_string(),
            })
        }
    };
    let byte_len = match len.checked_mul(std::mem::size_of::<f32>()) {
        Some(v) => v,
        None => {
            return Err(EuvError {
                code: EuvErrorCode::InvalidArg,
                message: "euv_field 数据字节长度溢出".to_string(),
            })
        }
    };
    if byte_len > isize::MAX as usize {
        return Err(EuvError {
            code: EuvErrorCode::InvalidArg,
            message: "euv_field 数据长度超过 isize 上限".to_string(),
        });
    }
    // SAFETY: 调用方承诺 ABI 成功返回的 data 指向足够的连续 f32。
    let data = unsafe { std::slice::from_raw_parts(raw.data, len) }.to_vec();
    Ok(FieldSnapshot {
        data,
        width: raw.width,
        height: raw.height,
        dx_nm: raw.dx_nm,
        dy_nm: raw.dy_nm,
    })
}

/// 把失败状态码与 `euv_last_error` 的即时拷贝组合成 `EuvError`。
/// 内核错误文本为空时给出可读中文兜底。
fn make_error(kernel: &EuvKernel, handle: i32, status: i32, context: &str) -> EuvError {
    let code = EuvErrorCode::for_failure(status);
    let detail = match kernel.last_error(handle) {
        Ok(s) => s,
        Err(_) => String::new(),
    };
    let message = if detail.trim().is_empty() {
        format!(
            "{}：{}（状态码 {}）",
            context,
            code.fallback_message(),
            status
        )
    } else {
        detail
    };
    EuvError { code, message }
}

/// 拥有加载后的 DLL；所有函数指针在 `load` 时解析完毕。
pub struct EuvKernel {
    lib: Library,
    version: extern "C" fn() -> *const c_char,
    create: extern "C" fn() -> i32,
    destroy: extern "C" fn(i32),
    exec: extern "C" fn(i32, *const c_char, *mut *const c_char) -> i32,
    field: extern "C" fn(i32, *const c_char, *mut RawEuvField) -> i32,
    cancel: extern "C" fn(i32) -> i32,
    last_error: extern "C" fn(i32) -> *const c_char,
}

impl EuvKernel {
    /// 加载 DLL 并解析全部七个符号；任何缺失都返回带路径的可读错误。
    pub fn load(path: &Path) -> Result<Self, String> {
        let shown = path.display();
        // SAFETY: 加载任意 DLL 本身是 unsafe；错误转为 String，解析成功前不调用。
        let lib = unsafe { Library::new(path) }
            .map_err(|e| format!("无法加载内核 DLL '{}': {}", shown, e))?;

        macro_rules! resolve {
            ($name:literal, $ty:ty) => {{
                // SAFETY: 函数签名严格对应 core/include/euv/api.h 的冻结 ABI。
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
        let field = resolve!(
            "euv_field",
            extern "C" fn(i32, *const c_char, *mut RawEuvField) -> i32
        );
        let cancel = resolve!("euv_cancel", extern "C" fn(i32) -> i32);
        let last_error = resolve!("euv_last_error", extern "C" fn(i32) -> *const c_char);

        Ok(Self {
            lib,
            version,
            create,
            destroy,
            exec,
            field,
            cancel,
            last_error,
        })
    }

    /// 立即拷贝 `euv_version()` 的 C 字符串。
    pub fn kernel_version(&self) -> Result<String, String> {
        // SAFETY: 冻结 ABI 返回静态 NUL 结尾字符串；立即复制，不保留指针。
        let ptr = (self.version)();
        unsafe { copy_cstr(ptr, "euv_version") }
    }

    /// 保留原有字符串错误接口；生命周期管理请使用 `session()`。
    pub fn create(&self) -> Result<i32, String> {
        let handle = (self.create)();
        if handle < 0 {
            Err(format!("euv_create 返回错误码 {}", handle))
        } else {
            Ok(handle)
        }
    }

    /// `euv_destroy`：释放句柄；RAII 会话会在 Drop 时自动调用。
    pub fn destroy(&self, handle: i32) {
        (self.destroy)(handle);
    }

    /// 保留原有字符串错误接口；会话命令请用 `Session::exec`。
    pub fn exec(&self, handle: i32, json: &str) -> Result<String, String> {
        let request =
            CString::new(json).map_err(|e| format!("命令包含内部 NUL 字节: {}", e))?;
        let mut result_ptr: *const c_char = ptr::null();
        let status = (self.exec)(handle, request.as_ptr(), &mut result_ptr);
        // 立即拷贝；下次 exec 可能使内核侧指针失效。
        // SAFETY: 指针来自冻结 ABI，且此处只读取并复制。
        let result = match unsafe { copy_cstr(result_ptr, "euv_exec result") } {
            Ok(s) => s,
            Err(_) => String::new(),
        };
        if status == 0 {
            Ok(result)
        } else {
            let detail = match self.last_error(handle) {
                Ok(s) => s,
                Err(_) => String::new(),
            };
            Err(format!(
                "euv_exec 返回错误码 {}（handle {}）: {} [result: {}]",
                status, handle, detail, result
            ))
        }
    }

    /// 立即拷贝 `euv_last_error`；不保留 C 指针。
    pub fn last_error(&self, handle: i32) -> Result<String, String> {
        // SAFETY: 冻结 ABI 返回 NUL 结尾字符串或空串，复制后立即丢弃指针。
        let ptr = (self.last_error)(handle);
        unsafe { copy_cstr(ptr, "euv_last_error") }
    }

    /// 底层 `euv_field` 封装：成功后立即拷贝场数据。
    pub fn field(&self, handle: i32, name: &str) -> Result<FieldSnapshot, EuvError> {
        let field_name = CString::new(name).map_err(|_| EuvError {
            code: EuvErrorCode::InvalidArg,
            message: "字段名包含内部 NUL 字节".to_string(),
        })?;
        let mut raw = RawEuvField {
            data: ptr::null(),
            width: 0,
            height: 0,
            dx_nm: 0.0,
            dy_nm: 0.0,
        };
        let status = (self.field)(handle, field_name.as_ptr(), &mut raw);
        if status != 0 {
            return Err(make_error(self, handle, status, "euv_field 失败"));
        }
        // SAFETY: 冻结构约保证成功时 raw.data 指向 width*height 个 f32。
        unsafe { copy_field(raw) }
    }

    /// 底层 `euv_cancel` 封装。
    pub fn cancel(&self, handle: i32) -> Result<(), EuvError> {
        let status = (self.cancel)(handle);
        if status == 0 {
            Ok(())
        } else {
            Err(make_error(self, handle, status, "euv_cancel 失败"))
        }
    }

    /// 创建一个 RAII 会话；`Drop` 时自动 `euv_destroy`。
    pub fn create_session(&self) -> Result<Session<'_>, EuvError> {
        let handle = (self.create)();
        if handle < 0 {
            return Err(make_error(self, handle, handle, "euv_create 失败"));
        }
        Ok(Session {
            kernel: self,
            handle,
            destroyed: false,
        })
    }

    /// `create_session` 的短别名。
    pub fn session(&self) -> Result<Session<'_>, EuvError> {
        self.create_session()
    }
}

/// 会话 RAII：持有内核引用与句柄，Drop 且仅调用一次 `euv_destroy`。
pub struct Session<'k> {
    kernel: &'k EuvKernel,
    handle: i32,
    destroyed: bool,
}

impl<'k> Session<'k> {
    pub fn handle(&self) -> i32 {
        self.handle
    }

    /// 执行命令并立即拷贝结果字符串。
    pub fn exec(&self, json: &str) -> Result<String, EuvError> {
        let request = CString::new(json).map_err(|_| EuvError {
            code: EuvErrorCode::InvalidArg,
            message: "命令包含内部 NUL 字节".to_string(),
        })?;
        let mut result_ptr: *const c_char = ptr::null();
        let status = (self.kernel.exec)(self.handle, request.as_ptr(), &mut result_ptr);
        // 先复制结果，再做其他 FFI 调用，避免指针失效。
        let result = match unsafe { copy_cstr(result_ptr, "euv_exec result") } {
            Ok(s) => s,
            Err(_) => String::new(),
        };
        if status == 0 {
            Ok(result)
        } else {
            Err(make_error(self.kernel, self.handle, status, "euv_exec 失败"))
        }
    }

    /// 按名取场快照；内核指针只在本次调用有效，立即拷贝。
    pub fn field(&self, name: &str) -> Result<FieldSnapshot, EuvError> {
        self.kernel.field(self.handle, name)
    }

    /// 取消当前会话的执行。
    pub fn cancel(&self) -> Result<(), EuvError> {
        self.kernel.cancel(self.handle)
    }

    /// 立即拷贝当前错误文本；无错误或拷贝失败时返回空串。
    pub fn last_error(&self) -> String {
        match self.kernel.last_error(self.handle) {
            Ok(s) => s,
            Err(_) => String::new(),
        }
    }

    /// 显式释放句柄；之后 Drop 不会重复调用 `euv_destroy`。
    pub fn close(mut self) {
        self.destroy_once();
    }

    fn destroy_once(&mut self) {
        if !self.destroyed {
            self.destroyed = true;
            (self.kernel.destroy)(self.handle);
        }
    }
}

impl Drop for Session<'_> {
    fn drop(&mut self) {
        self.destroy_once();
    }
}

/// 复制可能为 null 的 C 字符串；null 变成可读错误而非 UB。
unsafe fn copy_cstr(ptr: *const c_char, what: &str) -> Result<String, String> {
    if ptr.is_null() {
        return Err(format!("{} 返回空指针", what));
    }
    // SAFETY: 调用方保证指针指向 NUL 结尾字符串（冻结 ABI 成立）。
    Ok(unsafe { CStr::from_ptr(ptr) }.to_string_lossy().into_owned())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::path::PathBuf;

    #[test]
    fn copy_field_copies_values_and_metadata() {
        let values = vec![1.0_f32, -2.5, 3.25, 4.0];
        let raw = RawEuvField {
            data: values.as_ptr(),
            width: 2,
            height: 2,
            dx_nm: 0.5,
            dy_nm: -0.25,
        };
        let snapshot = match unsafe { copy_field(raw) } {
            Ok(s) => s,
            Err(e) => panic!("copy_field 不应失败: {}", e),
        };
        assert_eq!(snapshot.data, values);
        assert_eq!(snapshot.width, 2);
        assert_eq!(snapshot.height, 2);
        assert_eq!(snapshot.dx_nm, 0.5);
        assert_eq!(snapshot.dy_nm, -0.25);
    }

    #[test]
    fn copy_field_rejects_null_and_non_positive_size() {
        let values = vec![1.0_f32, 2.0];
        let null_raw = RawEuvField {
            data: ptr::null(),
            width: 1,
            height: 1,
            dx_nm: 1.0,
            dy_nm: 1.0,
        };
        match unsafe { copy_field(null_raw) } {
            Ok(_) => panic!("空指针不应成功"),
            Err(e) => assert_eq!(e.code, EuvErrorCode::InvalidArg),
        }
        let negative_raw = RawEuvField {
            data: values.as_ptr(),
            width: -1,
            height: 1,
            dx_nm: 1.0,
            dy_nm: 1.0,
        };
        match unsafe { copy_field(negative_raw) } {
            Ok(_) => panic!("负尺寸不应成功"),
            Err(e) => assert_eq!(e.code, EuvErrorCode::InvalidArg),
        }
        let zero_height_raw = RawEuvField {
            data: values.as_ptr(),
            width: 2,
            height: 0,
            dx_nm: 1.0,
            dy_nm: 1.0,
        };
        match unsafe { copy_field(zero_height_raw) } {
            Ok(_) => panic!("零尺寸不应成功"),
            Err(e) => assert_eq!(e.code, EuvErrorCode::InvalidArg),
        }
    }

    #[test]
    fn error_code_mapping_table() {
        assert_eq!(EuvErrorCode::from_status(0), EuvErrorCode::Ok);
        assert_eq!(EuvErrorCode::from_status(-1), EuvErrorCode::InvalidArg);
        assert_eq!(EuvErrorCode::from_status(-2), EuvErrorCode::NotImplemented);
        assert_eq!(EuvErrorCode::from_status(-3), EuvErrorCode::Io);
        assert_eq!(EuvErrorCode::from_status(-4), EuvErrorCode::Divergence);
        assert_eq!(EuvErrorCode::from_status(-5), EuvErrorCode::Cancelled);
        assert_eq!(EuvErrorCode::from_status(-99), EuvErrorCode::Internal);
        assert_eq!(EuvErrorCode::from_status(7), EuvErrorCode::Unknown(7));
        // Err 中不允许出现 Ok。
        assert_eq!(EuvErrorCode::for_failure(0), EuvErrorCode::Unknown(0));
        assert_eq!(
            EuvErrorCode::for_failure(-99),
            EuvErrorCode::Internal
        );
    }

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

    #[test]
    fn session_lifecycle_with_real_dll_when_env_set() {
        let raw = match std::env::var_os("EUV_DLL_PATH") {
            Some(v) => v,
            None => {
                eprintln!("EUV_DLL_PATH 未设置，跳过真实 DLL 会话生命周期测试");
                return;
            }
        };
        let path = PathBuf::from(raw);
        let kernel = match EuvKernel::load(&path) {
            Ok(k) => k,
            Err(e) => panic!("加载内核失败: {}", e),
        };
        let session = match kernel.session() {
            Ok(s) => s,
            Err(e) => panic!("创建会话失败: {}", e),
        };
        let handle = session.handle();
        // CLI 在 core/cli/main.cpp 中发送的正是 {"cmd":"version"}。
        match session.exec("{\"cmd\":\"version\"}") {
            Ok(_) => {}
            Err(e) => panic!("version 命令失败: {}", e),
        }
        let field_err = match session.field("__missing__") {
            Ok(_) => panic!("未知字段不应成功"),
            Err(e) => e,
        };
        assert_eq!(field_err.code, EuvErrorCode::NotImplemented);
        drop(session);
        assert!(
            kernel.exec(handle, "{\"cmd\":\"version\"}").is_err(),
            "句柄释放后 exec 应失败"
        );
        assert!(
            kernel.field(handle, "__missing__").is_err(),
            "句柄释放后 field 应失败"
        );
        eprintln!("真实 DLL 会话生命周期测试通过");
    }

    /// 缺失 DLL 必须返回带路径的可读 Err，且无需真实 DLL。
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
