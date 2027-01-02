//! Opens the phone's microphone while a program in Windows records, and the app allows it (`Ear.listen`). Android shows its sign for
//! the microphone just as long. What is heard goes into the memory for Windows (`microphone`), and nowhere else.

use super::android::*;
use super::microphone::{Ring, SIZE};
use std::ffi::{c_int, c_void};
use std::ptr::null_mut;
use std::sync::atomic::{AtomicBool, AtomicI32, Ordering::*};
use std::time::Duration;

const INPUT: i32 = 1;
const GENERIC: i32 = 1;

struct Ear {
    ring: Ring,
    memory: *mut c_void,
    /// The stream has broken off.
    broken: AtomicBool,
    ends: AtomicBool,
    /// Windows' screen is seen, and the user allows the microphone.
    allowed: AtomicBool,
    channels: AtomicI32,
}
unsafe impl Send for Ear {}
unsafe impl Sync for Ear {}
// One lives on after each start of Windows, for the reasons given at `Player`.

extern "C" fn heard(_: Stream, e: *const c_void, from: *mut c_void, frames: i32) -> c_int {
    if from.is_null() || frames <= 0 {
        return 0;
    }
    let e = unsafe { &*(e as *const Ear) };
    quietly((), || {
        let channels = e.channels.load(Relaxed).max(1) as usize;
        // Closed for Windows at once, even if Android's stream takes a moment to end.
        if e.allowed.load(Relaxed) && !e.ends.load(Relaxed) {
            e.ring.put(unsafe { std::slice::from_raw_parts(from as *const i16, frames as usize * channels) }, channels, now());
        }
    });
    0 // go on
}

extern "C" fn failed(_: Stream, e: *const c_void, _: i32) {
    // Not to be closed on this thread.
    let e = unsafe { &*(e as *const Ear) };
    e.broken.store(true, Release);
    wake(e.ring.turn());
}

/// Android's stream; it ends with this value.
struct Open<'a>(&'a Ear, Stream);
impl Drop for Open<'_> {
    fn drop(&mut self) {
        unsafe {
            AAudioStream_requestStop(self.1);
            AAudioStream_close(self.1);
        }
        self.0.ring.end();
    }
}

fn open(e: &Ear) -> Result<Open<'_>, i32> {
    let check = |r: i32| if r < 0 { Err(r) } else { Ok(r) };
    let who = e as *const Ear as *const c_void;
    unsafe {
        let mut b = null_mut();
        check(AAudio_createStreamBuilder(&mut b))?;
        AAudioStreamBuilder_setDirection(b, INPUT);
        AAudioStreamBuilder_setSampleRate(b, 48000);
        AAudioStreamBuilder_setChannelCount(b, 2);
        AAudioStreamBuilder_setFormat(b, I16);
        choose(c"AAudioStreamBuilder_setInputPreset", b, GENERIC);
        AAudioStreamBuilder_setDataCallback(b, heard, who);
        AAudioStreamBuilder_setErrorCallback(b, failed, who);
        let mut s = null_mut();
        let opened = check(AAudioStreamBuilder_openStream(b, &mut s));
        AAudioStreamBuilder_delete(b);
        opened?;
        let open = Open(e, s);
        let channels = AAudioStream_getChannelCount(s);
        if AAudioStream_getFormat(s) != I16 || channels < 1 || AAudioStream_getSampleRate(s) != 48000 {
            return Err(-883); // AAUDIO_ERROR_INVALID_FORMAT
        }
        e.channels.store(channels, Relaxed); // `heard` counts on it
        check(AAudioStream_requestStart(s)).map(|_| open)
    }
}

fn listen(e: &Ear) {
    const RETRY: Duration = Duration::from_secs(1);
    let mut stream: Option<Open> = None;
    let mut last = 0;
    while !e.ends.load(Acquire) {
        let seen = e.ring.turn().load(Acquire);
        if e.broken.swap(false, AcqRel) && stream.take().is_some() {
            log("the microphone's stream has ended; a new one");
        }
        let records = e.ring.running();
        match (&stream, records && e.allowed.load(Acquire)) {
            (None, true) => match open(e) {
                Ok(s) => {
                    stream = Some(s);
                    last = 0;
                    log(&format!("the microphone is open, {} channels", e.channels.load(Relaxed)));
                }
                Err(r) => {
                    if last != r {
                        log(&format!("no microphone: {}", text_of(r)));
                    }
                    last = r;
                }
            },
            (Some(_), false) => {
                stream = None;
                log("the microphone is closed");
            }
            _ => {}
        }
        // Not for ever while a program records: a call from the app may come just before this waits.
        wait(e.ring.turn(), seen, records.then_some(RETRY));
    }
}

struct Handle {
    ear: &'static Ear,
    thread: std::thread::JoinHandle<()>,
}

/// `Ear.open(fd): Long`: takes the descriptor; 0 if it is not the memory it should be.
#[no_mangle]
unsafe extern "system" fn Java_run_w10m_app_Ear_open(_: *mut c_void, _: *mut c_void, fd: c_int) -> i64 {
    let Some(memory) = map(fd, SIZE) else {
        log("no memory for the microphone");
        return 0;
    };
    let Some(ring) = Ring::new(memory as *const u8) else {
        unmap(memory, SIZE);
        log("the memory for the microphone is of another version");
        return 0;
    };
    let ear: &'static Ear = Box::leak(Box::new(Ear { ring, memory, broken: AtomicBool::new(false), ends: AtomicBool::new(false), allowed: AtomicBool::new(false), channels: AtomicI32::new(1) }));
    match std::thread::Builder::new().name("microphone".into()).spawn(move || quietly((), || listen(ear))) {
        Ok(thread) => Box::into_raw(Box::new(Handle { ear, thread })) as i64,
        Err(_) => {
            unmap(memory, SIZE);
            0
        }
    }
}

/// `Ear.close(ear)`: returns when the microphone is closed and Windows' memory given back.
#[no_mangle]
unsafe extern "system" fn Java_run_w10m_app_Ear_close(_: *mut c_void, _: *mut c_void, ear: i64) {
    if ear == 0 {
        return;
    }
    let Handle { ear, thread } = *Box::from_raw(ear as *mut Handle);
    ear.ends.store(true, Release);
    while !thread.is_finished() {
        wake(ear.ring.turn()); // again, if it was just about to wait
        std::thread::sleep(Duration::from_millis(1));
    }
    let _ = thread.join();
    ear.ring.end();
    empty(ear.memory, SIZE); // for a late call
}

/// `Ear.listen(ear, yes)`: whether the microphone may be open while a program records.
#[no_mangle]
unsafe extern "system" fn Java_run_w10m_app_Ear_listen(_: *mut c_void, _: *mut c_void, ear: i64, yes: u8) {
    let Some(Handle { ear, .. }) = (ear as *const Handle).as_ref() else { return };
    ear.allowed.store(yes != 0, Release);
    wake(ear.ring.turn());
}
