//! Gives the pictures of the phone's cameras to Windows.
//!
//! The app has Android's camera (Camera.kt). Each of its pictures is copied here, once, into the memory that the kernel
//! shares with it (`places`), from where our media source in the Windows program takes it. Nothing else is done with one.
//!
//! And the other way round for films: what Windows' programs want to see is decoded by Android (Films.kt), and `films` has that
//! memory: the coded pieces come out of it, the pictures go in. Films that they make are encoded (Recordings.kt), and there it is
//! the pictures that come out and the pieces that go in.

pub mod films;
pub mod places;
pub mod planes;

#[cfg(target_os = "android")]
#[allow(improper_ctypes_definitions)]
mod android {
    use super::films::{self, Films, Kind, Piece, Seat, State, Wake};
    use super::places::{Places, SIZE};
    use super::planes::{Planes, Range, Room};
    use std::ffi::{c_int, c_long, c_void};
    use std::ptr::{null, null_mut};
    use std::sync::atomic::{AtomicU32, Ordering::SeqCst};

    type Env = *mut *const [*const c_void; 233];
    /// Their numbers in JNI's table of functions, which never change.
    const GET_DIRECT_BUFFER_ADDRESS: usize = 230;
    const GET_DIRECT_BUFFER_CAPACITY: usize = 231;

    extern "C" {
        fn mmap(at: *mut c_void, n: usize, prot: c_int, flags: c_int, fd: c_int, from: i64) -> *mut c_void;
        fn munmap(at: *mut c_void, n: usize) -> c_int;
        fn madvise(at: *mut c_void, n: usize, what: c_int) -> c_int;
        fn lseek(fd: c_int, to: i64, from: c_int) -> i64;
        fn close(fd: c_int) -> c_int;
        fn fcntl(fd: c_int, what: c_int, ...) -> c_int;
        fn syscall(n: c_long, ...) -> c_long;
    }

    const FUTEX: c_long = 98;
    const REMOVE: c_int = 9; // MADV_REMOVE

    fn wake(who: &AtomicU32) {
        unsafe { syscall(FUTEX, who.as_ptr(), 1, i32::MAX, null_mut::<i64>(), null_mut::<u32>(), 0) };
    }

    /// Takes the descriptor; None if it is not memory of that size that stays as large as it is.
    unsafe fn map(fd: c_int, size: usize) -> Option<*mut u8> {
        // Memory that ends too early, now or later, would end the app with a signal.
        const GET_SEALS: c_int = 1034;
        const SHRINK: c_int = 2;
        let whole = lseek(fd, 0, 2) >= size as i64 && fcntl(fd, GET_SEALS) & (1 << 31 | SHRINK) == SHRINK;
        let memory = if whole { mmap(null_mut(), size, 3, 1, fd, 0) } else { usize::MAX as *mut c_void };
        close(fd);
        (memory as usize != usize::MAX).then_some(memory as *mut u8)
    }

    /// The bytes of a direct buffer.
    unsafe fn buffer(env: Env, b: *mut c_void) -> Option<(*mut u8, usize)> {
        let address: extern "system" fn(Env, *mut c_void) -> *mut u8 = std::mem::transmute((**env)[GET_DIRECT_BUFFER_ADDRESS]);
        let capacity: extern "system" fn(Env, *mut c_void) -> i64 = std::mem::transmute((**env)[GET_DIRECT_BUFFER_CAPACITY]);
        let (at, n) = (address(env, b), capacity(env, b));
        (!at.is_null() && n > 0).then_some((at, n as usize))
    }

    /// `Pictures.open(fd): Long`: takes the descriptor; 0 if it is not the memory it should be.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Pictures_open(_: Env, _: *mut c_void, fd: c_int) -> i64 {
        let Some(memory) = map(fd, SIZE) else { return 0 };
        if Places::new(memory).is_none() {
            munmap(memory as *mut c_void, SIZE);
            return 0;
        }
        memory as i64
    }

    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Pictures_close(_: Env, _: *mut c_void, memory: i64) {
        munmap(memory as *mut c_void, SIZE);
    }

    /// `Pictures.clear(memory)`: a stream is over, none of its pictures stays.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Pictures_clear(_: Env, _: *mut c_void, memory: i64) {
        let (at, n) = super::places::PICTURES;
        madvise((memory as usize + at) as *mut c_void, n, REMOVE);
    }

    /// `Pictures.put(memory, stream, ns, width, height, y, u, v, row of y, row of u and v, step of u and v, full): Boolean`:
    /// an Image in YUV_420_888. false if it does not hold what it says.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Pictures_put(
        env: Env, _: *mut c_void, memory: i64, stream: c_int, ns: i64, width: c_int, height: c_int, y: *mut c_void, u: *mut c_void, v: *mut c_void,
        y_row: c_int, uv_row: c_int, uv_step: c_int, full: u8,
    ) -> u8 {
        let plane = |b: *mut c_void| buffer(env, b).map(|(at, n)| std::slice::from_raw_parts(at as *const u8, n));
        let (Some(y), Some(u), Some(v)) = (plane(y), plane(u), plane(v)) else { return 0 };
        let range = if full != 0 { Range::Full } else { Range::Limited };
        let Some(planes) = Planes::new(width, height, y, u, v, y_row, uv_row, uv_step, range) else { return 0 };
        let Some(places) = Places::new(memory as *mut u8) else { return 0 };
        if !places.put(stream as u32, ns as u64 / 100, width as u32, height as u32, |to| planes.copy(to)) {
            return 0;
        }
        wake(places.turn());
        1
    }

    // ---- films ------------------------------------------------------------------------------

    /// `memory` is what Reel.open() gave, and is still open.
    unsafe fn films(memory: i64) -> Films {
        Films::new(memory as *mut u8).expect("the memory of the films")
    }
    unsafe fn seat<'a>(memory: i64, n: c_int) -> Seat<'a> {
        films(memory).seat(n as usize)
    }
    fn tell(w: Wake) {
        wake(w.0);
    }
    /// What the app waits on: a seat's, or with -1 the one for new films.
    unsafe fn turn<'a>(memory: i64, n: c_int) -> &'a AtomicU32 {
        if n < 0 { films(memory).turn() } else { seat(memory, n).turn() }
    }
    unsafe fn next(memory: i64, n: c_int) -> Option<Piece> {
        seat(memory, n).piece().ok().flatten()
    }

    /// `Reel.open(fd): Long`: takes the descriptor; 0 if it is not the memory it should be.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_open(_: Env, _: *mut c_void, fd: c_int) -> i64 {
        let Some(memory) = map(fd, films::SIZE) else { return 0 };
        if Films::new(memory).is_none() {
            munmap(memory as *mut c_void, films::SIZE);
            return 0;
        }
        memory as i64
    }

    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_close(_: Env, _: *mut c_void, memory: i64) {
        munmap(memory as *mut c_void, films::SIZE);
    }

    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_turn(_: Env, _: *mut c_void, memory: i64, n: c_int) -> c_int {
        turn(memory, n).load(SeqCst) as c_int
    }

    /// `Reel.sleep(memory, seat, turn, ms)`: until it is another turn, or the time is over.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_sleep(_: Env, _: *mut c_void, memory: i64, n: c_int, seen: c_int, ms: c_int) {
        let most = [ms as i64 / 1000, ms as i64 % 1000 * 1_000_000];
        syscall(FUTEX, turn(memory, n).as_ptr(), 0, seen, most.as_ptr(), null::<u32>(), 0);
    }

    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_wake(_: Env, _: *mut c_void, memory: i64, n: c_int) {
        turn(memory, n).fetch_add(1, SeqCst);
        wake(turn(memory, n));
    }

    /// `Reel.serve(memory, seat): Long`: a film that nobody serves yet is the caller's; its width and height, or 0.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_serve(_: Env, _: *mut c_void, memory: i64, n: c_int) -> i64 {
        seat(memory, n).serve().map_or(0, |(_, width, height)| (width as i64) << 32 | height as i64)
    }

    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_isBegun(_: Env, _: *mut c_void, memory: i64, n: c_int) -> u8 {
        seat(memory, n).is_begun() as u8
    }

    /// `Reel.film(memory, seat): Int`: the number of the film that has the seat now, 0 for none.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_film(_: Env, _: *mut c_void, memory: i64, n: c_int) -> c_int {
        seat(memory, n).film() as c_int
    }

    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_state(_: Env, _: *mut c_void, memory: i64, n: c_int, runs: u8) {
        tell(seat(memory, n).set(if runs != 0 { State::Runs } else { State::Failed }));
    }

    /// `Reel.leave(memory, seat)`: nothing of the film stays, and the seat is free.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_leave(_: Env, _: *mut c_void, memory: i64, n: c_int) {
        let s = seat(memory, n);
        let (at, bytes) = Seat::CONTENTS;
        madvise(s.begin().add(at) as *mut c_void, bytes, REMOVE);
        tell(s.leave());
    }

    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_epoch(_: Env, _: *mut c_void, memory: i64, n: c_int) -> c_int {
        seat(memory, n).epoch() as c_int
    }

    /// `Reel.piece(memory, seat): Int`: of which kind the next one is; -1: there is none, -2: it cannot be one.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_piece(_: Env, _: *mut c_void, memory: i64, n: c_int) -> c_int {
        match seat(memory, n).piece() {
            Ok(None) => -1,
            Err(()) => -2,
            Ok(Some(p)) => match p.kind {
                Kind::Head => 0,
                Kind::Data => 1,
                Kind::End => 2,
                Kind::Key => 3,
            },
        }
    }

    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_pieceEpoch(_: Env, _: *mut c_void, memory: i64, n: c_int) -> c_int {
        next(memory, n).map_or(0, |p| p.epoch as c_int)
    }

    /// In microseconds.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_pieceTime(_: Env, _: *mut c_void, memory: i64, n: c_int) -> i64 {
        next(memory, n).map_or(0, |p| p.time.div_euclid(10))
    }

    /// `Reel.read(memory, seat, buffer): Int`: takes the piece out of the ring; how many bytes it has, -1 if there is not so
    /// much room.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_read(env: Env, _: *mut c_void, memory: i64, n: c_int, to: *mut c_void) -> c_int {
        let (Some(p), Some((at, room))) = (next(memory, n), buffer(env, to)) else { return -1 };
        let s = seat(memory, n);
        if !s.read(&p, std::slice::from_raw_parts_mut(at, room)) {
            return -1;
        }
        tell(s.next(&p));
        p.bytes as c_int
    }

    /// The piece is not wanted.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_skip(_: Env, _: *mut c_void, memory: i64, n: c_int) {
        if let Some(p) = next(memory, n) {
            tell(seat(memory, n).next(&p));
        }
    }

    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_hasRoom(_: Env, _: *mut c_void, memory: i64, n: c_int) -> u8 {
        seat(memory, n).has_room() as u8
    }

    /// All pictures of the epoch are there: `end` of Windows' question has been reached. Only when there is room.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_finish(_: Env, _: *mut c_void, memory: i64, n: c_int, epoch: c_int) {
        if let Some(w) = seat(memory, n).put(epoch as u32, 0, 0, 0, |_| ()) {
            tell(w);
        }
    }

    /// `Reel.put(memory, seat, epoch, us, left, top, width, height, y, u, v, row of y, row of u and v, step of u and v): Boolean`:
    /// the part of an Image in YUV_420_888 that is to be seen. false if it does not hold what it says, or is too large.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_put(
        env: Env, _: *mut c_void, memory: i64, n: c_int, epoch: c_int, us: i64, left: c_int, top: c_int, width: c_int, height: c_int, y: *mut c_void, u: *mut c_void,
        v: *mut c_void, y_row: c_int, uv_row: c_int, uv_step: c_int,
    ) -> u8 {
        let plane = |b: *mut c_void| buffer(env, b).map(|(at, n)| std::slice::from_raw_parts(at as *const u8, n));
        let (Some(y), Some(u), Some(v)) = (plane(y), plane(u), plane(v)) else { return 0 };
        let Some(part) = films::part(left, top, width, height, y, u, v, y_row, uv_row, uv_step) else { return 0 };
        let s = seat(memory, n);
        let (epoch, time) = (epoch as u32, us.wrapping_mul(10));
        let done = if s.small() {
            let (width, height) = part.half();
            s.put(epoch, time, width as u32, height as u32, |to| part.copy_half(to))
        } else {
            s.put(epoch, time, width as u32, height as u32, |to| part.copy(to))
        };
        let Some(w) = done else { return 0 };
        tell(w);
        1
    }
    // ---- films that are being made ----------------------------------------------------------

    /// `Reel.order(memory, seat, n): Int`: what is to be done, and how; `Order` in video.hpp.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_order(_: Env, _: *mut c_void, memory: i64, n: c_int, which: c_int) -> c_int {
        if (0..films::ORDERS as c_int).contains(&which) { seat(memory, n).order(which as usize) as c_int } else { 0 }
    }

    /// `Reel.shot(memory, seat): Int`: 0 for a picture, 1 for one that a film is to be able to begin at, 2 for the end that
    /// Windows wants; -1: there is none, -2: it cannot be one.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_shot(_: Env, _: *mut c_void, memory: i64, n: c_int) -> c_int {
        match seat(memory, n).shot() {
            Ok(None) => -1,
            Err(()) => -2,
            Ok(Some(s)) if s.picture.is_none() => 2,
            Ok(Some(s)) => s.key as c_int,
        }
    }

    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_shotEpoch(_: Env, _: *mut c_void, memory: i64, n: c_int) -> c_int {
        seat(memory, n).shot().ok().flatten().map_or(0, |s| s.epoch as c_int)
    }

    /// In microseconds.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_shotTime(_: Env, _: *mut c_void, memory: i64, n: c_int) -> i64 {
        seat(memory, n).shot().ok().flatten().map_or(0, |s| s.time.div_euclid(10))
    }

    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_shotDone(_: Env, _: *mut c_void, memory: i64, n: c_int) {
        tell(seat(memory, n).shot_done());
    }

    /// `Reel.fill(memory, seat, y, u, v, row of y, row of u and v, step of u and v): Boolean`: the picture into an Image that can be
    /// written. false if it does not have so much room.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_fill(
        env: Env, _: *mut c_void, memory: i64, n: c_int, y: *mut c_void, u: *mut c_void, v: *mut c_void, y_row: c_int, uv_row: c_int, uv_step: c_int,
    ) -> u8 {
        let (Some(y), Some(u), Some(v)) = (buffer(env, y), buffer(env, u), buffer(env, v)) else { return 0 };
        let Some((width, height, from)) = seat(memory, n).shot().ok().flatten().and_then(|s| s.picture) else { return 0 };
        Room { y, u, v, y_row, uv_row, uv_step }.fill(width as usize, height as usize, from) as u8
    }

    /// `Reel.give(memory, seat, kind, epoch, us, buffer or null, from, bytes): Int`: a piece for Windows. 1, or 0 if there is no
    /// room for it now, or -1 if there never is.
    #[no_mangle]
    unsafe extern "system" fn Java_run_w10m_app_Reel_give(
        env: Env, _: *mut c_void, memory: i64, n: c_int, kind: c_int, epoch: c_int, us: i64, from: *mut c_void, at: c_int, bytes: c_int,
    ) -> c_int {
        let Some(kind) = [Kind::Head, Kind::Data, Kind::End, Kind::Key].get(kind as usize) else { return -1 };
        let data = if bytes == 0 {
            &[][..]
        } else {
            let Some((begin, room)) = buffer(env, from) else { return -1 };
            let all = std::slice::from_raw_parts(begin as *const u8, room);
            let Some(data) = all.get(at as usize..).and_then(|d| d.get(..bytes as usize)) else { return -1 };
            data
        };
        if data.len() > films::MOST_PIECE {
            return -1;
        }
        let Some(w) = seat(memory, n).give(*kind, epoch as u32, us.wrapping_mul(10), data) else { return 0 };
        tell(w);
        1
    }
}
