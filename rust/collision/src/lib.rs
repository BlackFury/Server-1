#![cfg_attr(all(windows, not(test), not(feature = "direct-auth")), no_std)]

#[cfg(all(windows, not(test), not(feature = "direct-auth")))]
#[panic_handler]
fn abort_on_panic(_: &core::panic::PanicInfo<'_>) -> ! {
    extern "C" {
        fn abort() -> !;
    }
    unsafe { abort() }
}

#[cfg(feature = "direct-auth")]
mod auth;
#[cfg(feature = "direct-auth")]
mod database;
#[cfg(feature = "direct-auth")]
mod wda;

pub const COLLISION_RAY: u32 = 0;
pub const ATTACK_RAY: u32 = 1;

#[repr(C)]
pub struct Ray {
    x: i32,
    y: i32,
    dx: i32,
    dy: i32,
    step: u32,
    mode: u32,
}

impl Ray {
    fn new(x: i32, y: i32, end_x: i32, end_y: i32, mode: u32) -> Option<Self> {
        if mode != COLLISION_RAY && mode != ATTACK_RAY {
            return None;
        }
        let dx = end_x.checked_sub(x)?;
        let dy = end_y.checked_sub(y)?;
        if dx == i32::MIN || dy == i32::MIN {
            return None;
        }
        Some(Self {
            x,
            y,
            dx,
            dy,
            step: 0,
            mode,
        })
    }

    fn next(&mut self) -> Option<(i32, i32)> {
        let span_x = self.dx.unsigned_abs();
        let span_y = self.dy.unsigned_abs();
        let span = span_x.max(span_y);
        if self.step >= span {
            return None;
        }
        self.step += 1;
        let step = self.step as i32;
        // The original collision scan uses doubles; attacks use floats. Conversion
        // truncates towards zero. Do not force the last minor coordinate to the target.
        let minor = |start: i32, delta: i32| {
            if self.mode == ATTACK_RAY {
                (start as f32 + delta as f32 / span as f32 * step as f32) as i32
            } else {
                (start as f64 + delta as f64 / span as f64 * step as f64) as i32
            }
        };
        Some(if span_x >= span_y {
            (self.x + self.dx.signum() * step, minor(self.y, self.dy))
        } else {
            (minor(self.x, self.dx), self.y + self.dy.signum() * step)
        })
    }
}

/// # Safety
/// `out` must point to properly aligned writable storage for one Ray.
#[no_mangle]
pub unsafe extern "C" fn t4c_ray_init(
    out: *mut Ray,
    x: i32,
    y: i32,
    end_x: i32,
    end_y: i32,
    mode: u32,
) -> u8 {
    if out.is_null() {
        return 0;
    }
    let Some(ray) = Ray::new(x, y, end_x, end_y, mode) else {
        return 0;
    };
    unsafe { out.write(ray) };
    1
}

/// # Safety
/// `ray` must point to an initialized Ray. The coordinate outputs must be writable;
/// none of the three pointees may overlap.
#[no_mangle]
pub unsafe extern "C" fn t4c_ray_next(ray: *mut Ray, x: *mut i32, y: *mut i32) -> u8 {
    if ray.is_null() || x.is_null() || y.is_null() {
        return 0;
    }
    let ray = unsafe { &mut *ray };
    let Some((next_x, next_y)) = ray.next() else {
        return 0;
    };
    unsafe {
        x.write(next_x);
        y.write(next_y);
    }
    1
}

#[cfg(test)]
mod tests {
    use super::*;
    fn points(mut ray: Ray) -> Vec<(i32, i32)> {
        std::iter::from_fn(|| ray.next()).collect()
    }
    #[test]
    fn visits_cells_in_movement_order() {
        assert_eq!(
            points(Ray::new(1, 2, 4, 3, COLLISION_RAY).unwrap()),
            vec![(2, 2), (3, 2), (4, 3)]
        );
        assert_eq!(
            points(Ray::new(4, 3, 1, 2, COLLISION_RAY).unwrap()),
            vec![(3, 2), (2, 2), (1, 2)]
        );
        assert_eq!(
            points(Ray::new(8, 8, 6, 3, ATTACK_RAY).unwrap()),
            vec![(7, 7), (7, 6), (6, 5), (6, 4), (6, 3)]
        );
    }

    #[test]
    fn empty_and_invalid_rays() {
        assert!(points(Ray::new(4, 4, 4, 4, COLLISION_RAY).unwrap()).is_empty());
        assert!(Ray::new(i32::MIN, 0, i32::MAX, 0, COLLISION_RAY).is_none());
        assert!(Ray::new(0, 0, 1, 1, 2).is_none());
    }
}
