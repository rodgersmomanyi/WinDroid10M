//! The filler's end of the memory that the kernel describes in kernel/driver/common/microphone.hpp: what the phone hears, for
//! Windows' programs that record. As in `ring` nothing that stands there is trusted: the one place in it that counts here is cut to
//! the ring's size.

use std::sync::atomic::{AtomicI16, AtomicU32, AtomicU64, Ordering::*};

pub const FRAMES: usize = 16384;
pub const SIZE: usize = RING_AT + FRAMES * 4;
const RING_AT: usize = 4096;
const HEAD: [u32; 4] = [0x43494D50, 1, 48000, FRAMES as u32];

#[repr(C, align(64))]
struct Reader {
    read: AtomicU64,
    running: AtomicU32,
    turn: AtomicU32,
}
#[repr(C, align(64))]
struct Writer {
    written: AtomicU64,
    written_at: AtomicU64,
    writer: AtomicU32,
}
#[repr(C)]
struct Shared {
    head: [AtomicU32; 4],
    reader: Reader,
    writer: Writer,
}
const _: () = assert!(std::mem::offset_of!(Shared, reader) == 64 && std::mem::offset_of!(Shared, writer) == 128 && size_of::<Shared>() <= RING_AT);

pub struct Ring(*const u8);
unsafe impl Send for Ring {}
unsafe impl Sync for Ring {}

impl Ring {
    /// # Safety
    /// `at` points to `SIZE` bytes, aligned to 64, that can be written and stay as long as this is used.
    pub unsafe fn new(at: *const u8) -> Option<Ring> {
        let r = Ring(at);
        (0..4).all(|i| r.shared().head[i].load(Relaxed) == HEAD[i]).then_some(r)
    }

    fn shared(&self) -> &Shared {
        unsafe { &*(self.0 as *const Shared) }
    }

    fn sample(&self, i: usize) -> &AtomicI16 {
        // Two samples for a frame. Atomic, because the other side may read at the same time.
        unsafe { &*(self.0.add(RING_AT) as *const AtomicI16).add(i % (FRAMES * 2)) }
    }

    /// Whether a program in Windows records.
    pub fn running(&self) -> bool {
        self.shared().reader.running.load(Acquire) != 0
    }

    /// Changes, and wakes those who wait on it with a futex, whenever a program begins or ends to record.
    pub fn turn(&self) -> &AtomicU32 {
        &self.shared().reader.turn
    }

    /// Puts in what was heard until `now` (CLOCK_BOOTTIME in ns). With one channel both sides of Windows' frames get it.
    pub fn put(&self, heard: &[i16], channels: usize, now: u64) {
        let w = &self.shared().writer;
        let channels = channels.max(1);
        let all = heard.len() / channels;
        let written = w.written.load(Relaxed);
        let skipped = all.saturating_sub(FRAMES);
        for (i, frame) in heard.chunks_exact(channels).enumerate().skip(skipped) {
            let at = (written.wrapping_add(i as u64) % FRAMES as u64) as usize * 2;
            self.sample(at).store(frame[0], Relaxed);
            self.sample(at + 1).store(frame[(channels - 1).min(1)], Relaxed);
        }
        w.written_at.store(now, Relaxed);
        w.written.store(written.wrapping_add(all as u64), Release);
        w.writer.store(1, Release);
    }

    /// Nobody listens any more: Windows' programs get silence.
    pub fn end(&self) {
        self.shared().writer.writer.store(0, Release);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[repr(align(64))]
    struct Memory(#[allow(dead_code)] [u8; SIZE]);

    fn ring() -> (Box<Memory>, Ring) {
        let m = Box::new(Memory([0; SIZE]));
        let r = Ring(m.0.as_ptr());
        for i in 0..4 {
            r.shared().head[i].store(HEAD[i], Relaxed);
        }
        let r = unsafe { Ring::new(r.0) }.unwrap();
        (m, r)
    }

    fn at(r: &Ring, i: usize) -> [i16; 2] {
        [r.sample(i * 2).load(Relaxed), r.sample(i * 2 + 1).load(Relaxed)]
    }

    #[test]
    fn frames_go_in_in_order_and_around_the_end() {
        let (_m, r) = ring();
        let w = &r.shared().writer;
        w.written.store(FRAMES as u64 - 1, Relaxed);
        r.put(&[1, -1, 2, -2, 3, -3], 2, 7);
        assert_eq!([at(&r, FRAMES - 1), at(&r, 0), at(&r, 1), at(&r, 2)], [[1, -1], [2, -2], [3, -3], [0, 0]]);
        assert_eq!((w.written.load(Relaxed), w.written_at.load(Relaxed), w.writer.load(Relaxed)), (FRAMES as u64 + 2, 7, 1));
        r.end();
        assert_eq!(w.writer.load(Relaxed), 0);
    }

    #[test]
    fn one_channel_is_for_both_ears() {
        let (_m, r) = ring();
        r.put(&[5, 6], 1, 1);
        assert_eq!([at(&r, 0), at(&r, 1), at(&r, 2)], [[5, 5], [6, 6], [0, 0]]);
        r.put(&[7, 8, 9, 10, 11, 12], 3, 1);
        assert_eq!([at(&r, 2), at(&r, 3)], [[7, 8], [10, 11]]);
    }

    #[test]
    fn nothing_that_stands_there_does_harm() {
        let (_m, r) = ring();
        let long: Vec<i16> = (0..(FRAMES + 100) * 2).map(|i| (i / 2) as i16).collect();
        for written in [0, 1, FRAMES as u64 - 1, u64::MAX, u64::MAX - 50] {
            r.shared().writer.written.store(written, Relaxed);
            r.put(&long, 2, 0);
            let last = (written.wrapping_add(FRAMES as u64 + 99) % FRAMES as u64) as usize;
            assert_eq!(at(&r, last), [FRAMES as i16 + 99; 2]);
        }
        r.put(&[], 2, 0);
        r.put(&[1], 2, 0);
        r.put(&[1], 0, 0);
    }

    #[test]
    fn other_memory_is_refused() {
        let (_m, r) = ring();
        r.shared().head[0].store(0x4B505350, Relaxed); // that for playing
        assert!(unsafe { Ring::new(r.0) }.is_none());
    }
}
