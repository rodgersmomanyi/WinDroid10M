//! The app's end of the memory with films: kernel/driver/common/video.hpp has the same in C++, and says how it is used.
//!
//! What stands there comes from the kernel and, in the pieces, out of files. Every number is looked at before it is used.

use super::planes::{Planes, Range};
use std::sync::atomic::{AtomicU32, AtomicU64, Ordering::*};

const MAGIC: u32 = 0x4449_5650;
const VERSION: u32 = 2;
pub const SEATS: usize = 8;
const SEAT: usize = 64 << 20;
const SEATS_AT: usize = 4096;
pub const SIZE: usize = SEATS_AT + SEATS * SEAT;
const RING_AT: usize = 4096;
const RING: usize = 4 << 20;
const PICTURES_AT: usize = RING_AT + RING;
const PLACES: u64 = 4;
const MOST_PLACE: usize = 14 << 20;
const PIECE: usize = 24;

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum State {
    Runs = 1,
    Failed = 2,
}
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Kind {
    Head,
    Data,
    End,
    Key,
}
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Piece {
    pub kind: Kind,
    pub bytes: usize,
    pub epoch: u32,
    pub time: i64,
}

#[repr(C)]
struct Picture {
    time: AtomicU64,
    width: AtomicU32,
    height: AtomicU32,
    epoch: AtomicU32,
    key: AtomicU32,
    reserved: [u32; 2],
}
#[repr(C, align(64))]
struct Windows {
    film: AtomicU32,
    width: AtomicU32,
    height: AtomicU32,
    place: AtomicU32,
    pid: AtomicU32,
    epoch: AtomicU32,
    turn: AtomicU32,
    small: AtomicU32,
    fed: AtomicU64,
    taken: AtomicU64,
}
#[repr(C, align(64))]
struct App {
    serves: AtomicU32,
    state: AtomicU32,
    back: AtomicU32,
    reserved: u32,
    eaten: AtomicU64,
    given: AtomicU64,
}
#[repr(C)]
struct Shared {
    windows: Windows,
    app: App,
    pictures: [Picture; PLACES as usize],
    order: [AtomicU32; 8],
}
#[repr(C)]
struct Head {
    head: [AtomicU32; 4],
    last: AtomicU32,
    turn: AtomicU32,
}
const _: () = {
    assert!(size_of::<Picture>() == 32);
    assert!(std::mem::offset_of!(Windows, fed) == 32);
    assert!(std::mem::offset_of!(Shared, app) == 64);
    assert!(std::mem::offset_of!(App, eaten) == 16);
    assert!(std::mem::offset_of!(Shared, pictures) == 128);
    assert!(std::mem::offset_of!(Shared, order) == 256);
    assert!(size_of::<Shared>() <= RING_AT && PICTURES_AT + PLACES as usize * MOST_PLACE <= SEAT);
};

/// The numbers of what is to be done, in Seat::order().
pub const JOB: usize = 0;
pub const ORDERS: usize = 8;

/// A picture to be encoded, with its size, or the end that Windows has asked for.
pub struct Shot<'a> {
    pub picture: Option<(u32, u32, &'a [u8])>,
    pub epoch: u32,
    pub time: i64,
    pub key: bool,
}

/// A futex that the other side waits on: it is to be woken after one of these has changed it.
#[must_use]
pub struct Wake<'a>(pub &'a AtomicU32);

#[derive(Clone, Copy)]
pub struct Films(*mut u8);

impl Films {
    /// # Safety
    /// `memory` is the beginning of SIZE bytes that stay, and are shared with others.
    pub unsafe fn new(memory: *mut u8) -> Option<Films> {
        let f = Films(memory);
        let right = [MAGIC, VERSION, SEATS as u32, SEAT as u32];
        (0..4).all(|i| f.head().head[i].load(Relaxed) == right[i]).then_some(f)
    }
    fn head(&self) -> &Head {
        unsafe { &*(self.0 as *const Head) }
    }
    /// Changes whenever a film has got a seat.
    pub fn turn<'a>(self) -> &'a AtomicU32 {
        unsafe { &(*(self.0 as *const Head)).turn }
    }
    pub fn seat<'a>(self, n: usize) -> Seat<'a> {
        assert!(n < SEATS);
        let at = unsafe { self.0.add(SEATS_AT + n * SEAT) };
        Seat { shared: unsafe { &*(at as *const Shared) }, at }
    }
}

pub struct Seat<'a> {
    shared: &'a Shared,
    at: *mut u8,
}

impl<'a> Seat<'a> {
    /// The bytes behind the numbers, from the beginning of the seat.
    pub const CONTENTS: (usize, usize) = (RING_AT, SEAT - RING_AT);

    pub fn begin(&self) -> *mut u8 {
        self.at
    }
    /// A film that nobody serves yet: from now on the caller does. Its number, width and height.
    pub fn serve(&self) -> Option<(u32, u32, u32)> {
        let (w, a) = (&self.shared.windows, &self.shared.app);
        let film = w.film.load(Acquire);
        if film == 0 || a.serves.load(Relaxed) != 0 {
            return None;
        }
        a.serves.store(film, Release);
        Some((film, w.width.load(Relaxed), w.height.load(Relaxed)))
    }
    /// Whether an app has begun with this film before, and is gone: nobody knows what its decoder had already.
    pub fn is_begun(&self) -> bool {
        self.shared.app.state.load(Relaxed) != 0 || self.shared.app.eaten.load(Relaxed) != 0
    }
    pub fn film(&self) -> u32 {
        self.shared.windows.film.load(Acquire)
    }
    /// The seat is free for another film.
    pub fn leave(&self) -> Wake<'a> {
        self.shared.app.serves.store(0, Release);
        self.back()
    }
    pub fn set(&self, state: State) -> Wake<'a> {
        self.shared.app.state.store(state as u32, Release);
        self.back()
    }
    pub fn epoch(&self) -> u32 {
        self.shared.windows.epoch.load(Acquire)
    }
    /// Changes when there is something for the app: a piece, room for a picture, a jump, the end.
    pub fn turn(&self) -> &'a AtomicU32 {
        &self.shared.windows.turn
    }
    fn back(&self) -> Wake<'a> {
        self.shared.app.back.fetch_add(1, SeqCst);
        Wake(&self.shared.app.back)
    }

    fn copy_out(&self, from: u64, to: &mut [u8]) {
        let begin = (from % RING as u64) as usize;
        let first = to.len().min(RING - begin);
        unsafe {
            let ring = self.at.add(RING_AT);
            std::ptr::copy_nonoverlapping(ring.add(begin), to.as_mut_ptr(), first);
            std::ptr::copy_nonoverlapping(ring, to.as_mut_ptr().add(first), to.len() - first);
        }
    }
    /// The next piece, which stays there. Err: what stands there cannot be one.
    pub fn piece(&self) -> Result<Option<Piece>, ()> {
        let eaten = self.shared.app.eaten.load(Relaxed);
        let there = self.shared.windows.fed.load(Acquire).wrapping_sub(eaten);
        if there == 0 {
            return Ok(None);
        }
        let mut h = [0u8; PIECE];
        self.copy_out(eaten, &mut h);
        let word = |i: usize| u32::from_le_bytes(h[i..i + 4].try_into().unwrap());
        let kind = [Kind::Head, Kind::Data, Kind::End, Kind::Key].get(word(4) as usize).copied().ok_or(())?;
        let p = Piece { kind, bytes: word(0) as usize, epoch: word(8), time: i64::from_le_bytes(h[16..24].try_into().unwrap()) };
        (there <= RING as u64 && whole(p.bytes) <= there).then_some(Some(p)).ok_or(())
    }
    /// Copies what is in the piece that piece() has shown. false: `to` is too small.
    pub fn read(&self, p: &Piece, to: &mut [u8]) -> bool {
        let Some(to) = to.get_mut(..p.bytes) else { return false };
        self.copy_out(self.shared.app.eaten.load(Relaxed) + PIECE as u64, to);
        true
    }
    /// The piece is done with.
    pub fn next(&self, p: &Piece) -> Wake<'a> {
        self.shared.app.eaten.fetch_add(whole(p.bytes), Release);
        self.back()
    }

    /// Whether Windows wants the pictures in half the width and height.
    pub fn small(&self) -> bool {
        self.shared.windows.small.load(Relaxed) != 0
    }

    /// Whether there is a place for a picture.
    pub fn has_room(&self) -> bool {
        self.shared.app.given.load(Relaxed).wrapping_sub(self.shared.windows.taken.load(Acquire)) < PLACES
    }
    /// The next picture, into a place that is free (`has_room`). None if it is too large for one.
    pub fn put(&self, epoch: u32, time: i64, width: u32, height: u32, fill: impl FnOnce(&mut [u8])) -> Option<Wake<'a>> {
        let place = self.shared.windows.place.load(Relaxed) as usize;
        let bytes = width as usize * height as usize * 3 / 2;
        if bytes > place || place > MOST_PLACE || !self.has_room() {
            return None;
        }
        let number = self.shared.app.given.load(Relaxed) + 1;
        let n = (number % PLACES) as usize;
        fill(unsafe { std::slice::from_raw_parts_mut(self.at.add(PICTURES_AT + n * place), bytes) });
        let p = &self.shared.pictures[n];
        p.time.store(time as u64, Relaxed);
        p.width.store(width, Relaxed);
        p.height.store(height, Relaxed);
        p.epoch.store(epoch, Relaxed);
        self.shared.app.given.store(number, Release);
        Some(self.back())
    }
}

/// A film that is being made: the pictures come from Windows, and the pieces go there.
impl<'a> Seat<'a> {
    /// What is to be done, and how: `Order` in video.hpp. The first number is not 0 if the film is to be made.
    pub fn order(&self, n: usize) -> u32 {
        self.shared.order[n].load(Relaxed)
    }
    /// The next picture, which stays there. Err: it does not have the size of the film.
    pub fn shot(&self) -> Result<Option<Shot<'a>>, ()> {
        let (w, a) = (&self.shared.windows, &self.shared.app);
        let eaten = a.eaten.load(Relaxed);
        if w.fed.load(Acquire) == eaten {
            return Ok(None);
        }
        let n = ((eaten + 1) % PLACES) as usize;
        let p = &self.shared.pictures[n];
        let (width, height) = (p.width.load(Relaxed), p.height.load(Relaxed));
        let picture = if width == 0 {
            None
        } else {
            let place = w.place.load(Relaxed) as usize;
            let bytes = (width as usize).saturating_mul(height as usize) / 2 * 3;
            if (width, height) != (w.width.load(Relaxed), w.height.load(Relaxed)) || bytes > place || place > MOST_PLACE {
                return Err(());
            }
            Some((width, height, unsafe { std::slice::from_raw_parts(self.at.add(PICTURES_AT + n * place), bytes) }))
        };
        Ok(Some(Shot { picture, epoch: p.epoch.load(Relaxed), time: p.time.load(Relaxed) as i64, key: p.key.load(Relaxed) != 0 }))
    }
    /// The picture is done with.
    pub fn shot_done(&self) -> Wake<'a> {
        self.shared.app.eaten.fetch_add(1, Release);
        self.back()
    }
    fn copy_in(&self, to: u64, from: &[u8]) {
        let begin = (to % RING as u64) as usize;
        let first = from.len().min(RING - begin);
        unsafe {
            let ring = self.at.add(RING_AT);
            std::ptr::copy_nonoverlapping(from.as_ptr(), ring.add(begin), first);
            std::ptr::copy_nonoverlapping(from.as_ptr().add(first), ring, from.len() - first);
        }
    }
    /// A piece for Windows. None if there is no room for it now.
    pub fn give(&self, kind: Kind, epoch: u32, time: i64, data: &[u8]) -> Option<Wake<'a>> {
        let given = self.shared.app.given.load(Relaxed);
        let waits = given.wrapping_sub(self.shared.windows.taken.load(Acquire));
        if waits.saturating_add(whole(data.len())) > RING as u64 {
            return None;
        }
        let mut head = [0u8; PIECE];
        for (to, v) in head.chunks_exact_mut(4).zip([data.len() as u32, kind as u32, epoch, 0]) {
            to.copy_from_slice(&v.to_le_bytes());
        }
        head[16..].copy_from_slice(&time.to_le_bytes());
        self.copy_in(given, &head);
        self.copy_in(given + PIECE as u64, data);
        self.shared.app.given.store(given + whole(data.len()), Release);
        Some(self.back())
    }
}

/// The largest piece that can ever have room.
pub const MOST_PIECE: usize = RING - PIECE;

fn whole(bytes: usize) -> u64 {
    (bytes as u64 + PIECE as u64 + 7) & !7
}

/// The part of a decoder's picture that is to be seen. Its first sample has to be one with a colour of its own.
#[allow(clippy::too_many_arguments)]
pub fn part<'a>(
    left: i32, top: i32, width: i32, height: i32, y: &'a [u8], u: &'a [u8], v: &'a [u8], y_row: i32, uv_row: i32, uv_step: i32,
) -> Option<Planes<'a>> {
    let place = |n: i32| usize::try_from(n).ok().filter(|n| *n <= 65536);
    let (l, t, yr, cr, cs) = (place(left)?, place(top)?, place(y_row)?, place(uv_row)?, place(uv_step)?);
    if l % 2 != 0 || t % 2 != 0 {
        return None;
    }
    let colour = t / 2 * cr + l / 2 * cs;
    Planes::new(width, height, y.get(t * yr + l..)?, u.get(colour..)?, v.get(colour..)?, y_row, uv_row, uv_step, Range::Limited)
}

#[cfg(test)]
mod tests {
    use super::*;

    struct Memory(*mut u8);
    const LAYOUT: std::alloc::Layout = match std::alloc::Layout::from_size_align(SIZE, 4096) {
        Ok(l) => l,
        Err(_) => panic!(),
    };
    impl Memory {
        fn new() -> Memory {
            let at = unsafe { std::alloc::alloc_zeroed(LAYOUT) };
            assert!(!at.is_null() && unsafe { Films::new(at) }.is_none());
            unsafe { (at as *mut [u32; 4]).write([MAGIC, VERSION, SEATS as u32, SEAT as u32]) };
            Memory(at)
        }
    }
    impl Drop for Memory {
        fn drop(&mut self) {
            unsafe { std::alloc::dealloc(self.0, LAYOUT) }
        }
    }
    /// As the kernel does it.
    fn feed(s: &Seat, kind: u32, epoch: u32, time: i64, data: &[u8]) -> bool {
        let w = &s.shared.windows;
        let at = w.fed.load(Relaxed);
        if at + whole(data.len()) - s.shared.app.eaten.load(Relaxed) > RING as u64 {
            return false;
        }
        let mut all = Vec::new();
        for v in [data.len() as u32, kind, epoch, 0] {
            all.extend(v.to_le_bytes());
        }
        all.extend(time.to_le_bytes());
        all.extend(data);
        for (i, b) in all.iter().enumerate() {
            unsafe { s.at.add(RING_AT + ((at as usize + i) % RING)).write(*b) };
        }
        w.fed.store(at + whole(data.len()), Release);
        true
    }

    #[test]
    fn a_film() {
        let m = Memory::new();
        let films = unsafe { Films::new(m.0) }.unwrap();
        let s = films.seat(2);
        assert!(s.serve().is_none());
        let w = &s.shared.windows;
        w.width.store(64, Relaxed);
        w.height.store(48, Relaxed);
        w.place.store(8192, Relaxed);
        w.film.store(7, Release);
        assert_eq!(s.serve(), Some((7, 64, 48)));
        assert!(s.serve().is_none() && !s.is_begun());
        assert_eq!(s.piece(), Ok(None));

        // Pieces of many sizes, several times around the ring.
        let mut to = vec![0u8; 1 << 20];
        let (mut put, mut got) = (0usize, 0usize);
        let size = |n: usize| n * 7919 % 700_001 + 1;
        while got < 60 {
            while put < 60 && feed(&s, 1, 3, -(put as i64), &vec![put as u8; size(put)]) {
                put += 1;
            }
            let p = s.piece().unwrap().unwrap();
            assert_eq!(p, Piece { kind: Kind::Data, bytes: size(got), epoch: 3, time: -(got as i64) });
            assert!(!s.read(&p, &mut to[..size(got) - 1]) && s.read(&p, &mut to));
            assert!(to[..size(got)].iter().all(|b| *b == got as u8));
            let _ = s.next(&p);
            got += 1;
        }
        assert!(s.is_begun() && s.piece() == Ok(None));
        assert!(feed(&s, 2, 3, 0, &[]));
        assert_eq!(s.piece().unwrap().unwrap().kind, Kind::End);

        // Pictures wait until they have been taken.
        for n in 1..=4u8 {
            assert!(s.has_room() && s.put(3, n as i64, 64, 48, |to| to.fill(n)).is_some());
        }
        assert!(!s.has_room() && s.put(3, 5, 64, 48, |_| panic!("no place")).is_none());
        w.taken.store(1, Release);
        assert!(s.put(3, 5, 128, 48, |_| panic!("too large")).is_none());
        assert!(s.put(3, 5, 0, 0, |to| assert!(to.is_empty())).is_some());
        assert_eq!(s.shared.pictures[1].width.load(Relaxed), 0);
        assert_eq!(unsafe { s.at.add(PICTURES_AT + 2 * 8192 + 64 * 48 * 3 / 2 - 1).read() }, 2);
        let _ = s.leave();
        assert!(s.serve().is_some() && s.is_begun());
    }

    /// Windows' side of a film that is being made.
    #[test]
    fn a_film_that_is_made() {
        let m = Memory::new();
        let films = unsafe { Films::new(m.0) }.unwrap();
        let s = films.seat(1);
        let (w, a) = (&s.shared.windows, &s.shared.app);
        w.width.store(64, Relaxed);
        w.height.store(48, Relaxed);
        w.place.store(8192, Relaxed);
        s.shared.order[JOB].store(1, Relaxed);
        assert!(s.order(JOB) == 1 && s.shot().unwrap().is_none());
        let picture = |number: u64, width: u32, key: u32| {
            let n = (number % PLACES) as usize;
            unsafe { std::slice::from_raw_parts_mut(s.at.add(PICTURES_AT + n * 8192), 64 * 48 * 3 / 2).fill(number as u8) };
            let p = &s.shared.pictures[n];
            p.width.store(width, Relaxed);
            p.height.store(if width == 0 { 0 } else { 48 }, Relaxed);
            p.time.store(number * 400, Relaxed);
            p.key.store(key, Relaxed);
            w.fed.store(number, Release);
        };
        for n in 1..=6 {
            picture(n, 64, (n == 5) as u32);
            let p = s.shot().unwrap().unwrap();
            let (width, height, bytes) = p.picture.unwrap();
            assert_eq!((width, height, bytes.len(), p.time, p.key), (64, 48, 64 * 48 * 3 / 2, n as i64 * 400, n == 5));
            assert!(bytes.iter().all(|b| *b == n as u8));
            let _ = s.shot_done();
        }
        picture(7, 0, 0);
        assert!(s.shot().unwrap().unwrap().picture.is_none());
        let _ = s.shot_done();
        picture(8, 128, 0);
        assert!(s.shot().is_err());

        // Pieces of many sizes, several times around the ring; Windows reads them as the app does the other way round.
        let size = |n: usize| n * 7919 % 700_001;
        let (mut put, mut got) = (0usize, 0usize);
        while got < 60 {
            while put < 60 && s.give(Kind::Key, 3, -(put as i64), &vec![put as u8; size(put)]).is_some() {
                put += 1;
            }
            let at = w.taken.load(Relaxed);
            let mut all = vec![0u8; PIECE + size(got)];
            s.copy_out(at, &mut all);
            assert_eq!(all[..16], [(size(got) as u32).to_le_bytes(), 3u32.to_le_bytes(), 3u32.to_le_bytes(), [0; 4]].concat());
            assert_eq!(all[16..24], (-(got as i64)).to_le_bytes());
            assert!(all[24..].iter().all(|b| *b == got as u8));
            w.taken.store(at + whole(size(got)), Release);
            got += 1;
        }
        assert_eq!(w.taken.load(Relaxed), a.given.load(Relaxed));
        assert!(s.give(Kind::Data, 3, 0, &vec![0; MOST_PIECE + 1]).is_none() && s.give(Kind::Data, 3, 0, &vec![0; MOST_PIECE]).is_some());
        assert!(s.give(Kind::End, 3, 0, &[]).is_none());
    }

    #[test]
    fn nonsense_in_the_ring() {
        let m = Memory::new();
        let films = unsafe { Films::new(m.0) }.unwrap();
        for (seat, (kind, bytes, fed)) in [(4u32, 8u32, 32u64), (1, 9, 32), (1, u32::MAX, 32), (1, 8, 1 << 40)].into_iter().enumerate() {
            let s = films.seat(seat);
            unsafe { (s.at.add(RING_AT) as *mut [u32; 2]).write([bytes, kind]) };
            s.shared.windows.fed.store(fed, Release);
            assert_eq!(s.piece(), Err(()), "{kind} {bytes} {fed}");
        }
    }

    /// 1080 lines are coded as 1088, and some files cut off something at the left and above as well.
    #[test]
    fn what_is_to_be_seen() {
        let (row, lines) = (80usize, 64usize);
        let y: Vec<u8> = (0..row * lines).map(|i| (i % row + i / row * 3) as u8).collect();
        let uv: Vec<u8> = (0..row * lines / 2).map(|i| (i % row + i / row * 5) as u8).collect();
        let (left, top, w, h) = (6usize, 4usize, 64usize, 48usize);
        let mut to = vec![0u8; w * h * 3 / 2];
        part(left as i32, top as i32, w as i32, h as i32, &y, &uv, &uv[1..], row as i32, row as i32, 2).unwrap().copy(&mut to);
        for line in 0..h {
            assert_eq!(to[line * w..][..w], y[(line + top) * row + left..][..w]);
        }
        for line in 0..h / 2 {
            assert_eq!(to[(h + line) * w..][..w], uv[(line + top / 2) * row + left..][..w]);
        }
        assert!(part(0, 18, 64, 48, &y, &uv, &uv[1..], row as i32, row as i32, 2).is_none());
        assert!(part(1, 0, 64, 48, &y, &uv, &uv[1..], row as i32, row as i32, 2).is_none());
        assert!(part(-2, 0, 64, 48, &y, &uv, &uv[1..], row as i32, row as i32, 2).is_none());
        assert!(part(0, 60000, 64, 48, &y, &uv, &uv[1..], row as i32, row as i32, 2).is_none());
    }
}
