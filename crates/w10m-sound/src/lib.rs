//! Plays on the phone what Windows' audio engine has mixed, and gives Windows what the phone hears (`listen`).
//!
//! The kernel gives the app the memory that our endpoint plugin fills (`ring`). A thread waits there until Windows
//! plays, and then opens Android's stream, which fetches the frames by itself. If Android gives no stream, or ends it
//! as when headphones come or go, it is tried again; meanwhile Windows goes on by the clock, unheard.
//!
//! This runs in the app's own process, with which all of Windows would end. So no panic leaves it (`quietly`), the
//! memory's size cannot change (it is sealed), and what stands in it is checked in `ring`.

pub mod microphone;
pub mod ring;
#[cfg(target_os = "android")]
mod listen;

/// Makes the frames quieter, from `was` percent at the first to `now` percent at the last.
pub fn soften(frames: &mut [i16], was: i32, now: i32) {
    let (was, now, n) = (was.clamp(0, 100) as i64, now.clamp(0, 100) as i64, frames.len().div_ceil(2).max(1) as i64);
    if (was, now) == (100, 100) {
        return;
    }
    for (i, v) in frames.iter_mut().enumerate() {
        let part = was * n + (now - was) * (i as i64 / 2 + 1); // of 100 * n
        *v = (*v as i64 * part / (100 * n)) as i16;
    }
}

#[test]
fn a_change_of_loudness_is_spread() {
    let mut f = [10000i16, -10000].repeat(100);
    soften(&mut f, 100, 100);
    assert_eq!(f[..2], [10000, -10000]);
    soften(&mut f, 100, 0);
    assert_eq!((f[0], f[1], f[99 * 2]), (9900, -9900, 0));
    let mut f = [i16::MIN; 7]; // half a frame at the end
    soften(&mut f, 0, 100);
    assert_eq!((f[0], f[6]), (-8192, i16::MIN));
    soften(&mut [], 1, 2);
}

#[cfg(target_os = "android")]
mod android {
    use super::{ring::{Ring, FRAMES, SIZE}, soften};
    use std::ffi::{c_char, c_int, c_long, c_void, CStr};
    use std::ptr::null_mut;
    use std::sync::atomic::{AtomicBool, AtomicI32, AtomicU32, Ordering::*};
    use std::time::{Duration, Instant};

    pub type Stream = *mut c_void;
    #[link(name = "aaudio")]
    extern "C" {
        pub fn AAudio_createStreamBuilder(b: *mut *mut c_void) -> i32;
        pub fn AAudio_convertResultToText(r: i32) -> *const c_char;
        pub fn AAudioStreamBuilder_setSampleRate(b: *mut c_void, v: i32);
        pub fn AAudioStreamBuilder_setChannelCount(b: *mut c_void, v: i32);
        pub fn AAudioStreamBuilder_setFormat(b: *mut c_void, v: i32);
        pub fn AAudioStreamBuilder_setDirection(b: *mut c_void, v: i32);
        pub fn AAudioStreamBuilder_setPerformanceMode(b: *mut c_void, v: i32);
        pub fn AAudioStreamBuilder_setDataCallback(b: *mut c_void, f: extern "C" fn(Stream, *const c_void, *mut c_void, i32) -> c_int, who: *const c_void);
        pub fn AAudioStreamBuilder_setErrorCallback(b: *mut c_void, f: extern "C" fn(Stream, *const c_void, i32), who: *const c_void);
        pub fn AAudioStreamBuilder_openStream(b: *mut c_void, s: *mut Stream) -> i32;
        pub fn AAudioStreamBuilder_delete(b: *mut c_void) -> i32;
        pub fn AAudioStream_requestStart(s: Stream) -> i32;
        pub fn AAudioStream_requestStop(s: Stream) -> i32;
        pub fn AAudioStream_close(s: Stream) -> i32;
        pub fn AAudioStream_getFramesPerBurst(s: Stream) -> i32;
        pub fn AAudioStream_setBufferSizeInFrames(s: Stream, n: i32) -> i32;
        pub fn AAudioStream_getSampleRate(s: Stream) -> i32;
        pub fn AAudioStream_getChannelCount(s: Stream) -> i32;
        pub fn AAudioStream_getFormat(s: Stream) -> i32;
    }
    pub const I16: i32 = 1;
    const LOW_LATENCY: i32 = 12;
    const MEDIA: i32 = 1;
    const MUSIC: i32 = 2;

    #[link(name = "log")]
    extern "C" {
        fn __android_log_write(level: c_int, tag: *const c_char, text: *const c_char) -> c_int;
    }
    extern "C" {
        fn mmap(at: *mut c_void, n: usize, prot: c_int, flags: c_int, fd: c_int, from: i64) -> *mut c_void;
        fn munmap(at: *mut c_void, n: usize) -> c_int;
        fn lseek(fd: c_int, to: i64, from: c_int) -> i64;
        fn close(fd: c_int) -> c_int;
        fn fcntl(fd: c_int, what: c_int, ...) -> c_int;
        fn syscall(n: c_long, ...) -> c_long;
        fn clock_gettime(clock: c_int, t: *mut [i64; 2]) -> c_int;
        fn dlopen(name: *const c_char, how: c_int) -> *mut c_void;
        fn dlsym(library: *mut c_void, name: *const c_char) -> *mut c_void;
    }

    /// Something of a stream that can be chosen since Android 9: a library that names these functions itself would not be loaded on
    /// Android 8. There every stream is music, and a recording has the source that Android takes for it.
    ///
    /// # Safety
    /// `b` is a stream's builder, and `name` a function for one that takes a number.
    pub unsafe fn choose(name: &CStr, b: *mut c_void, v: i32) {
        const NOW: c_int = 2;
        let f = dlsym(dlopen(c"libaaudio.so".as_ptr(), NOW), name.as_ptr());
        if !f.is_null() {
            std::mem::transmute::<*mut c_void, unsafe extern "C" fn(*mut c_void, i32)>(f)(b, v);
        }
    }

    pub fn log(text: &str) {
        let text = format!("{text}\0");
        unsafe { __android_log_write(4, c"W10M.sound".as_ptr(), text.as_ptr() as *const c_char) };
    }

    pub fn now() -> u64 {
        let mut t = [0i64; 2];
        unsafe { clock_gettime(7, &mut t) }; // CLOCK_BOOTTIME
        t[0] as u64 * 1_000_000_000 + t[1] as u64
    }

    const FUTEX: c_long = 98;
    pub fn wait(word: &AtomicU32, seen: u32, most: Option<Duration>) {
        let t = most.map(|d| [d.as_secs() as i64, d.subsec_nanos() as i64]);
        unsafe { syscall(FUTEX, word.as_ptr(), 0, seen, t.as_ref().map_or(std::ptr::null(), |t| t.as_ptr()), null_mut::<u32>(), 0) };
    }
    pub fn wake(word: &AtomicU32) {
        unsafe { syscall(FUTEX, word.as_ptr(), 1, i32::MAX, null_mut::<i64>(), null_mut::<u32>(), 0) };
    }

    pub fn text_of(result: i32) -> String {
        unsafe { CStr::from_ptr(AAudio_convertResultToText(result)) }.to_string_lossy().into_owned()
    }

    /// The memory of this size behind a descriptor of the kernel's, which is closed.
    pub fn map(fd: c_int, size: usize) -> Option<*mut c_void> {
        // Memory that ends too early, now or later, would end the app with a signal.
        const GET_SEALS: c_int = 1034;
        const SHRINK: c_int = 2;
        unsafe {
            let whole = lseek(fd, 0, 2) >= size as i64 && fcntl(fd, GET_SEALS) & (1 << 31 | SHRINK) == SHRINK;
            let memory = if whole { mmap(null_mut(), size, 3, 1, fd, 0) } else { usize::MAX as *mut c_void };
            close(fd);
            (memory as usize != usize::MAX).then_some(memory)
        }
    }

    /// # Safety
    /// `memory` is of `map`, and nothing uses it any more.
    pub unsafe fn unmap(memory: *mut c_void, size: usize) {
        munmap(memory, size);
    }

    /// Puts empty memory in the place of that of `map`. In one step, so that a late call of Android's finds the one or the other.
    ///
    /// # Safety
    /// `memory` is of `map`, with this size.
    pub unsafe fn empty(memory: *mut c_void, size: usize) {
        const PRIVATE_FIXED_ANONYMOUS: c_int = 0x02 | 0x10 | 0x20;
        mmap(memory, size, 3, PRIVATE_FIXED_ANONYMOUS, -1, 0);
    }

    /// What only a fault in here could make: it is logged, and the app goes on without sound.
    pub fn quietly<T>(otherwise: T, what: impl FnOnce() -> T) -> T {
        std::panic::catch_unwind(std::panic::AssertUnwindSafe(what)).unwrap_or_else(|e| {
            log(&format!("A FAULT: {}", e.downcast_ref::<String>().map(String::as_str).or(e.downcast_ref::<&str>().copied()).unwrap_or("?")));
            otherwise
        })
    }

    struct Player {
        ring: Ring,
        memory: *mut c_void,
        /// The stream has broken off.
        broken: AtomicBool,
        ends: AtomicBool,
        /// In percent; 0: no stream at all.
        loudness: AtomicU32,
        /// What the last frames were played with: a change is spread over the next ones, so that it does not click.
        was: AtomicU32,
        /// 0 nothing plays, 1 it is heard, less than 0: Android's answer to why there is no stream.
        state: AtomicI32,
    }
    unsafe impl Send for Player {}
    unsafe impl Sync for Player {}
    // One lives on after each start of Windows. Android calls `failed` on a thread of its own, for which AAudioStream_close
    // does not always wait, and Oboe knows of phones where even `fetch` comes once more after it. So both must find a player
    // and readable memory at any time: `close` puts empty memory in the place of Windows'.

    extern "C" fn fetch(_: Stream, p: *const c_void, to: *mut c_void, frames: i32) -> c_int {
        if to.is_null() || frames <= 0 {
            return 0;
        }
        let (p, out) = unsafe { (&*(p as *const Player), std::slice::from_raw_parts_mut(to as *mut i16, frames as usize * 2)) };
        quietly((), || {
            p.ring.take(out, now());
            let loud = p.loudness.load(Relaxed).min(100) as i32;
            soften(out, p.was.swap(loud as u32, Relaxed) as i32, loud);
        });
        0 // go on
    }

    extern "C" fn failed(_: Stream, p: *const c_void, _: i32) {
        // Not to be closed on this thread.
        let p = unsafe { &*(p as *const Player) };
        p.broken.store(true, Release);
        wake(p.ring.turn());
    }

    /// Android's stream; it ends with this value.
    struct Open<'a>(&'a Player, Stream);
    impl Drop for Open<'_> {
        fn drop(&mut self) {
            unsafe {
                AAudioStream_requestStop(self.1);
                AAudioStream_close(self.1); // no call of `fetch` is running after this
            }
            self.0.ring.end();
        }
    }

    fn open(p: &Player) -> Result<Open<'_>, i32> {
        let check = |r: i32| if r < 0 { Err(r) } else { Ok(r) };
        let who = p as *const Player as *const c_void;
        unsafe {
            let mut b = null_mut();
            check(AAudio_createStreamBuilder(&mut b))?;
            AAudioStreamBuilder_setSampleRate(b, 48000);
            AAudioStreamBuilder_setChannelCount(b, 2);
            AAudioStreamBuilder_setFormat(b, I16);
            AAudioStreamBuilder_setPerformanceMode(b, LOW_LATENCY);
            choose(c"AAudioStreamBuilder_setUsage", b, MEDIA);
            choose(c"AAudioStreamBuilder_setContentType", b, MUSIC);
            AAudioStreamBuilder_setDataCallback(b, fetch, who);
            AAudioStreamBuilder_setErrorCallback(b, failed, who);
            let mut s = null_mut();
            let opened = check(AAudioStreamBuilder_openStream(b, &mut s));
            AAudioStreamBuilder_delete(b);
            opened?;
            let open = Open(p, s);
            // `fetch` counts on both.
            if AAudioStream_getFormat(s) != I16 || AAudioStream_getChannelCount(s) != 2 || AAudioStream_getSampleRate(s) != 48000 {
                return Err(-883); // AAUDIO_ERROR_INVALID_FORMAT
            }
            let burst = AAudioStream_getFramesPerBurst(s).clamp(1, FRAMES as i32 / 4);
            let buffer = AAudioStream_setBufferSizeInFrames(s, burst * 2);
            p.ring.begin(now(), buffer.max(0) as u32);
            check(AAudioStream_requestStart(s)).map(|_| open)
        }
    }

    fn play(p: &Player) {
        const REST: Duration = Duration::from_secs(3);
        const RETRY: Duration = Duration::from_secs(1);
        let mut stream: Option<Open> = None;
        let mut idle_since = Instant::now();
        while !p.ends.load(Acquire) {
            let seen = p.ring.turn().load(Acquire);
            if p.broken.swap(false, AcqRel) {
                if stream.take().is_some() {
                    log("the stream has ended; a new one");
                }
            }
            let plays = p.ring.running();
            if plays {
                idle_since = Instant::now();
            }
            let wanted = p.loudness.load(Relaxed) > 0 && (plays || (stream.is_some() && idle_since.elapsed() < REST));
            let mut most = plays.then_some(RETRY);
            match (&stream, wanted) {
                (None, true) => match open(p) {
                    Ok(s) => {
                        stream = Some(s);
                        p.state.store(1, Relaxed);
                        log("plays");
                    }
                    Err(e) => {
                        if p.state.swap(e, Relaxed) != e {
                            log(&format!("no stream: {}", text_of(e)));
                        }
                    }
                },
                (Some(_), false) => {
                    stream = None;
                    p.state.store(0, Relaxed);
                    log(&format!("rests; {} frames were missing so far", p.ring.missing()));
                }
                (Some(_), true) if !plays => most = Some(REST),
                _ => {}
            }
            wait(p.ring.turn(), seen, most);
        }
        p.state.store(0, Relaxed);
    }

    struct Handle {
        player: &'static Player,
        thread: std::thread::JoinHandle<()>,
    }

    /// `Speaker.open(fd): Long`: takes the descriptor; 0 if it is not the memory it should be.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Speaker_open(_: *mut c_void, _: *mut c_void, fd: c_int) -> i64 {
        let Some(memory) = map(fd, SIZE) else {
            log("no memory for sound");
            return 0;
        };
        let Some(ring) = Ring::new(memory as *const u8) else {
            unmap(memory, SIZE);
            log("the memory for sound is of another version");
            return 0;
        };
        let player: &'static Player = Box::leak(Box::new(Player { ring, memory, broken: AtomicBool::new(false), ends: AtomicBool::new(false), loudness: AtomicU32::new(100), was: AtomicU32::new(100), state: AtomicI32::new(0) }));
        match std::thread::Builder::new().name("sound".into()).spawn(move || quietly((), || play(player))) {
            Ok(thread) => Box::into_raw(Box::new(Handle { player, thread })) as i64,
            Err(_) => {
                unmap(memory, SIZE);
                0
            }
        }
    }

    /// `Speaker.close(speaker)`: returns when the stream is closed and Windows' memory given back.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Speaker_close(_: *mut c_void, _: *mut c_void, speaker: i64) {
        if speaker == 0 {
            return;
        }
        let Handle { player, thread } = *Box::from_raw(speaker as *mut Handle);
        player.ends.store(true, Release);
        while !thread.is_finished() {
            wake(player.ring.turn()); // again, if it was just about to wait
            std::thread::sleep(Duration::from_millis(1));
        }
        let _ = thread.join();
        player.ring.end();
        empty(player.memory, SIZE); // for a late call; nothing plays there
    }

    /// `Speaker.loudness(speaker, percent)`: 100 as Windows has it, less while another app is to be heard, 0 without a stream.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Speaker_loudness(_: *mut c_void, _: *mut c_void, speaker: i64, percent: c_int) {
        let Some(Handle { player: p, .. }) = (speaker as *const Handle).as_ref() else { return };
        p.loudness.store(percent.clamp(0, 100) as u32, Relaxed);
        wake(p.ring.turn());
    }

    /// `Speaker.state(speaker): Int`: 0 nothing plays, 1 it is heard, less than 0: Android gives no stream (AAUDIO_ERROR_*).
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Speaker_state(_: *mut c_void, _: *mut c_void, speaker: i64) -> c_int {
        (speaker as *const Handle).as_ref().map_or(0, |h| h.player.state.load(Relaxed))
    }
}
