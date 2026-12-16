//! Local-only Halo 3 pose math. All distances are metres until the final
//! transform. Inputs and history are copied once per stereo pair by the host.
use super::V;

fn valid_dt(dt: f32) -> bool {
    dt > 0.0 && dt <= 0.075
}
fn smooth(x: f32) -> f32 {
    let t = x.clamp(0.0, 1.0);
    t * t * (3.0 - 2.0 * t)
}
fn turn(v: V, angle: f32) -> V {
    v.rotate(angle.cos(), angle.sin())
}
fn angle(a: V, b: V) -> f32 {
    a.left().dot(b).atan2(a.dot(b))
}
fn approach(x: f32, goal: f32, gain: f32, limit: f32) -> f32 {
    let d = goal - x;
    if d.abs() < 0.00001 {
        goal
    } else {
        x + (d * gain).max(-limit).min(limit)
    }
}

#[repr(C)]
#[derive(Default)]
pub struct Follow {
    fit: f32,
    height: f32,
    elapsed: f32,
    forward: f32,
    side: f32,
    up: f32,
    live: u32,
    offset: V,
}

#[no_mangle]
pub extern "C" fn mccvr_h3_follow(
    mut h: Follow,
    base: V,
    marker: V,
    measured: u32,
    heading: V,
    scale: f32,
    dt: f32,
    enabled: u32,
    smoothing: i32,
    bob: i32,
) -> Follow {
    if !valid_dt(dt) || !(0.01..=10.0).contains(&scale) || !heading.len().is_finite() {
        return Follow::default();
    }
    let m = (marker - base) * (1.0 / scale);
    let good = measured != 0 && m.len() < 0.45;
    let along = m.dot(heading) + 0.04;
    if good && h.elapsed < 1.0 {
        let gain = dt / (0.25 + dt);
        h.fit = approach(h.fit, along.clamp(-0.03, 0.10), gain, 0.12 * dt);
        h.height = approach(h.height, m.z.clamp(-0.02, 0.06), gain, 0.12 * dt);
        h.elapsed += dt;
    }
    if enabled == 0 && h.live == 0 {
        h.forward = h.fit;
        h.side = 0.0;
        h.up = h.height;
    } else {
        let (mut f, mut s, mut z) = (h.fit, 0.0, h.height);
        if enabled != 0 {
            h.live = 1;
            if !good {
                return h;
            }
            f += (along - f).clamp(-0.06, 0.06);
            s = m.dot(heading.left()).clamp(-0.035, 0.035);
            z += (m.z - z).clamp(-0.08, 0.08) * (0.01 * bob.clamp(0, 100) as f32);
        }
        let gain = dt / (0.003 * smoothing.clamp(0, 100) as f32 + dt);
        h.forward = approach(h.forward, f, gain, 0.24 * dt);
        h.side = approach(h.side, s, gain, 0.24 * dt);
        h.up = approach(h.up, z, gain, 0.24 * dt);
        if enabled == 0 && h.forward == f && h.side == s && h.up == z {
            h.live = 0;
        }
    }
    h.offset = (heading * h.forward
        + heading.left() * h.side
        + V {
            z: h.up,
            ..V::default()
        })
        * scale;
    h
}

#[repr(C)]
#[derive(Default)]
pub struct View {
    heading: V,
    offset: V,
    correction: V,
    weight: f32,
    anchor: V,
}
#[no_mangle]
pub extern "C" fn mccvr_h3_view(
    mut v: View,
    gaze: V,
    up: V,
    scale: f32,
    dt: f32,
    forward: i32,
    height: i32,
    down: i32,
) -> View {
    if !(0.01..=10.0).contains(&scale) || !gaze.len().is_finite() {
        return View::default();
    }
    if !valid_dt(dt) {
        v.heading = V::default();
    }
    if gaze.flat().len() > 0.20 {
        let target = gaze.flat().unit().unwrap_or_default();
        v.heading = if let Some(old) = v.heading.unit() {
            let a = angle(old, target);
            if a.abs() > dt * 8.0 {
                turn(old, (dt * 8.0).copysign(a))
            } else {
                target
            }
        } else {
            target
        };
    } else if v.heading.unit().is_none() {
        v.heading = up.flat().unit().unwrap_or_default() * if gaze.z > 0.0 { -1.0 } else { 1.0 };
    }
    let extra = smooth((-gaze.z - 0.342) / 0.624) * down.clamp(0, 12) as f32;
    v.offset = v.heading * (scale * 0.01 * (forward.clamp(-8, 10) as f32 + extra));
    v.offset.z = scale * 0.01 * height.clamp(-8, 10) as f32;
    v
}

// Correct only the stock eye's horizontal drift from the biped. Never filter
// tracking, height, world travel or camera angles. Ignore implausible origins.
#[no_mangle]
pub extern "C" fn mccvr_h3_anchor(
    mut v: View,
    fit: V,
    decoupled: u32,
    dt: f32,
    relative: V,
    scale: f32,
) -> View {
    let goal = if decoupled != 0 { 0.0 } else { 1.0 };
    if !valid_dt(dt) {
        v.weight = goal;
        v.anchor = V::default();
    } else {
        v.weight = approach(v.weight, goal, 1.0, dt * 3.0);
    }
    let n = relative.flat().len();
    if decoupled != 0 && (0.01..=10.0).contains(&scale) && n < 0.40 * scale {
        let target = relative.flat()
            * if n > 0.12 * scale {
                0.12 * scale / n
            } else {
                1.0
            };
        v.anchor = if valid_dt(dt) {
            v.anchor + (target - v.anchor) * (dt / (0.045 + dt))
        } else {
            target
        };
    } else if !valid_dt(dt) || v.weight >= 1.0 {
        v.anchor = V::default();
    } else if decoupled != 0 {
        v.anchor = v.anchor * (0.045 / (0.045 + dt));
    }
    v.correction = fit * v.weight + v.anchor * (1.0 - v.weight);
    v
}

#[repr(C)]
#[derive(Default)]
pub struct Facing {
    last: V,
    hips: V,
    twist: f32,
    rear: u32,
    cosine: f32,
    sine: f32,
    valid: u32,
    armor: V,
    goal: V,
}

// Hold the last yaw target at the vertical pole. A fresh downward view gets its
// horizontal direction from the visor, never the simulated character.
#[no_mangle]
pub extern "C" fn mccvr_h3_facing(
    mut f: Facing,
    gaze: V,
    visor: V,
    controller: V,
    native: V,
    dt: f32,
    legs: u32,
    independent: u32,
    speed: i32,
    deadzone: i32,
    velocity: V,
    leg_speed: i32,
    leg_zone: i32,
    gun_body: u32,
) -> Facing {
    // Gun mode uses the game's horizontal biped direction in the draw
    // frame. No pitch, controller transform or camera offset enters it.
    let gun = gun_body != 0 && legs != 0;
    let gaze = if gun { native } else { gaze };
    let usable = gaze.flat().len() > 0.30;
    let fresh = !valid_dt(dt) || f.hips.unit().is_none();
    if fresh {
        f = Facing::default();
    }
    let target = if gun {
        native.flat().unit()
    } else if usable {
        gaze.flat().unit()
    } else if fresh {
        visor.flat().unit()
    } else {
        f.hips.unit()
    };
    let Some(target) = target else {
        return Facing::default();
    };
    // Bias toward travel only within the forward cone. Fade out for
    // strafing and reverse so the feet never spin to chase a backstep.
    let mut goal = target;
    let (dead, tau) = if gun {
        ((leg_zone.clamp(0, 60) as f32).to_radians(),
         0.004 * (100 - leg_speed.clamp(0, 100)) as f32)
    } else if legs != 0 {
        let v = velocity.flat();
        let walking = if v.len() < 12.0 { smooth((v.len() - 0.15) / 1.35) } else { 0.0 };
        if let Some(dir) = v.unit() {
            let bias = walking * smooth((dir.dot(target) - 0.25) / 0.55);
            goal = turn(target, angle(target, dir) * 0.45 * bias);
        }
        let zone = (leg_zone.clamp(0, 60) as f32).to_radians();
        (zone * (1.0 - 0.85 * walking), 0.04 + 0.004 * (100 - leg_speed.clamp(0,100)) as f32)
    } else {
        (10.0_f32.to_radians(), 0.075)
    };
    if fresh {
        f.hips = target;
    } else if usable {
        let a = angle(f.hips, goal);
        let step = (a - a.max(-dead).min(dead)) * dt / (tau + dt);
        let step = if gun { step } else { step.max(-6.0 * dt).min(6.0 * dt) };
        f.hips = turn(f.hips, step)
            .unit()
            .unwrap_or(target);
    }
    // Track the last reliable gaze separately from the slow hip turn. Finish
    // catching up even if we enter the vertical pole partway through a turn.
    if gun {
        f.goal = f.hips;
    } else if fresh || usable {
        f.goal = target;
    }
    if fresh {
        f.armor = target;
    } else {
        let error = angle(f.armor, f.goal);
        let zone = (deadzone.clamp(0, 20) as f32).to_radians();
        let travel = error - error.max(-zone).min(zone);
        if travel.abs() > 0.00001 {
            // Exact exponential response in elapsed seconds. At 75% the
            // time constant is 50 ms. At 100% consume the whole arc now.
            let tau = (100 - speed.clamp(0, 100)) as f32 * 0.002;
            let step = if tau > 0.0 {
                travel * (1.0 - (-dt / tau).exp())
            } else {
                travel
            };
            f.armor = turn(f.armor, step).unit().unwrap_or(f.goal);
        }
    }
    // Keep the legacy torso twist for callers that request it. The two
    // explicit body sources do not need a separate hand contribution.
    let mut wanted = 0.0;
    if !gun && legs != 0 && independent == 0 && controller.flat().len() > 0.2 {
        let a = angle(f.goal, controller.flat());
        let d = a.abs().to_degrees();
        if d >= 70.0 {
            f.rear = 1;
        } else if d <= 55.0 {
            f.rear = 0;
        }
        if f.rear == 0 {
            wanted = a * 0.30 * (1.0 - smooth((d - 45.0) / 25.0));
        }
    }
    f.twist = if fresh || gun || independent != 0 {
        0.0
    } else {
        approach(f.twist, wanted, dt / (0.10 + dt), 1.8 * dt)
    };
    f.last = turn(f.armor, f.twist);
    f.valid = 0;
    if let Some(n) = native.flat().unit() {
        f.cosine = n.dot(f.hips);
        f.sine = n.left().dot(f.hips);
        f.valid = legs;
    }
    f
}

#[repr(C)]
#[derive(Default)]
pub struct Suit {
    origin: V,
    center: V,
    forward: V,
    left: V,
    up: V,
    heading: V,
    active: u32,
}
fn cross(a: V, b: V) -> V {
    V {
        x: a.y * b.z - a.z * b.y,
        y: a.z * b.x - a.x * b.z,
        z: a.x * b.y - a.y * b.x,
    }
}
// Use the measured, bind-corrected pelvis frame, not the object's aim yaw.
// Apply the same rigid transform to every leg bone. Keep the vertical root
// track (crouch, steps and airborne travel) and every child articulation.
#[no_mangle]
pub extern "C" fn mccvr_h3_pelvis(
    root: V,
    forward: V,
    left: V,
    ground: V,
    hips: V,
    scale: f32,
) -> Suit {
    let (Some(heading), Some(forward), Some(left)) =
        (hips.flat().unit(), forward.unit(), left.unit())
    else {
        return Suit::default();
    };
    let Some(up) = cross(forward, left).unit() else {
        return Suit::default();
    };
    let offset = root - ground;
    if !(0.01..=10.0).contains(&scale)
        || !offset.len().is_finite()
        || offset.flat().len() > 0.65 * scale
        || !(0.05..2.5).contains(&(offset.z / scale))
        || forward.dot(left).abs() > 0.03
        || up.z < 0.35
    {
        return Suit::default();
    }
    Suit {
        origin: root,
        center: V { z: root.z, ..ground },
        forward,
        left: cross(up, forward),
        up,
        heading,
        active: 1,
    }
}

#[no_mangle]
pub extern "C" fn mccvr_h3_suit(
    origin: V,
    width: V,
    eye: V,
    facing: V,
    root: V,
    scale: f32,
) -> Suit {
    let (Some(heading), Some(left)) = (facing.flat().unit(), width.unit()) else {
        return Suit::default();
    };
    if !(0.01..=10.0).contains(&scale) || left.z.abs() > 0.8 {
        return Suit::default();
    }
    let axis = origin - root;
    let mut up = V {
        x: 0.0,
        y: 0.0,
        z: 1.0,
    };
    if (0.18..0.95).contains(&(axis.len() / scale)) {
        if let Some(a) = axis.unit() {
            if a.z > 0.65 {
                up = a;
            }
        }
    }
    let Some(forward) = cross(left, up).unit() else {
        return Suit::default();
    };
    up = cross(forward, left);
    if up.z < 0.5 {
        return Suit::default();
    }
    let diff = eye
        - origin
        - heading * (0.12 * scale)
        - V {
            z: 0.23 * scale,
            ..V::default()
        };
    if !diff.len().is_finite() {
        return Suit::default();
    }
    let len = diff.flat().len();
    let mut center = origin
        + diff.flat()
            * if len > 0.22 * scale {
                0.22 * scale / len
            } else {
                1.0
            };
    center.z += diff.z.max(-0.14 * scale).min(0.14 * scale);
    Suit {
        origin,
        center,
        forward,
        left,
        up,
        heading,
        active: 1,
    }
}

#[repr(C)]
pub struct Armor {
    forward: i32,
    height: i32,
    tilt: i32,
    down: i32,
    enabled: u32,
}
#[repr(C)]
#[derive(Default)]
pub struct Alignment {
    eye_delta: V,
    shift: V,
    waist: f32,
    inv_height: f32,
    clearance: f32,
    front: f32,
    active: u32,
    hide: u32,
    blocked: u32,
    rigid: u32,
    pivot: V,
    axis: V,
    cosine: f32,
    sine: f32,
}

// One fit for the whole stereo pair. Apply independent armor controls before
// testing the final trimmed eye against the collar and the lower plate.
#[no_mangle]
pub extern "C" fn mccvr_h3_fit(
    pivot: V,
    heading: V,
    eye: V,
    delta: V,
    scale: f32,
    eye_radius: f32,
    view_z: f32,
    was_blocked: u32,
    adaptive: u32,
    rigid: u32,
    trim: V,
    armor: Armor,
    stance_drop: f32,
) -> Alignment {
    let mut a = Alignment::default();
    let Some(h) = heading.flat().unit() else {
        return a;
    };
    if !(0.01..=10.0).contains(&scale)
        || !eye_radius.is_finite()
        || !view_z.is_finite()
        || !trim.len().is_finite()
        || !(eye + delta - pivot).len().is_finite()
    {
        return a;
    }
    a.rigid = rigid;
    a.eye_delta = delta + trim;
    a.waist = pivot.z - 0.50 * scale;
    a.inv_height = 2.0 / scale;
    let offset = (eye + delta - pivot) * (1.0 / scale);
    let radius = eye_radius.clamp(0.035, 0.08);
    let down = smooth((-view_z - 0.34) / 0.53);
    let along = offset.dot(h);
    let side = offset.dot(h.left());
    let target = 0.12 + down * ((if rigid != 0 { 0.085 } else { 0.12 }) + radius);
    let limit = 0.14 + 0.10 * down;
    let reach = ((along - target) * (along - target) + side * side).sqrt();
    let weight = if reach > limit { limit / reach } else { 1.0 };
    let back = (along - target).max(-limit).min(0.14);
    let mut longitudinal = (1.0 - down) * (along - target) * weight + down * back;
    let room = (limit * limit - longitudinal * longitudinal)
        .max(0.0)
        .sqrt();
    let lateral = (side * weight).max(-room).min(room);
    let mut dz = (offset.z - 0.23).clamp(-0.14, 0.06);
    dz -= 0.06 * smooth((0.185 - (offset.z - dz - radius)) / 0.07);
    let eye_along = along + trim.dot(h) / scale;
    let eye_height = offset.z + trim.z / scale;
    let lower = if rigid != 0 { 1.0 } else { 0.84 };
    a.axis = h;
    a.pivot = pivot;
    a.cosine = 1.0;
    if armor.enabled != 0 {
        let tilt = (armor.tilt.clamp(-20, 20) as f32).to_radians();
        a.cosine = tilt.cos();
        a.sine = tilt.sin();
        let travel =
            (armor.forward.clamp(-10, 15) as f32 + down * armor.down.clamp(0, 15) as f32) * 0.01;
        // Limit manual travel before the emergency cutoff can flicker.
        // A tilted plate can project beyond the shoulder plane by 20 cm * sin.
        let projection = 0.20 * a.sine.abs();
        let cap = eye_along - radius - projection - 0.035 - 0.135 * down;
        longitudinal = (longitudinal + travel).min(cap).clamp(-0.28, 0.18);
        dz = (dz + armor.height.clamp(-10, 10) as f32 * 0.01)
            .min(eye_height - radius - 0.16 - 0.12 * a.sine.abs())
            .clamp(-0.20, 0.12);
    }
    let front = |x: f32| eye_along - x.max(lower * x) - radius - 0.20 * a.sine.abs();
    let mut relief = 0.0;
    if adaptive != 0 {
        relief = down * smooth((0.21 * down - front(longitudinal)) / 0.12);
        longitudinal -= 0.05 * relief;
        dz -= (0.05 * relief).min((0.20 + dz).max(0.0));
    }
    a.shift = (h * longitudinal + h.left() * lateral) * scale;
    a.shift.z = dz * scale;
    a.clearance = eye_height - dz - radius - 0.12 * a.sine.abs();
    a.front = front(longitudinal);
    let required = 0.16 * down - 0.06 * relief + if was_blocked != 0 { 0.02 } else { 0.0 };
    a.blocked = (down > if was_blocked != 0 { 0.10 } else { 0.20 } && a.front < required) as u32;
    a.hide = (a.clearance <= 0.145 || a.blocked != 0) as u32;
    // Preserve the calibrated fit through +10 cm, including its emergency
    // cutoff. Above that, trade horizontal room for extra vertical travel.
    // Retract smoothly near the eye plane and retain 6 cm after IPD and tilt.
    if a.hide == 0 && armor.enabled != 0 && armor.height > 10 {
        let requested = (armor.height.min(20) - 10) as f32 * 0.01;
        let lift = (requested * smooth(a.front / 0.10)).min((a.clearance - 0.06).max(0.0));
        a.shift.z += lift * scale;
        a.clearance -= lift;
    }
    // Full crouch was 515 mm on the measured Spartan. If the collar
    // already sits at the clearance limit, tip the lower plate forward
    // around the shoulder line instead of pushing the collar into the eye.
    if rigid != 0 && a.hide == 0 && (0.0..=1.2).contains(&(stance_drop / scale)) {
        let travel = 0.05 * smooth(stance_drop / (0.515 * scale));
        let margin = (a.front - (required + 0.012).max(0.035)).max(0.0);
        let slide = travel.min(margin);
        if slide > 0.0 {
            a.shift = a.shift + h * (slide * scale);
            a.front -= slide;
        }
        if travel > slide {
            let room = ((a.clearance - 0.09) / 0.05).clamp(0.0, 1.0);
            let tilt = a.sine.atan2(a.cosine);
            let extra = ((travel - slide) / 0.40) * room;
            let adjusted = (tilt - extra).max((-22.0_f32).to_radians());
            a.cosine = adjusted.cos();
            a.sine = adjusted.sin();
            a.clearance -= 0.12 * (a.sine.abs() - tilt.sin().abs());
        }
    }
    a.active = 1;
    a
}

// Match the flat C++ records on both supported Windows builds.
const _: () = {
    use std::mem::size_of;
    assert!(size_of::<Follow>() == 40);
    assert!(size_of::<View>() == 52);
    assert!(size_of::<Facing>() == 68);
    assert!(size_of::<Armor>() == 20);
    assert!(size_of::<Suit>() == 76);
    assert!(size_of::<Alignment>() == 88);
    assert!(size_of::<Travel>() == 40);
    assert!(size_of::<Elevation>() == 40);
};
// Interpolate the biped in one time domain, including slopes and landing.
// The critically damped response is integrated analytically for a held
// simulation sample. It never extrapolates through a stop or reads bones.
#[repr(C)]
#[derive(Default)]
pub struct Travel {
    raw: V,
    stage: V,
    position: V,
    live: u32,
}

#[no_mangle]
pub extern "C" fn mccvr_h3_travel(mut s: Travel, raw: V, scale: f32, dt: f32) -> Travel {
    if !(0.01..=10.0).contains(&scale) || !raw.len().is_finite() {
        return Travel::default();
    }
    if s.live == 0 || !valid_dt(dt) || (raw - s.raw).len() > 0.65 * scale {
        return Travel { raw, stage: raw, position: raw, live: 1 };
    }
    let t = dt / 0.013;
    let decay = (-t).exp();
    let lag = s.stage - raw;
    s.position = raw + ((s.position - raw) + lag * t) * decay;
    s.stage = raw + lag * decay;
    s.raw = raw;
    if s.position.len().is_finite() && s.stage.len().is_finite() {
        s
    } else {
        Travel::default()
    }
}

// Use raw changes for phase detection, never as a second render clock.
#[repr(C)]
#[derive(Default)]
pub struct Elevation {
    floor: f32,
    standing: f32,
    quiet: f32,
    age: f32,
    weight: f32,
    correction: f32,
    rendered: f32,
    phase: u32, // 0 planted, 1 takeoff, 2 airborne, 3 settling
    live: u32,
    stance: u32,
}

#[no_mangle]
pub extern "C" fn mccvr_h3_elevation(
    mut e: Elevation, floor: f32, rendered: f32, base: f32,
    drop: f32, scale: f32, dt: f32,
) -> Elevation {
    if !(0.01..=10.0).contains(&scale) || !floor.is_finite() || !rendered.is_finite() || !base.is_finite() {
        return Elevation::default();
    }
    let step = (floor - e.floor) / scale;
    let reset = !valid_dt(dt) || e.live == 0 || step.abs() > 0.65;
    if reset {
        e = Elevation::default();
    } else {
        // A repeated simulation tick or the apex of a jump is not a landing.
        e.age += dt;
        let traveling = step.abs() > 0.024 && step.abs() > 1.25 * dt;
        if step.abs() > 0.003 {
            e.quiet = 0.0;
        } else {
            e.quiet += dt;
        }
        if traveling && (e.phase == 0 || e.phase == 3) {
            e.phase = if step > 0.0 { 1 } else { 2 };
            e.age = 0.0;
        }
        if e.phase == 1 && e.age >= 0.055 { e.phase = 2; }
        if e.phase == 2 && e.quiet >= 0.085 {
            e.phase = 3;
            e.age = 0.0;
        }
        if e.phase == 3 && e.age >= 0.12 { e.phase = 0; }
        if e.phase == 1 || e.phase == 2 {
            e.weight = 1.0;
        } else {
            e.weight = (e.weight - dt / 0.12).max(0.0);
        }
    }
    e.live = 1;
    e.floor = floor;
    e.rendered = if reset { floor } else { rendered };
    // Calibrate once per continuous owner, including a crouched start.
    // If the verified native stance reader drops out, retain native height.
    let height = (base - e.rendered + drop) / scale;
    if (0.0..=1.2).contains(&(drop / scale)) && (0.45..=3.5).contains(&height) {
        if e.stance == 0 {
            e.standing = height;
            e.stance = 1;
        }
        let target = (e.standing - height) * scale;
        // Never discard calibration mid-swing. Cancel the full native
        // offset through 55 cm and approach a finite bound continuously.
        let extra = (target.abs() / scale - 0.55).max(0.0);
        e.correction = if extra == 0.0 {
            target
        } else {
            target.signum() * scale * (0.55 + 0.15 * extra / (0.15 + extra))
        };
    } else {
        e.correction = approach(e.correction, 0.0, 1.0, 1.5 * scale * dt.max(0.0));
    }
    e
}
