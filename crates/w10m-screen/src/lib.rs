//! Shows the kernel's picture in the app's window: prefers a triple-buffered `AHardwareBuffer` +
//! `EGLImageKHR` + NEON non-temporal BGRA->RGBX upload path on hardware GPUs (avoiding per-frame
//! Adreno `glTexSubImage2D` staging allocations and page-fault churn), falls back to OpenGL ES 3.0
//! banded `glTexSubImage2D` + shader swizzle on software/VM GPUs or when AHB/EGLImage is unavailable,
//! and finally falls back to CPU NEON `ANativeWindow_lock` copying when EGL/GLES is unavailable.

/// Maximum rows per `glTexSubImage2D` band.
///
/// The Android 16 silidroid test VM's GPU has a bug where large single texture uploads are read
/// 12,288 bytes (3 pages) too early, shifting pixels 192 px right and 2 rows down
/// (see `docs/research/05-app-packaging.md`). Allocating storage with `NULL` and uploading in
/// 128-row bands avoids the shift for both full-frame and large partial updates.
pub const UPLOAD_BAND_ROWS: i32 = 128;

/// Splits the vertical row range `[top, bottom)` into `(y, rows)` bands of at most `max_rows`.
pub fn upload_bands(top: i32, bottom: i32, max_rows: i32) -> impl Iterator<Item = (i32, i32)> {
    let step = max_rows.max(1);
    let mut y = top;
    std::iter::from_fn(move || {
        if y >= bottom {
            return None;
        }
        let rows = (bottom - y).min(step);
        let cur = y;
        y += rows;
        Some((cur, rows))
    })
}

/// Returns `true` when `GL_RENDERER` identifies a software or virtualized GPU where we must stay on
/// the 128-row banded `glTexSubImage2D` path instead of `AHardwareBuffer` + `EGLImageKHR`.
/// "apple" is the silidroid test VM: "ANGLE (Apple, Vulkan 1.4.323 (Apple M4 ...". Its AHardwareBuffers give the right
/// picture, but drawing from one takes 4 ms however small the change is.
pub fn renderer_uses_banded_upload(renderer: &str) -> bool {
    let r = renderer.to_ascii_lowercase();
    ["swiftshader", "llvmpipe", "lavapipe", "virgl", "silidroid", "subzero", "goldfish", "ranchu", "emulator", "apple"]
        .iter()
        .any(|needle| r.contains(needle))
}

/// Blue, green, red, nothing: the kernel's order. The window has red first.
///
/// # Safety
/// Both are `n` pixels of 4 bytes, `from` in memory that somebody else may be writing to.
#[cfg(target_arch = "aarch64")]
pub unsafe fn copy_row(mut from: *const u8, mut to: *mut u8, n: usize) {
    use std::arch::aarch64::*;
    let order = vld1q_u8([2u8, 1, 0, 255, 6, 5, 4, 255, 10, 9, 8, 255, 14, 13, 12, 255].as_ptr());
    let opaque = vreinterpretq_u8_u32(vdupq_n_u32(0xFF000000));
    for _ in 0..n / 16 {
        let p = vld1q_u8_x4(from);
        let q = uint8x16x4_t(
            vorrq_u8(vqtbl1q_u8(p.0, order), opaque),
            vorrq_u8(vqtbl1q_u8(p.1, order), opaque),
            vorrq_u8(vqtbl1q_u8(p.2, order), opaque),
            vorrq_u8(vqtbl1q_u8(p.3, order), opaque),
        );
        vst1q_u8_x4(to, q);
        from = from.add(64);
        to = to.add(64);
    }
    for i in 0..n % 16 {
        let p = (from as *const u32).add(i).read_unaligned();
        (to as *mut u32).add(i).write_unaligned(p >> 16 & 0xFF | p & 0xFF00 | (p & 0xFF) << 16 | 0xFF000000);
    }
}

/// Same BGRA->RGBX conversion as `copy_row`, using non-temporal `stnp` stores when `to` is
/// 16-byte aligned to avoid polluting L1/L2 caches on full-frame `AHardwareBuffer` uploads.
///
/// # Safety
/// Both are `n` pixels of 4 bytes, `from` in memory that somebody else may be writing to.
#[cfg(target_arch = "aarch64")]
pub unsafe fn copy_row_nt(mut from: *const u8, mut to: *mut u8, n: usize) {
    if (to as usize & 15) != 0 {
        copy_row(from, to, n);
        return;
    }
    use std::arch::aarch64::*;
    let order = vld1q_u8([2u8, 1, 0, 255, 6, 5, 4, 255, 10, 9, 8, 255, 14, 13, 12, 255].as_ptr());
    let opaque = vreinterpretq_u8_u32(vdupq_n_u32(0xFF000000));
    for _ in 0..n / 16 {
        let p = vld1q_u8_x4(from);
        let q0 = vorrq_u8(vqtbl1q_u8(p.0, order), opaque);
        let q1 = vorrq_u8(vqtbl1q_u8(p.1, order), opaque);
        let q2 = vorrq_u8(vqtbl1q_u8(p.2, order), opaque);
        let q3 = vorrq_u8(vqtbl1q_u8(p.3, order), opaque);
        core::arch::asm!(
            "stnp {q0:q}, {q1:q}, [{dst}]",
            "stnp {q2:q}, {q3:q}, [{dst}, #32]",
            q0 = in(vreg) q0,
            q1 = in(vreg) q1,
            q2 = in(vreg) q2,
            q3 = in(vreg) q3,
            dst = in(reg) to,
            options(nostack, preserves_flags),
        );
        from = from.add(64);
        to = to.add(64);
    }
    for i in 0..n % 16 {
        let p = (from as *const u32).add(i).read_unaligned();
        (to as *mut u32).add(i).write_unaligned(p >> 16 & 0xFF | p & 0xFF00 | (p & 0xFF) << 16 | 0xFF000000);
    }
}

#[cfg(target_os = "android")]
mod android {
    use super::{copy_row, copy_row_nt, renderer_uses_banded_upload, upload_bands, UPLOAD_BAND_ROWS};
    use std::ffi::{c_char, c_void, CStr};
    use std::ptr;

    #[repr(C)]
    struct Buffer {
        width: i32,
        height: i32,
        /// In pixels.
        stride: i32,
        format: i32,
        bits: *mut c_void,
        reserved: [u32; 6],
    }
    #[repr(C)]
    #[derive(Clone, Copy)]
    struct Rect {
        left: i32,
        top: i32,
        right: i32,
        bottom: i32,
    }
    #[repr(C)]
    #[derive(Default)]
    struct AHardwareBufferDesc {
        width: u32,
        height: u32,
        layers: u32,
        format: u32,
        usage: u64,
        stride: u32,
        rfu0: u32,
        rfu1: u64,
    }
    type AHardwareBuffer = c_void;

    const AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM: u32 = 2;
    const AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY: u64 = 2 << 4;
    const AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE: u64 = 1 << 8;

    type Env = *mut *const [*const c_void; 233];
    /// Its number in JNI's table of functions, which never changes.
    const GET_DIRECT_BUFFER_ADDRESS: usize = 230;

    #[link(name = "android")]
    extern "C" {
        fn ANativeWindow_fromSurface(env: Env, surface: *mut c_void) -> *mut c_void;
        fn ANativeWindow_release(window: *mut c_void);
        fn ANativeWindow_setBuffersGeometry(window: *mut c_void, width: i32, height: i32, format: i32) -> i32;
        fn ANativeWindow_lock(window: *mut c_void, out: *mut Buffer, dirty: *mut Rect) -> i32;
        fn ANativeWindow_unlockAndPost(window: *mut c_void) -> i32;
        fn AHardwareBuffer_allocate(desc: *const AHardwareBufferDesc, out_buffer: *mut *mut AHardwareBuffer) -> i32;
        fn AHardwareBuffer_describe(buffer: *const AHardwareBuffer, out_desc: *mut AHardwareBufferDesc);
        fn AHardwareBuffer_lock(buffer: *mut AHardwareBuffer, usage: u64, fence: i32, rect: *const Rect, out_addr: *mut *mut c_void) -> i32;
        fn AHardwareBuffer_unlock(buffer: *mut AHardwareBuffer, fence: *mut i32) -> i32;
        fn AHardwareBuffer_release(buffer: *mut AHardwareBuffer);
    }

    extern "C" {
        fn close(fd: i32) -> i32;
    }

    type EGLDisplay = *mut c_void;
    type EGLConfig = *mut c_void;
    type EGLSurface = *mut c_void;
    type EGLContext = *mut c_void;
    type EGLClientBuffer = *mut c_void;
    type EGLImageKHR = *mut c_void;
    type EGLSyncKHR = *mut c_void;
    type EGLBoolean = u32;
    type EGLint = i32;

    const EGL_DEFAULT_DISPLAY: *mut c_void = ptr::null_mut();
    const EGL_NO_DISPLAY: EGLDisplay = ptr::null_mut();
    const EGL_NO_SURFACE: EGLSurface = ptr::null_mut();
    const EGL_NO_CONTEXT: EGLContext = ptr::null_mut();
    const EGL_NO_IMAGE_KHR: EGLImageKHR = ptr::null_mut();
    const EGL_NO_SYNC_KHR: EGLSyncKHR = ptr::null_mut();
    const EGL_FALSE: EGLBoolean = 0;
    const EGL_TRUE: EGLint = 1;
    const EGL_RED_SIZE: EGLint = 0x3024;
    const EGL_GREEN_SIZE: EGLint = 0x3023;
    const EGL_BLUE_SIZE: EGLint = 0x3022;
    const EGL_SURFACE_TYPE: EGLint = 0x3033;
    const EGL_WINDOW_BIT: EGLint = 0x0004;
    const EGL_RENDERABLE_TYPE: EGLint = 0x3040;
    const EGL_OPENGL_ES3_BIT: EGLint = 0x0040;
    const EGL_NONE: EGLint = 0x3038;
    const EGL_CONTEXT_CLIENT_VERSION: EGLint = 0x3098;
    const EGL_WIDTH: EGLint = 0x3057;
    const EGL_HEIGHT: EGLint = 0x3056;
    const EGL_IMAGE_PRESERVED_KHR: EGLint = 0x30D2;
    const EGL_NATIVE_BUFFER_ANDROID: u32 = 0x3140;
    const EGL_SYNC_NATIVE_FENCE_ANDROID: u32 = 0x3144;

    type EglGetNativeClientBufferFn = unsafe extern "C" fn(*const AHardwareBuffer) -> EGLClientBuffer;
    type EglCreateImageKhrFn = unsafe extern "C" fn(EGLDisplay, EGLContext, u32, EGLClientBuffer, *const EGLint) -> EGLImageKHR;
    type EglDestroyImageKhrFn = unsafe extern "C" fn(EGLDisplay, EGLImageKHR) -> EGLBoolean;
    type EglImageTargetTexture2dOesFn = unsafe extern "C" fn(GLenum, EGLImageKHR);
    type EglCreateSyncKhrFn = unsafe extern "C" fn(EGLDisplay, u32, *const EGLint) -> EGLSyncKHR;
    type EglDestroySyncKhrFn = unsafe extern "C" fn(EGLDisplay, EGLSyncKHR) -> EGLBoolean;
    type EglDupNativeFenceFdAndroidFn = unsafe extern "C" fn(EGLDisplay, EGLSyncKHR) -> i32;

    #[link(name = "EGL")]
    extern "C" {
        fn eglGetDisplay(display_id: *mut c_void) -> EGLDisplay;
        fn eglInitialize(dpy: EGLDisplay, major: *mut EGLint, minor: *mut EGLint) -> EGLBoolean;
        fn eglChooseConfig(dpy: EGLDisplay, attrib_list: *const EGLint, configs: *mut EGLConfig, config_size: EGLint, num_config: *mut EGLint) -> EGLBoolean;
        fn eglCreateWindowSurface(dpy: EGLDisplay, config: EGLConfig, win: *mut c_void, attrib_list: *const EGLint) -> EGLSurface;
        fn eglCreateContext(dpy: EGLDisplay, config: EGLConfig, share_context: EGLContext, attrib_list: *const EGLint) -> EGLContext;
        fn eglMakeCurrent(dpy: EGLDisplay, draw: EGLSurface, read: EGLSurface, ctx: EGLContext) -> EGLBoolean;
        fn eglSwapInterval(dpy: EGLDisplay, interval: EGLint) -> EGLBoolean;
        fn eglSwapBuffers(dpy: EGLDisplay, surface: EGLSurface) -> EGLBoolean;
        fn eglQuerySurface(dpy: EGLDisplay, surface: EGLSurface, attribute: EGLint, value: *mut EGLint) -> EGLBoolean;
        fn eglDestroySurface(dpy: EGLDisplay, surface: EGLSurface) -> EGLBoolean;
        fn eglDestroyContext(dpy: EGLDisplay, ctx: EGLContext) -> EGLBoolean;
        fn eglGetProcAddress(procname: *const c_char) -> *mut c_void;
    }

    type GLuint = u32;
    type GLint = i32;
    type GLenum = u32;
    type GLsizei = i32;

    const GL_TRIANGLES: GLenum = 0x0004;
    const GL_TEXTURE_2D: GLenum = 0x0DE1;
    const GL_UNSIGNED_BYTE: GLenum = 0x1401;
    const GL_FLOAT: GLenum = 0x1406;
    const GL_ARRAY_BUFFER: GLenum = 0x8892;
    const GL_STATIC_DRAW: GLenum = 0x88E4;
    const GL_RGBA: GLenum = 0x1908;
    const GL_RGBA8: GLint = 0x8058;
    const GL_LINEAR: GLint = 0x2601;
    const GL_CLAMP_TO_EDGE: GLint = 0x812F;
    const GL_TEXTURE_MAG_FILTER: GLenum = 0x2800;
    const GL_TEXTURE_MIN_FILTER: GLenum = 0x2801;
    const GL_TEXTURE_WRAP_S: GLenum = 0x2802;
    const GL_TEXTURE_WRAP_T: GLenum = 0x2803;
    const GL_UNPACK_ROW_LENGTH: GLenum = 0x0CF2;
    const GL_UNPACK_ALIGNMENT: GLenum = 0x0CF5;
    const GL_RENDERER: GLenum = 0x1F01;
    const GL_EXTENSIONS: GLenum = 0x1F03;
    const GL_NO_ERROR: GLenum = 0;
    const GL_VERTEX_SHADER: GLenum = 0x8B31;
    const GL_FRAGMENT_SHADER: GLenum = 0x8B30;
    const GL_COMPILE_STATUS: GLenum = 0x8B81;
    const GL_LINK_STATUS: GLenum = 0x8B82;

    #[link(name = "GLESv3")]
    extern "C" {
        fn glGetString(name: GLenum) -> *const u8;
        fn glCreateShader(ty: GLenum) -> GLuint;
        fn glShaderSource(shader: GLuint, count: GLsizei, string: *const *const u8, length: *const GLint);
        fn glCompileShader(shader: GLuint);
        fn glGetShaderiv(shader: GLuint, pname: GLenum, params: *mut GLint);
        fn glDeleteShader(shader: GLuint);
        fn glCreateProgram() -> GLuint;
        fn glAttachShader(program: GLuint, shader: GLuint);
        fn glLinkProgram(program: GLuint);
        fn glGetProgramiv(program: GLuint, pname: GLenum, params: *mut GLint);
        fn glDeleteProgram(program: GLuint);
        fn glUseProgram(program: GLuint);
        fn glGenTextures(n: GLsizei, textures: *mut GLuint);
        fn glBindTexture(target: GLenum, texture: GLuint);
        fn glTexParameteri(target: GLenum, pname: GLenum, param: GLint);
        fn glTexImage2D(target: GLenum, level: GLint, internalformat: GLint, width: GLsizei, height: GLsizei, border: GLint, format: GLenum, ty: GLenum, pixels: *const c_void);
        fn glTexSubImage2D(target: GLenum, level: GLint, xoffset: GLint, yoffset: GLint, width: GLsizei, height: GLsizei, format: GLenum, ty: GLenum, pixels: *const c_void);
        fn glDeleteTextures(n: GLsizei, textures: *const GLuint);
        fn glPixelStorei(pname: GLenum, param: GLint);
        fn glViewport(x: GLint, y: GLint, width: GLsizei, height: GLsizei);
        fn glDrawArrays(mode: GLenum, first: GLint, count: GLsizei);
        fn glFlush();
        fn glFinish();
        fn glGetError() -> GLenum;
        fn glGenVertexArrays(n: GLsizei, arrays: *mut GLuint);
        fn glBindVertexArray(array: GLuint);
        fn glDeleteVertexArrays(n: GLsizei, arrays: *const GLuint);
        fn glGenBuffers(n: GLsizei, buffers: *mut GLuint);
        fn glBindBuffer(target: GLenum, buffer: GLuint);
        fn glBufferData(target: GLenum, size: isize, data: *const c_void, usage: GLenum);
        fn glDeleteBuffers(n: GLsizei, buffers: *const GLuint);
        fn glVertexAttribPointer(index: GLuint, size: GLint, ty: GLenum, normalized: u8, stride: GLsizei, offset: *const c_void);
        fn glEnableVertexAttribArray(index: GLuint);
    }

    /// One triangle that covers the window. It comes from a buffer: SwiftShader 4.1 (Android 11) draws nothing, without an error,
    /// when a shader makes the corners from `gl_VertexID` alone.
    const CORNERS: [f32; 6] = [-1.0, -1.0, 3.0, -1.0, -1.0, 3.0];

    const VERT_SRC: &[u8] = b"#version 300 es\n\
layout(location = 0) in vec2 p;\n\
out vec2 v_uv;\n\
void main() {\n\
    v_uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);\n\
    gl_Position = vec4(p, 0.0, 1.0);\n\
}\n\0";

    // highp is required for 1440x2560 texture coordinates: mediump (16-bit float) has only 10
    // mantissa bits, leaving half of the 2560 rows off by more than a quarter texel on Mali GPUs.
    const FRAG_SWIZZLE_SRC: &[u8] = b"#version 300 es\n\
precision highp float;\n\
in vec2 v_uv;\n\
uniform sampler2D u_tex;\n\
out vec4 o_color;\n\
void main() {\n\
    vec4 c = texture(u_tex, v_uv);\n\
    o_color = vec4(c.b, c.g, c.r, 1.0);\n\
}\n\0";

    const FRAG_PASSTHROUGH_SRC: &[u8] = b"#version 300 es\n\
precision highp float;\n\
in vec2 v_uv;\n\
uniform sampler2D u_tex;\n\
out vec4 o_color;\n\
void main() {\n\
    o_color = vec4(texture(u_tex, v_uv).rgb, 1.0);\n\
}\n\0";

    const TEX_RING: usize = 3;

    struct AhbProcs {
        get_client_buf: EglGetNativeClientBufferFn,
        create_image: EglCreateImageKhrFn,
        destroy_image: EglDestroyImageKhrFn,
        image_target_tex: EglImageTargetTexture2dOesFn,
        create_sync: Option<EglCreateSyncKhrFn>,
        destroy_sync: Option<EglDestroySyncKhrFn>,
        dup_fence_fd: Option<EglDupNativeFenceFdAndroidFn>,
    }

    impl AhbProcs {
        unsafe fn load() -> Option<Self> {
            // Android's libEGL can have an address for a function that the driver lacks: it would do nothing, without an error.
            let extensions = glGetString(GL_EXTENSIONS);
            if extensions.is_null() || !CStr::from_ptr(extensions as *const c_char).to_bytes().split(|&c| c == b' ').any(|e| e == b"GL_OES_EGL_image") {
                return None;
            }
            let get_client_buf = eglGetProcAddress(c"eglGetNativeClientBufferANDROID".as_ptr());
            let create_image = eglGetProcAddress(c"eglCreateImageKHR".as_ptr());
            let destroy_image = eglGetProcAddress(c"eglDestroyImageKHR".as_ptr());
            let image_target_tex = eglGetProcAddress(c"glEGLImageTargetTexture2DOES".as_ptr());
            if get_client_buf.is_null() || create_image.is_null() || destroy_image.is_null() || image_target_tex.is_null() {
                return None;
            }
            let create_sync = eglGetProcAddress(c"eglCreateSyncKHR".as_ptr());
            let destroy_sync = eglGetProcAddress(c"eglDestroySyncKHR".as_ptr());
            let dup_fence_fd = eglGetProcAddress(c"eglDupNativeFenceFDANDROID".as_ptr());
            Some(Self {
                get_client_buf: std::mem::transmute(get_client_buf),
                create_image: std::mem::transmute(create_image),
                destroy_image: std::mem::transmute(destroy_image),
                image_target_tex: std::mem::transmute(image_target_tex),
                create_sync: if !create_sync.is_null() { Some(std::mem::transmute(create_sync)) } else { None },
                destroy_sync: if !destroy_sync.is_null() { Some(std::mem::transmute(destroy_sync)) } else { None },
                dup_fence_fd: if !dup_fence_fd.is_null() { Some(std::mem::transmute(dup_fence_fd)) } else { None },
            })
        }
    }

    struct AhbSlot {
        buf: *mut AHardwareBuffer,
        img: EGLImageKHR,
        stride_px: usize,
        fence_fd: i32,
        valid: bool,
    }

    impl Default for AhbSlot {
        fn default() -> Self {
            Self { buf: ptr::null_mut(), img: EGL_NO_IMAGE_KHR, stride_px: 0, fence_fd: -1, valid: false }
        }
    }

    struct GlState {
        dpy: EGLDisplay,
        surf: EGLSurface,
        ctx: EGLContext,
        prog_swizzle: GLuint,
        prog_pass: GLuint,
        active_prog: GLuint,
        vao: GLuint,
        corners: GLuint,
        tex: [GLuint; TEX_RING],
        /// Whether the first texture has a whole picture that did not come through a slot.
        tex_ready: bool,
        /// The slot that was drawn last, and its texture.
        tex_idx: usize,
        tex_w: i32,
        tex_h: i32,
        row_len: i32,
        ahb_procs: Option<AhbProcs>,
        ahb_slots: [AhbSlot; TEX_RING],
        use_ahb: bool,
    }

    impl GlState {
        unsafe fn compile(ty: GLenum, src: &[u8]) -> Option<GLuint> {
            let s = glCreateShader(ty);
            if s == 0 { return None; }
            let ptr = src.as_ptr();
            let len = (src.len() - 1) as GLint;
            glShaderSource(s, 1, &ptr, &len);
            glCompileShader(s);
            let mut ok = 0;
            glGetShaderiv(s, GL_COMPILE_STATUS, &mut ok);
            if ok == 0 {
                glDeleteShader(s);
                return None;
            }
            Some(s)
        }

        unsafe fn link_program(fs_src: &[u8]) -> Option<GLuint> {
            let vs = Self::compile(GL_VERTEX_SHADER, VERT_SRC)?;
            let fs = match Self::compile(GL_FRAGMENT_SHADER, fs_src) {
                Some(f) => f,
                None => { glDeleteShader(vs); return None; }
            };
            let prog = glCreateProgram();
            glAttachShader(prog, vs);
            glAttachShader(prog, fs);
            glLinkProgram(prog);
            glDeleteShader(vs);
            glDeleteShader(fs);
            let mut ok = 0;
            glGetProgramiv(prog, GL_LINK_STATUS, &mut ok);
            if ok == 0 {
                glDeleteProgram(prog);
                return None;
            }
            Some(prog)
        }

        unsafe fn new(anw: *mut c_void) -> Option<Self> {
            let dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
            if dpy == EGL_NO_DISPLAY { return None; }
            let mut maj = 0;
            let mut min = 0;
            if eglInitialize(dpy, &mut maj, &mut min) == EGL_FALSE { return None; }
            let cfg_attrs = [
                EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
                EGL_RED_SIZE, 8,
                EGL_GREEN_SIZE, 8,
                EGL_BLUE_SIZE, 8,
                EGL_NONE,
            ];
            let mut cfg: EGLConfig = ptr::null_mut();
            let mut n = 0;
            if eglChooseConfig(dpy, cfg_attrs.as_ptr(), &mut cfg, 1, &mut n) == EGL_FALSE || n == 0 {
                return None;
            }
            let surf = eglCreateWindowSurface(dpy, cfg, anw, ptr::null());
            if surf == EGL_NO_SURFACE { return None; }
            let ctx_attrs = [EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE];
            let ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attrs.as_ptr());
            if ctx == EGL_NO_CONTEXT {
                eglDestroySurface(dpy, surf);
                return None;
            }
            if eglMakeCurrent(dpy, surf, surf, ctx) == EGL_FALSE {
                eglDestroyContext(dpy, ctx);
                eglDestroySurface(dpy, surf);
                return None;
            }
            // DWM already paces frames to the display clock; avoid stalling an extra VSync here.
            eglSwapInterval(dpy, 0);

            let prog_swizzle = match Self::link_program(FRAG_SWIZZLE_SRC) {
                Some(p) => p,
                None => { Self::teardown_egl(dpy, surf, ctx); return None; }
            };
            let prog_pass = Self::link_program(FRAG_PASSTHROUGH_SRC).unwrap_or(0);

            let renderer_ptr = glGetString(GL_RENDERER);
            let renderer = if renderer_ptr.is_null() {
                ""
            } else {
                CStr::from_ptr(renderer_ptr as *const c_char).to_str().unwrap_or("")
            };
            let ahb_procs = if prog_pass != 0 && !renderer_uses_banded_upload(renderer) {
                AhbProcs::load()
            } else {
                None
            };

            let mut vao = 0;
            glGenVertexArrays(1, &mut vao);
            let mut tex = [0; TEX_RING];
            glGenTextures(TEX_RING as GLsizei, tex.as_mut_ptr());
            for &t in &tex {
                glBindTexture(GL_TEXTURE_2D, t);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            }
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glUseProgram(prog_swizzle);
            glBindVertexArray(vao);
            let mut corners = 0;
            glGenBuffers(1, &mut corners);
            glBindBuffer(GL_ARRAY_BUFFER, corners);
            glBufferData(GL_ARRAY_BUFFER, std::mem::size_of_val(&CORNERS) as isize, CORNERS.as_ptr() as *const c_void, GL_STATIC_DRAW);
            glVertexAttribPointer(0, 2, GL_FLOAT, 0, 0, ptr::null());
            glEnableVertexAttribArray(0);
            Some(Self {
                dpy,
                surf,
                ctx,
                prog_swizzle,
                prog_pass,
                active_prog: prog_swizzle,
                vao,
                corners,
                tex,
                tex_ready: false,
                tex_idx: 0,
                tex_w: 0,
                tex_h: 0,
                row_len: 0,
                ahb_procs,
                ahb_slots: [AhbSlot::default(), AhbSlot::default(), AhbSlot::default()],
                use_ahb: false,
            })
        }

        unsafe fn teardown_egl(dpy: EGLDisplay, surf: EGLSurface, ctx: EGLContext) {
            eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            eglDestroyContext(dpy, ctx);
            eglDestroySurface(dpy, surf);
        }

        unsafe fn release_ahb_slots(&mut self) {
            let destroy_image = self.ahb_procs.as_ref().map(|p| p.destroy_image);
            for (slot, &tex) in self.ahb_slots.iter_mut().zip(&self.tex) {
                if slot.fence_fd >= 0 {
                    close(slot.fence_fd);
                    slot.fence_fd = -1;
                }
                if slot.img != EGL_NO_IMAGE_KHR {
                    // The texture would keep the buffer's memory.
                    glBindTexture(GL_TEXTURE_2D, tex);
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 0, 0, 0, GL_RGBA, GL_UNSIGNED_BYTE, ptr::null());
                    if let Some(f) = destroy_image {
                        f(self.dpy, slot.img);
                    }
                    slot.img = EGL_NO_IMAGE_KHR;
                }
                if !slot.buf.is_null() {
                    AHardwareBuffer_release(slot.buf);
                    slot.buf = ptr::null_mut();
                }
                slot.stride_px = 0;
                slot.valid = false;
            }
            self.use_ahb = false;
        }

        unsafe fn init_ahb_slot(&mut self, i: usize, width: i32, height: i32) -> bool {
            let procs = match self.ahb_procs.as_ref() {
                Some(p) => p,
                None => return false,
            };
            let desc = AHardwareBufferDesc {
                width: width as u32,
                height: height as u32,
                layers: 1,
                format: AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM,
                usage: AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE,
                ..Default::default()
            };
            let img_attrs = [EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE];
            let mut buf: *mut AHardwareBuffer = ptr::null_mut();
            if AHardwareBuffer_allocate(&desc, &mut buf) != 0 || buf.is_null() {
                return false;
            }
            let mut actual = AHardwareBufferDesc::default();
            AHardwareBuffer_describe(buf, &mut actual);
            if (actual.stride as i32) < width {
                AHardwareBuffer_release(buf);
                return false;
            }
            let cb = (procs.get_client_buf)(buf);
            if cb.is_null() {
                AHardwareBuffer_release(buf);
                return false;
            }
            let img = (procs.create_image)(self.dpy, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, cb, img_attrs.as_ptr());
            if img == EGL_NO_IMAGE_KHR {
                AHardwareBuffer_release(buf);
                return false;
            }
            glBindTexture(GL_TEXTURE_2D, self.tex[i]);
            glGetError(); // what came before is not the image's
            (procs.image_target_tex)(GL_TEXTURE_2D, img);
            if glGetError() != GL_NO_ERROR {
                (procs.destroy_image)(self.dpy, img);
                AHardwareBuffer_release(buf);
                return false;
            }
            self.ahb_slots[i] = AhbSlot {
                buf,
                img,
                stride_px: actual.stride as usize,
                fence_fd: -1,
                valid: false,
            };
            true
        }

        unsafe fn init_ahb_slots(&mut self, width: i32, height: i32) -> bool {
            self.release_ahb_slots();
            // Allocate only slot 0 eagerly; slots 1..TEX_RING are allocated lazily on subsequent
            // full-frame updates to save ~29.5 MB on static 1440x2560 screens.
            if !self.init_ahb_slot(0, width, height) {
                self.release_ahb_slots();
                return false;
            }
            self.use_ahb = true;
            true
        }

        /// A fence that signals when the GPU has done all that it was told so far, or -1.
        unsafe fn native_fence(&self) -> i32 {
            let Some(AhbProcs { create_sync: Some(create_sync), destroy_sync: Some(destroy_sync), dup_fence_fd: Some(dup_fence_fd), .. }) = self.ahb_procs else {
                return -1;
            };
            let sync = create_sync(self.dpy, EGL_SYNC_NATIVE_FENCE_ANDROID, ptr::null());
            if sync == EGL_NO_SYNC_KHR {
                return -1;
            }
            glFlush();
            let fd = dup_fence_fd(self.dpy, sync);
            destroy_sync(self.dpy, sync);
            fd
        }

        /// The next change may go into the slot that was just drawn: it has to wait until the GPU has read it.
        unsafe fn record_slot_fence(&mut self, idx: usize) {
            let fd = self.native_fence();
            if fd < 0 {
                glFinish();
            }
            let slot = &mut self.ahb_slots[idx];
            if slot.fence_fd >= 0 {
                close(slot.fence_fd);
            }
            slot.fence_fd = fd.max(-1);
        }

        unsafe fn upload_ahb(&mut self, from: *const u8, stride: i32, width: i32, height: i32, left: i32, top: i32, right: i32, bottom: i32) -> bool {
            let l = left.clamp(0, width);
            let t = top.clamp(0, height);
            let r = right.clamp(l, width);
            let b = bottom.clamp(t, height);
            let full_update = if !self.ahb_slots[self.tex_idx].valid {
                true
            } else if r > l && b > t {
                let dirty_px = (r - l) as i64 * (b - t) as i64;
                let total_px = width as i64 * height as i64;
                dirty_px * 2 >= total_px
            } else {
                glBindTexture(GL_TEXTURE_2D, self.tex[self.tex_idx]);
                return true;
            };

            let dirty = Rect { left: l, top: t, right: r, bottom: b };
            let (ul, ut, ur, ub, rect_ptr) = if full_update {
                let next_idx = if self.ahb_slots[self.tex_idx].valid { (self.tex_idx + 1) % TEX_RING } else { self.tex_idx };
                if self.ahb_slots[next_idx].buf.is_null() && !self.init_ahb_slot(next_idx, width, height) {
                    return false;
                }
                self.tex_idx = next_idx;
                (0, 0, width, height, ptr::null())
            } else {
                (l, t, r, b, &dirty as *const Rect)
            };

            let slot = &mut self.ahb_slots[self.tex_idx];
            // AHardwareBuffer_lock takes ownership of non-negative fence fds.
            let fence = slot.fence_fd;
            slot.fence_fd = -1;
            let mut dst_void: *mut c_void = ptr::null_mut();
            let lock_rc = AHardwareBuffer_lock(
                slot.buf,
                AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY,
                fence,
                rect_ptr,
                &mut dst_void,
            );
            if lock_rc != 0 || dst_void.is_null() {
                return false;
            }
            let dst_base = dst_void as *mut u8;
            let dst_stride_bytes = slot.stride_px * 4;
            let src_stride_bytes = stride as usize;
            let copy_px = (ur - ul) as usize;
            if full_update {
                for y in ut..ub {
                    let s = from.add(y as usize * src_stride_bytes);
                    let d = dst_base.add(y as usize * dst_stride_bytes);
                    copy_row_nt(s, d, copy_px);
                }
            } else {
                for y in ut..ub {
                    let s = from.add(y as usize * src_stride_bytes + ul as usize * 4);
                    let d = dst_base.add(y as usize * dst_stride_bytes + ul as usize * 4);
                    copy_row(s, d, copy_px);
                }
            }
            let unlock_rc = AHardwareBuffer_unlock(slot.buf, ptr::null_mut());
            slot.valid = true;
            glBindTexture(GL_TEXTURE_2D, self.tex[self.tex_idx]);
            unlock_rc == 0
        }

        /// Uploads `[left, right) x [top, bottom)` in 128-row bands so both full-frame and large
        /// partial updates avoid the Android 16 VM GPU 3-page (12,288-byte) read-offset bug.
        unsafe fn upload_rect(&self, from: *const u8, stride: i32, left: i32, top: i32, right: i32, bottom: i32) {
            let w = right - left;
            if w <= 0 || bottom <= top {
                return;
            }
            for (y, rows) in upload_bands(top, bottom, UPLOAD_BAND_ROWS) {
                let sub = from.add(y as usize * stride as usize + left as usize * 4);
                glTexSubImage2D(GL_TEXTURE_2D, 0, left, y, w, rows, GL_RGBA, GL_UNSIGNED_BYTE, sub as *const c_void);
            }
        }

        unsafe fn use_program(&mut self, prog: GLuint) {
            if self.active_prog != prog {
                glUseProgram(prog);
                self.active_prog = prog;
            }
        }

        unsafe fn draw(&mut self, from: *const u8, stride: i32, width: i32, height: i32, left: i32, top: i32, right: i32, bottom: i32) -> i32 {
            if width <= 0 || height <= 0 || stride < width.saturating_mul(4) || (stride & 3) != 0 {
                return -1;
            }
            let began = std::time::Instant::now();
            if self.tex_w != width || self.tex_h != height {
                self.tex_idx = 0;
                self.tex_ready = false;
                self.tex_w = width;
                self.tex_h = height;
                if self.ahb_procs.is_some() {
                    self.init_ahb_slots(width, height);
                }
            }

            if self.use_ahb {
                if self.upload_ahb(from, stride, width, height, left, top, right, bottom) {
                    self.use_program(self.prog_pass);
                } else {
                    // Fall back permanently to banded GL upload if AHB lock/unlock ever fails.
                    self.release_ahb_slots();
                    self.ahb_procs = None;
                }
            }

            if !self.use_ahb {
                let rl = stride / 4;
                if self.row_len != rl {
                    glPixelStorei(GL_UNPACK_ROW_LENGTH, rl);
                    self.row_len = rl;
                }
                self.use_program(self.prog_swizzle);
                glBindTexture(GL_TEXTURE_2D, self.tex[0]);
                let l = left.clamp(0, width);
                let t = top.clamp(0, height);
                let r = right.clamp(l, width);
                let b = bottom.clamp(t, height);
                let dirty_px = (r - l) as i64 * (b - t) as i64;
                let total_px = width as i64 * height as i64;
                if !self.tex_ready || dirty_px * 2 >= total_px {
                    // Allocate or orphan/ghost texture storage so the GPU does not stall waiting for the prior
                    // frame, then upload in 128-row bands to stay pixel-exact on the VM (see UPLOAD_BAND_ROWS).
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, ptr::null());
                    self.tex_ready = true;
                    self.upload_rect(from, stride, 0, 0, width, height);
                } else {
                    self.upload_rect(from, stride, l, t, r, b);
                }
            }

            let mut sw = 0;
            let mut sh = 0;
            eglQuerySurface(self.dpy, self.surf, EGL_WIDTH, &mut sw);
            eglQuerySurface(self.dpy, self.surf, EGL_HEIGHT, &mut sh);
            if sw > 0 && sh > 0 {
                glViewport(0, 0, sw, sh);
            }
            glDrawArrays(GL_TRIANGLES, 0, 3);
            if self.use_ahb {
                self.record_slot_fence(self.tex_idx);
            }
            let took = began.elapsed().as_micros() as i32;
            if eglSwapBuffers(self.dpy, self.surf) == EGL_FALSE { -1 } else { took }
        }
    }

    impl Drop for GlState {
        fn drop(&mut self) {
            unsafe {
                eglMakeCurrent(self.dpy, self.surf, self.surf, self.ctx);
                self.release_ahb_slots();
                glDeleteTextures(TEX_RING as GLsizei, self.tex.as_ptr());
                glDeleteVertexArrays(1, &self.vao);
                glDeleteBuffers(1, &self.corners);
                if self.prog_pass != 0 {
                    glDeleteProgram(self.prog_pass);
                }
                glDeleteProgram(self.prog_swizzle);
                Self::teardown_egl(self.dpy, self.surf, self.ctx);
            }
        }
    }

    struct WindowState {
        anw: *mut c_void,
        gl: Option<GlState>,
        gl_tried: bool,
        cpu_geom: (i32, i32),
    }

    /// `Native.open(Surface): Long`, 0 if it is gone.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Native_open(env: Env, _: *mut c_void, surface: *mut c_void) -> i64 {
        let anw = ANativeWindow_fromSurface(env, surface);
        if anw.is_null() { return 0; }
        Box::into_raw(Box::new(WindowState { anw, gl: None, gl_tried: false, cpu_geom: (0, 0) })) as i64
    }

    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Native_close(_: Env, _: *mut c_void, handle: i64) {
        if handle == 0 { return; }
        let state = Box::from_raw(handle as *mut WindowState);
        let anw = state.anw;
        drop(state);
        ANativeWindow_release(anw);
    }

    /// `Native.draw(window, ByteBuffer, stride in bytes, width, height, left, top, right, bottom): Int`: how long the
    /// upload/copy took in microseconds, or less than 0 when there is no buffer for it. The caller has looked that the
    /// memory is as large as it says.
    #[no_mangle]
    #[allow(clippy::too_many_arguments)]
    unsafe extern "system" fn Java_run_w10m_app_Native_draw(env: Env, _: *mut c_void, handle: i64, picture: *mut c_void, stride: i32, width: i32, height: i32, left: i32, top: i32, right: i32, bottom: i32) -> i32 {
        if handle == 0 { return -1; }
        let state = &mut *(handle as *mut WindowState);
        let address: extern "system" fn(Env, *mut c_void) -> *const u8 = std::mem::transmute((**env)[GET_DIRECT_BUFFER_ADDRESS]);
        let from = address(env, picture);
        if from.is_null() { return -1; }

        if !state.gl_tried {
            state.gl_tried = true;
            state.gl = GlState::new(state.anw);
        }
        if let Some(gl) = state.gl.as_mut() {
            let took = gl.draw(from, stride, width, height, left, top, right, bottom);
            if took >= 0 { return took; }
            // Surface lost or swap failed; drop GL state so next surface recreates cleanly.
            state.gl = None;
            return -1;
        }

        // Fallback CPU path (ANativeWindow_lock + NEON BGRA->RGBX copy)
        if state.cpu_geom != (width, height) {
            ANativeWindow_setBuffersGeometry(state.anw, width, height, 2); // WINDOW_FORMAT_RGBX_8888
            state.cpu_geom = (width, height);
        }
        let mut b: Buffer = std::mem::zeroed();
        // It comes back larger when the buffer does not have the picture before this one.
        let mut r = Rect { left, top, right, bottom };
        if ANativeWindow_lock(state.anw, &mut b, &mut r) != 0 {
            return -1;
        }
        let began = std::time::Instant::now();
        // RGBA and RGBX
        if b.format == 1 || b.format == 2 {
            let (left, top) = (r.left.max(0), r.top.max(0));
            let (right, bottom) = (r.right.min(width).min(b.width), r.bottom.min(height).min(b.height));
            for y in top..bottom {
                let src = from.add(y as usize * stride as usize + left as usize * 4);
                let dst = (b.bits as *mut u8).add((y as usize * b.stride as usize + left as usize) * 4);
                copy_row(src, dst, (right - left).max(0) as usize);
            }
        }
        let took = began.elapsed().as_micros() as i32;
        if ANativeWindow_unlockAndPost(state.anw) != 0 { -1 } else { took }
    }
}

#[cfg(test)]
mod tests {
    use super::{renderer_uses_banded_upload, upload_bands, UPLOAD_BAND_ROWS};

    #[test]
    fn upload_bands_covers_exact_rows() {
        let full: Vec<_> = upload_bands(0, 2560, UPLOAD_BAND_ROWS).collect();
        assert_eq!(full.len(), 20);
        assert_eq!(full.first(), Some(&(0, 128)));
        assert_eq!(full.last(), Some(&(2432, 128)));
        assert_eq!(full.iter().map(|&(_, r)| r).sum::<i32>(), 2560);

        let partial: Vec<_> = upload_bands(5, 200, UPLOAD_BAND_ROWS).collect();
        assert_eq!(partial, vec![(5, 128), (133, 67)]);

        let small: Vec<_> = upload_bands(10, 50, UPLOAD_BAND_ROWS).collect();
        assert_eq!(small, vec![(10, 40)]);

        assert!(upload_bands(10, 10, UPLOAD_BAND_ROWS).next().is_none());
        assert!(upload_bands(20, 10, UPLOAD_BAND_ROWS).next().is_none());
    }

    #[test]
    fn renderer_classification_keeps_vm_on_banded_upload() {
        assert!(renderer_uses_banded_upload("SwiftShader Device (Subzero)"));
        assert!(renderer_uses_banded_upload("virgl (ANGLE)"));
        assert!(renderer_uses_banded_upload("llvmpipe (LLVM 17)"));
        assert!(renderer_uses_banded_upload("Android Emulator OpenGL ES Translator"));
        assert!(renderer_uses_banded_upload("ANGLE (Apple, Vulkan 1.4.323 (Apple M4 (0x1B000209)), Apple-0.2.2208)"));
        assert!(!renderer_uses_banded_upload("Adreno (TM) 750"));
        assert!(!renderer_uses_banded_upload("Mali-G715"));
        assert!(!renderer_uses_banded_upload("PowerVR D-Series DXT-48-1536"));
    }

    #[test]
    #[cfg(target_arch = "aarch64")]
    fn red_and_blue_change_places() {
        for n in [0, 1, 15, 16, 17, 100] {
            let from: Vec<u8> = (0..n * 4).map(|i| i as u8).collect();
            let mut to = vec![0u8; n * 4 + 4];
            unsafe { super::copy_row(from.as_ptr(), to.as_mut_ptr(), n) };
            for i in 0..n {
                let p = &from[i * 4..];
                assert_eq!(to[i * 4..][..4], [p[2], p[1], p[0], 255], "{i} of {n}");
            }
            assert_eq!(to[n * 4..], [0; 4]);
        }
    }

    #[test]
    #[cfg(target_arch = "aarch64")]
    fn copy_row_nt_matches_copy_row() {
        for n in [0, 1, 15, 16, 17, 100] {
            let from: Vec<u8> = (0..n * 4).map(|i| (i * 3 + 7) as u8).collect();
            let mut to = vec![0u8; n * 4 + 4];
            unsafe { super::copy_row_nt(from.as_ptr(), to.as_mut_ptr(), n) };
            for i in 0..n {
                let p = &from[i * 4..];
                assert_eq!(to[i * 4..][..4], [p[2], p[1], p[0], 255], "{i} of {n}");
            }
            assert_eq!(to[n * 4..], [0; 4]);
        }
    }
}
