//! Android's YUV_420_888: three planes, of which the second and third may lie in each other in either order, or apart.
//! Rows may have a gap at the end, but the last one need not have it: nothing is read beyond the last sample.

/// Which values are black and white: 0 and 255, as Android's cameras mostly have it, or 16 and 235, as Windows wants it.
#[derive(Clone, Copy, PartialEq)]
pub enum Range {
    Full,
    Limited,
}

pub struct Planes<'a> {
    width: usize,
    height: usize,
    y: &'a [u8],
    u: &'a [u8],
    v: &'a [u8],
    y_row: usize,
    uv_row: usize,
    uv_step: usize,
    range: Range,
}

impl<'a> Planes<'a> {
    #[allow(clippy::too_many_arguments)]
    pub fn new(width: i32, height: i32, y: &'a [u8], u: &'a [u8], v: &'a [u8], y_row: i32, uv_row: i32, uv_step: i32, range: Range) -> Option<Planes<'a>> {
        let size = |n: i32| usize::try_from(n).ok().filter(|n| (2..=16384).contains(n) && n % 2 == 0);
        let row = |n: i32| usize::try_from(n).ok().filter(|n| *n <= 65536);
        let (width, height, y_row, uv_row) = (size(width)?, size(height)?, row(y_row)?, row(uv_row)?);
        let uv_step = usize::try_from(uv_step).ok().filter(|n| *n == 1 || *n == 2)?;
        let uv_used = (width / 2 - 1) * uv_step + 1;
        let whole = y_row >= width && uv_row >= uv_used && y.len() >= y_row * (height - 1) + width && u.len().min(v.len()) >= uv_row * (height / 2 - 1) + uv_used;
        whole.then_some(Planes { width, height, y, u, v, y_row, uv_row, uv_step, range })
    }

    /// As NV12 without gaps, in the limited range. `to` has width * height * 3 / 2 bytes.
    pub fn copy(&self, to: &mut [u8]) {
        let (light, colour) = to.split_at_mut(self.width * self.height);
        for (row, to) in light.chunks_exact_mut(self.width).enumerate() {
            let from = &self.y[row * self.y_row..][..self.width];
            match self.range {
                Range::Limited => to.copy_from_slice(from),
                Range::Full => to.iter_mut().zip(from).for_each(|(t, f)| *t = light_limited(*f)),
            }
        }
        for (row, to) in colour.chunks_exact_mut(self.width).enumerate() {
            let used = (self.width / 2 - 1) * self.uv_step + 1;
            let (u, v) = (&self.u[row * self.uv_row..][..used], &self.v[row * self.uv_row..][..used]);
            let limited = self.range == Range::Limited;
            // Each of the four cases by itself, so that the compiler makes good loops of them.
            match (self.uv_step, limited) {
                (1, true) => to.chunks_exact_mut(2).zip(u).zip(v).for_each(|((t, u), v)| (t[0], t[1]) = (*u, *v)),
                (1, false) => to.chunks_exact_mut(2).zip(u).zip(v).for_each(|((t, u), v)| (t[0], t[1]) = (colour_limited(*u), colour_limited(*v))),
                (_, limited) => {
                    let n = self.width / 2 - 1;
                    let (most, last) = to.split_at_mut(n * 2);
                    let pairs = most.chunks_exact_mut(2).zip(u.chunks_exact(2)).zip(v.chunks_exact(2));
                    if limited {
                        pairs.for_each(|((t, u), v)| (t[0], t[1]) = (u[0], v[0]));
                        (last[0], last[1]) = (u[n * 2], v[n * 2]);
                    } else {
                        pairs.for_each(|((t, u), v)| (t[0], t[1]) = (colour_limited(u[0]), colour_limited(v[0])));
                        (last[0], last[1]) = (colour_limited(u[n * 2]), colour_limited(v[n * 2]));
                    }
                }
            }
        }
    }
}

impl Planes<'_> {
    /// The size of what copy_half() gives: both even, as NV12 wants it.
    pub fn half(&self) -> (usize, usize) {
        (self.width / 4 * 2, self.height / 4 * 2)
    }

    /// As NV12 with half the width and height: each sample is the mean of four. The range stays as it is.
    pub fn copy_half(&self, to: &mut [u8]) {
        let (width, height) = self.half();
        let (light, colour) = to.split_at_mut(width * height);
        let mean = |a: u8, b: u8, c: u8, d: u8| ((a as u16 + b as u16 + c as u16 + d as u16 + 2) >> 2) as u8;
        for (row, to) in light.chunks_exact_mut(width).enumerate() {
            let line = |n: usize| self.y[n * self.y_row..][..width * 2].chunks_exact(2);
            to.iter_mut().zip(line(row * 2)).zip(line(row * 2 + 1)).for_each(|((t, a), b)| *t = mean(a[0], a[1], b[0], b[1]));
        }
        // Of `width / 2` samples of each colour in a row the second of the last pair ends the plane: nothing behind it is read.
        let (pairs, step) = (width / 2, self.uv_step);
        for (row, to) in colour.chunks_exact_mut(width).enumerate() {
            for (plane, first) in [(self.u, 0), (self.v, 1)] {
                let used = (pairs * 2 - 1) * step + 1;
                let (a, b) = (&plane[row * 2 * self.uv_row..][..used], &plane[(row * 2 + 1) * self.uv_row..][..used]);
                for (n, t) in to.chunks_exact_mut(2).enumerate() {
                    let (l, r) = (n * 2 * step, (n * 2 + 1) * step);
                    t[first] = mean(a[l], a[r], b[l], b[r]);
                }
            }
        }
    }
}

/// The same three planes the other way round: where an encoder of Android wants a picture. The second and third may lie in each
/// other, so they cannot be slices.
pub struct Room {
    pub y: (*mut u8, usize),
    pub u: (*mut u8, usize),
    pub v: (*mut u8, usize),
    pub y_row: i32,
    pub uv_row: i32,
    pub uv_step: i32,
}

impl Room {
    /// From NV12 without gaps, as copy() makes it. false if there is not so much room.
    ///
    /// # Safety
    /// The planes are memory that nobody else uses, as large as they say.
    pub unsafe fn fill(&self, width: usize, height: usize, from: &[u8]) -> bool {
        let number = |n: i32| usize::try_from(n).ok().filter(|n| *n <= 65536);
        let (Some(y_row), Some(uv_row), Some(step)) = (number(self.y_row), number(self.uv_row), number(self.uv_step)) else { return false };
        if width < 2 || height < 2 || width % 2 != 0 || height % 2 != 0 || from.len() != width * height * 3 / 2 || !(1..=2).contains(&step) {
            return false;
        }
        let used = (width / 2 - 1) * step + 1;
        let whole = y_row >= width && uv_row >= used && self.y.1 >= y_row * (height - 1) + width && self.u.1.min(self.v.1) >= uv_row * (height / 2 - 1) + used;
        if !whole {
            return false;
        }
        let (light, colour) = from.split_at(width * height);
        for (row, from) in light.chunks_exact(width).enumerate() {
            std::ptr::copy_nonoverlapping(from.as_ptr(), self.y.0.add(row * y_row), width);
        }
        let (u, v) = (self.u.0, self.v.0);
        for (row, from) in colour.chunks_exact(width).enumerate() {
            let (u, v) = (u.add(row * uv_row), v.add(row * uv_row));
            if step == 2 && u as usize + 1 == v as usize {
                std::ptr::copy_nonoverlapping(from.as_ptr(), u, width); // the same as ours
            } else {
                for (n, pair) in from.chunks_exact(2).enumerate() {
                    *u.add(n * step) = pair[0];
                    *v.add(n * step) = pair[1];
                }
            }
        }
        true
    }
}

fn light_limited(v: u8) -> u8 {
    (16 + ((v as u16 * 220 + 128) >> 8)) as u8
}
fn colour_limited(v: u8) -> u8 {
    ((v as u16 * 225 + 31 * 128 + 128) >> 8) as u8
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn ranges() {
        assert_eq!([0, 128, 255].map(light_limited), [16, 126, 235]);
        assert_eq!([0, 128, 255].map(colour_limited), [16, 128, 240]);
        assert!((1..=255).all(|v| light_limited(v) >= light_limited(v - 1) && colour_limited(v) >= colour_limited(v - 1)));
    }

    /// What fill() puts into every layout comes out of it again, and nothing is written behind the last sample.
    #[test]
    fn into_every_layout() {
        let (w, h) = (70usize, 6usize);
        let from: Vec<u8> = (0..w * h * 3 / 2).map(|n| (n * 7 % 251) as u8).collect();
        for (y_row, uv_row, step, u_at, v_at) in [(70usize, 70usize, 2usize, 0usize, 1usize), (96, 96, 2, 0, 1), (96, 96, 2, 1, 0), (80, 40, 1, 0, 300), (70, 35, 1, 300, 0)] {
            let mut y = vec![0u8; y_row * (h - 1) + w + 1];
            let used = uv_row * (h / 2 - 1) + (w / 2 - 1) * step + 1;
            let mut uv = vec![0u8; u_at.max(v_at) + used + 1];
            let at = uv.as_mut_ptr();
            let mut room = unsafe {
                Room { y: (y.as_mut_ptr(), y.len() - 1), u: (at.add(u_at), used), v: (at.add(v_at), used), y_row: y_row as i32, uv_row: uv_row as i32, uv_step: step as i32 }
            };
            assert!(unsafe { room.fill(w, h, &from) });
            assert_eq!((y[y.len() - 1], uv[uv.len() - 1]), (0, 0));
            let mut to = vec![0u8; from.len()];
            Planes::new(w as i32, h as i32, &y, &uv[u_at..][..used], &uv[v_at..][..used], y_row as i32, uv_row as i32, step as i32, Range::Limited).unwrap().copy(&mut to);
            assert_eq!(from, to);
            room.v.1 -= 1;
            assert!(!unsafe { room.fill(w, h, &from) });
        }
    }

    /// The same picture in every layout that Android may choose gives the same NV12, and nothing behind the last sample is read.
    #[test]
    fn layouts() {
        let (w, h) = (70usize, 6usize);
        let light = |x: usize, y: usize| (x * 3 + y * 7) as u8;
        let u = |x: usize, y: usize| (x + y * 11) as u8;
        let v = |x: usize, y: usize| (200 - x - y * 5) as u8;
        let mut want = vec![0u8; w * h * 3 / 2];
        for y in 0..h {
            for x in 0..w {
                want[y * w + x] = light(x, y);
            }
        }
        for y in 0..h / 2 {
            for x in 0..w / 2 {
                want[w * h + y * w + 2 * x] = u(x, y);
                want[w * h + y * w + 2 * x + 1] = v(x, y);
            }
        }
        for gap in [0, 10] {
            let row = w + gap;
            let mut ys = vec![0xEE; row * (h - 1) + w];
            for y in 0..h {
                for x in 0..w {
                    ys[y * row + x] = light(x, y);
                }
            }
            // apart, U before V in one, V before U in one
            let half = w / 2 + gap;
            let (mut us, mut vs) = (vec![0xEE; half * (h / 2 - 1) + w / 2], vec![0xEE; half * (h / 2 - 1) + w / 2]);
            let (mut uv, mut vu) = (vec![0xEE; row * (h / 2 - 1) + w], vec![0xEE; row * (h / 2 - 1) + w]);
            for y in 0..h / 2 {
                for x in 0..w / 2 {
                    (us[y * half + x], vs[y * half + x]) = (u(x, y), v(x, y));
                    (uv[y * row + 2 * x], uv[y * row + 2 * x + 1]) = (u(x, y), v(x, y));
                    (vu[y * row + 2 * x], vu[y * row + 2 * x + 1]) = (v(x, y), u(x, y));
                }
            }
            let n = uv.len();
            for (u, v, r, s) in [(&us[..], &vs[..], half, 1), (&uv[..n - 1], &uv[1..], row, 2), (&vu[1..], &vu[..n - 1], row, 2)] {
                let mut got = vec![0u8; want.len()];
                Planes::new(w as i32, h as i32, &ys, u, v, row as i32, r as i32, s, Range::Limited).unwrap().copy(&mut got);
                assert_eq!(got, want);
                Planes::new(w as i32, h as i32, &ys, u, v, row as i32, r as i32, s, Range::Full).unwrap().copy(&mut got);
                let limited: Vec<u8> = want.iter().enumerate().map(|(i, b)| if i < w * h { light_limited(*b) } else { colour_limited(*b) }).collect();
                assert_eq!(got, limited);
                // one byte less than it takes
                assert!(Planes::new(w as i32, h as i32, &ys, &u[..r * (h / 2 - 1) + (w / 2 - 1) * s as usize], v, row as i32, r as i32, s, Range::Full).is_none());
                assert!(Planes::new(w as i32, h as i32, &ys[1..], u, v, row as i32, r as i32, s, Range::Full).is_none());
            }
        }
        assert!(Planes::new(0, 2, &[0; 64], &[0; 64], &[0; 64], 8, 8, 1, Range::Full).is_none());
        assert!(Planes::new(-2, 2, &[0; 64], &[0; 64], &[0; 64], 8, 8, 1, Range::Full).is_none());
    }

    #[test]
    fn half_the_size() {
        // 70 x 6 has colours of 35 x 3; what is left over at the right and below is cut off.
        let (w, h) = (70usize, 6usize);
        let ys: Vec<u8> = (0..w * h).map(|i| (i % w * 2 + i / w * 4) as u8).collect();
        let (us, vs): (Vec<u8>, Vec<u8>) = ((0..105).map(|i| (i % 35 * 4 + i / 35 * 8) as u8).collect(), (0..105).map(|i| (250 - i % 35 * 4 - i / 35 * 8) as u8).collect());
        let uv: Vec<u8> = us.iter().zip(&vs).flat_map(|(u, v)| [*u, *v]).collect();
        for (u, v, row, step) in [(&us[..], &vs[..], 35, 1), (&uv[..uv.len() - 1], &uv[1..], 70, 2)] {
            let p = Planes::new(w as i32, h as i32, &ys, u, v, w as i32, row, step, Range::Limited).unwrap();
            assert_eq!(p.half(), (34, 2));
            let mut to = vec![0u8; 34 * 2 * 3 / 2];
            p.copy_half(&mut to);
            for y in 0..2 {
                for x in 0..34 {
                    assert_eq!(to[y * 34 + x] as usize, x * 4 + y * 8 + 3);
                }
            }
            for x in 0..17 {
                assert_eq!((to[68 + x * 2] as usize, to[68 + x * 2 + 1] as usize), (x * 8 + 6, 250 - x * 8 - 6));
            }
        }
        // The last sample of a colour is the last byte that there is.
        let p = Planes::new(64, 8, &[1; 512], &[2; 127 + 128], &[3; 127 + 128], 64, 64, 2, Range::Limited);
        p.unwrap().copy_half(&mut [0; 32 * 4 * 3 / 2]);
    }

    #[test]
    #[ignore = "how long a picture takes; with --release"]
    fn pace() {
        let (w, h) = (1920, 1440);
        let (y, uv) = (vec![100u8; w * h], vec![90u8; w * h / 2]);
        let mut to = vec![0u8; w * h * 3 / 2];
        for range in [Range::Limited, Range::Full] {
            let t = std::time::Instant::now();
            for _ in 0..100 {
                Planes::new(w as i32, h as i32, &y, &uv[..w * h / 2 - 1], &uv[1..], w as i32, w as i32, 2, range).unwrap().copy(&mut to);
            }
            println!("{} us for a picture", t.elapsed().as_micros() / 100);
        }
        let t = std::time::Instant::now();
        for _ in 0..100 {
            Planes::new(w as i32, h as i32, &y, &uv[..w * h / 2 - 1], &uv[1..], w as i32, w as i32, 2, Range::Limited).unwrap().copy_half(&mut to[..w * h * 3 / 8]);
        }
        println!("{} us for a small one", t.elapsed().as_micros() / 100);
    }
}
