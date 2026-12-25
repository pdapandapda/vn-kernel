//! `yu-host-switch` · Nintendo Switch (Horizon) 宿主 C ABI。
//!
//! 与 iOS 宿主相同，复用 `yu-host-android` 的平台中立会话核心
//! （`start_session_json` / `tick` / `frame_rgba` / `set_input` / ...），
//! 本 crate 只把会话包成 C ABI 给 `tools/switch/runtime` 的 SDL3 + libnx
//! 壳调用。渲染走 `soft` 后端（RGBA 帧由壳上传 SDL 纹理上屏），音频由壳
//! 打开 SDL 音频流后把句柄交给 `yu_host_android::sound::set_output_stream`。
#![deny(unsafe_code)]
#![allow(clippy::result_large_err)]

use std::cell::RefCell;

thread_local! {
    static LAST_ERROR: RefCell<Option<String>> = const { RefCell::new(None) };
    static FRAME: RefCell<Vec<u8>> = const { RefCell::new(Vec::new()) };
}

fn set_error(message: impl Into<String>) {
    let message = message.into();
    log::warn!(target: "yu-switch", "{message}");
    LAST_ERROR.with(|slot| *slot.borrow_mut() = Some(message));
}

fn clear_error() {
    LAST_ERROR.with(|slot| *slot.borrow_mut() = None);
}

pub fn last_error() -> Option<String> {
    LAST_ERROR.with(|slot| slot.borrow().clone())
}

fn init_logging(json: &str) -> Result<(), String> {
    let config = yu_host_android::RunConfig::from_json(json)?;
    yu_host_android::logging::init(if config.quiet {
        log::Level::Warn
    } else {
        log::Level::Info
    });
    if let Some(path) = &config.log_file {
        let resolved = if path.is_absolute() {
            path.clone()
        } else {
            config.data_root.join(path)
        };
        yu_host_android::logging::set_file(
            &resolved,
            yu_host_android::logging::to_log_level(config.log_level),
        )
        .map_err(|error| format!("创建日志文件 {} 失败: {error}", resolved.display()))?;
    }
    Ok(())
}

/// 按 JSON 配置启动会话（键与 Android `nativeInitJson` 相同）。
pub fn init_json(json: &str) -> Result<String, String> {
    if let Err(error) = init_logging(json) {
        set_error(error.clone());
        return Err(error);
    }
    match yu_host_android::start_session_json(json) {
        Ok(summary) => {
            clear_error();
            log::info!(target: "yu-switch", "[boot] {summary}");
            Ok(summary)
        }
        Err(error) => {
            set_error(error.clone());
            Err(error)
        }
    }
}

pub fn tick() -> i32 {
    let code = yu_host_android::tick();
    if code < 0 {
        set_error(format!("tick 返回 {code}"));
    }
    code
}

pub fn frame_rgba() -> Vec<u8> {
    yu_host_android::frame_rgba()
}

pub fn set_input(button: &str, pressed: bool) -> i32 {
    yu_host_android::set_input(button, pressed)
}

pub fn set_cursor(x: i64, y: i64) -> i32 {
    yu_host_android::set_cursor(x, y)
}

pub fn pending_dialogs_json() -> String {
    yu_host_android::pending_dialogs_json()
}

pub fn answer_dialog(id: u64, button: u8, text: Option<&str>) -> Result<(), String> {
    match yu_host_android::answer_dialog(id, button, text) {
        Ok(()) => Ok(()),
        Err(error) => {
            set_error(error.clone());
            Err(error)
        }
    }
}

pub fn shutdown() -> bool {
    yu_host_android::shutdown()
}

// ---------------------------------------------------------------- C ABI

#[allow(unsafe_code)]
mod c_entry {
    use super::*;
    use std::ffi::{c_char, c_void, CStr};
    use std::panic::{catch_unwind, AssertUnwindSafe};

    const PANIC: i32 = -99;

    fn guard(f: impl FnOnce() -> i32) -> i32 {
        catch_unwind(AssertUnwindSafe(f)).unwrap_or(PANIC)
    }

    unsafe fn with_str<T>(ptr: *const c_char, f: impl FnOnce(&str) -> T) -> Result<T, i32> {
        if ptr.is_null() {
            return Err(-1);
        }
        match CStr::from_ptr(ptr).to_str() {
            Ok(text) => Ok(f(text)),
            Err(_) => Err(-2),
        }
    }

    /// 把 UTF-8 文本写进调用方缓冲;返回所需字节数(含结尾 NUL)。
    unsafe fn copy_text(text: &str, out: *mut c_char, cap: usize) -> i32 {
        let bytes = text.as_bytes();
        let need = bytes.len().saturating_add(1);
        if !out.is_null() && cap >= need {
            std::ptr::copy_nonoverlapping(bytes.as_ptr(), out.cast::<u8>(), bytes.len());
            *out.add(bytes.len()) = 0;
        }
        need as i32
    }

    /// `int32_t yu_switch_init_json(const char *json)`
    #[no_mangle]
    pub extern "C" fn yu_switch_init_json(json: *const c_char) -> i32 {
        guard(|| match unsafe { with_str(json, init_json) } {
            Ok(Ok(summary)) => {
                eprintln!("[yu-switch] boot ok: {summary}");
                0
            }
            Ok(Err(error)) => {
                eprintln!("[yu-switch] boot failed: {error}");
                -1
            }
            Err(code) => code,
        })
    }

    /// `int32_t yu_switch_tick(void)`
    #[no_mangle]
    pub extern "C" fn yu_switch_tick() -> i32 {
        guard(tick)
    }

    /// `void yu_switch_frame_size(uint32_t *w, uint32_t *h)`
    #[no_mangle]
    pub extern "C" fn yu_switch_frame_size(w: *mut u32, h: *mut u32) {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            let (fw, fh) = yu_host_android::frame_size();
            unsafe {
                if !w.is_null() {
                    *w = fw;
                }
                if !h.is_null() {
                    *h = fh;
                }
            }
        }));
    }

    /// `const uint8_t *yu_switch_frame_ptr(uint32_t *w, uint32_t *h)`
    ///
    /// 返回最近一帧 RGBA 的只读指针(线程局部缓存,下一次调用前有效)。
    #[no_mangle]
    pub extern "C" fn yu_switch_frame_ptr(w: *mut u32, h: *mut u32) -> *const u8 {
        catch_unwind(AssertUnwindSafe(|| {
            let (fw, fh) = yu_host_android::frame_size();
            unsafe {
                if !w.is_null() {
                    *w = fw;
                }
                if !h.is_null() {
                    *h = fh;
                }
            }
            FRAME.with(|slot| {
                let mut buf = slot.borrow_mut();
                *buf = frame_rgba();
                buf.as_ptr()
            })
        }))
        .unwrap_or(std::ptr::null())
    }

    /// `size_t yu_switch_copy_frame(uint8_t *out, size_t cap)`
    #[no_mangle]
    pub extern "C" fn yu_switch_copy_frame(out: *mut u8, cap: usize) -> usize {
        catch_unwind(AssertUnwindSafe(|| {
            let bytes = frame_rgba();
            let need = bytes.len();
            if !out.is_null() && cap >= need {
                unsafe {
                    std::ptr::copy_nonoverlapping(bytes.as_ptr(), out, need);
                }
            }
            need
        }))
        .unwrap_or(0)
    }

    /// `int32_t yu_switch_set_input(const char *button, uint8_t pressed)`
    #[no_mangle]
    pub extern "C" fn yu_switch_set_input(button: *const c_char, pressed: u8) -> i32 {
        guard(|| match unsafe { with_str(button, |name| set_input(name, pressed != 0)) } {
            Ok(code) => code,
            Err(code) => code,
        })
    }

    /// `int32_t yu_switch_set_cursor(int64_t x, int64_t y)`
    #[no_mangle]
    pub extern "C" fn yu_switch_set_cursor(x: i64, y: i64) -> i32 {
        guard(|| set_cursor(x, y))
    }

    /// `int32_t yu_switch_pending_dialogs(char *out, size_t cap)`
    #[no_mangle]
    pub extern "C" fn yu_switch_pending_dialogs(out: *mut c_char, cap: usize) -> i32 {
        guard(|| {
            let text = pending_dialogs_json();
            unsafe { copy_text(&text, out, cap) }
        })
    }

    /// `int32_t yu_switch_answer_dialog(uint64_t id, uint8_t button, const char *text)`
    #[no_mangle]
    pub extern "C" fn yu_switch_answer_dialog(
        id: u64,
        button: u8,
        text: *const c_char,
    ) -> i32 {
        guard(|| {
            let result = if text.is_null() {
                answer_dialog(id, button, None)
            } else {
                match unsafe { with_str(text, |value| answer_dialog(id, button, Some(value))) } {
                    Ok(result) => result,
                    Err(code) => return code,
                }
            };
            match result {
                Ok(()) => 0,
                Err(_) => -1,
            }
        })
    }

    #[no_mangle]
    pub extern "C" fn yu_switch_request_window_close() -> i32 {
        guard(yu_host_android::request_window_close)
    }

    #[no_mangle]
    pub extern "C" fn yu_switch_suspend() -> i32 {
        guard(yu_host_android::suspend)
    }

    #[no_mangle]
    pub extern "C" fn yu_switch_resume() -> i32 {
        guard(yu_host_android::resume)
    }

    #[no_mangle]
    pub extern "C" fn yu_switch_take_shutdown_request() -> i32 {
        guard(yu_host_android::take_shutdown_request)
    }

    /// `int32_t yu_switch_shutdown(void)`
    #[no_mangle]
    pub extern "C" fn yu_switch_shutdown() -> i32 {
        guard(|| i32::from(shutdown()))
    }

    /// `int32_t yu_switch_status(char *out, size_t cap)`
    #[no_mangle]
    pub extern "C" fn yu_switch_status(out: *mut c_char, cap: usize) -> i32 {
        guard(|| {
            let text = yu_host_android::status_text();
            unsafe { copy_text(&text, out, cap) }
        })
    }

    /// `int32_t yu_switch_last_error(char *out, size_t cap)`
    #[no_mangle]
    pub extern "C" fn yu_switch_last_error(out: *mut c_char, cap: usize) -> i32 {
        guard(|| {
            let text = last_error().unwrap_or_default();
            unsafe { copy_text(&text, out, cap) }
        })
    }

    /// `void yu_switch_set_audio_stream(void *sdl_audio_stream)`
    #[no_mangle]
    pub extern "C" fn yu_switch_set_audio_stream(stream: *mut c_void) {
        #[cfg(target_os = "horizon")]
        yu_host_android::sound::set_output_stream(stream);
        #[cfg(not(target_os = "horizon"))]
        let _ = stream;
    }

    const VERSION: &[u8] = concat!("yu-host-switch ", env!("CARGO_PKG_VERSION"), "\0").as_bytes();

    /// `const char *yu_switch_version(void)`
    #[no_mangle]
    pub extern "C" fn yu_switch_version() -> *const c_char {
        VERSION.as_ptr().cast()
    }
}
