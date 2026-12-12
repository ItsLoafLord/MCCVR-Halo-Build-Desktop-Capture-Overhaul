//! Halo 3 on-foot avatar math. All records cross the ABI by value. No engine
//! pointers, allocation, mutable globals or dependencies. World axes are +Z up.
#![deny(unsafe_op_in_unsafe_fn)]
use std::ops::{Add, Mul, Sub};

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct V { x: f32, y: f32, z: f32 }
impl Add for V {
    type Output = Self;
    fn add(self, b: Self) -> Self { V{x:self.x+b.x,y:self.y+b.y,z:self.z+b.z} }
}
impl Sub for V {
    type Output = Self;
    fn sub(self, b: Self) -> Self { V{x:self.x-b.x,y:self.y-b.y,z:self.z-b.z} }
}
impl Mul<f32> for V {
    type Output = Self;
    fn mul(self, s: f32) -> Self { V{x:self.x*s,y:self.y*s,z:self.z*s} }
}
impl V {
    fn dot(self, b: Self) -> f32 { self.x*b.x+self.y*b.y+self.z*b.z }
    fn len(self) -> f32 { self.dot(self).sqrt() }
    fn unit(self) -> Option<Self> {
        let n=self.len();
        if n>1e-6 && n.is_finite() { Some(self*(1.0/n)) } else { None }
    }
    fn flat(self) -> Self { V{z:0.0,..self} }
    fn perpendicular(self, axis: V) -> Self { self-axis*self.dot(axis) }
    fn left(self) -> Self { V{x:-self.y,y:self.x,z:0.0} }
    fn rotate(self, c:f32, s:f32) -> Self {
        V{x:c*self.x-s*self.y,y:s*self.x+c*self.y,z:self.z}
    }
}

// The same rigid correction is applied to both live shoulder sockets and
// every chest palette. Filter heading, never the HMD position or wrist.
#[repr(C)]
pub struct BodyInput {
    left:V, right:V, eye:V, forward:V, last_forward:V, scale:f32, dt:f32
}
#[repr(C)]
#[derive(Default)]
pub struct Body {
    left:V, right:V, forward:V, pivot:V, cosine:f32, sine:f32, valid:u32
}
fn body(i:BodyInput) -> Option<Body> {
    if !(0.01..=10.0).contains(&i.scale) { return None; }
    let width=i.left-i.right;
    let pivot=(i.left+i.right)*0.5;
    if !(0.15..=0.95).contains(&(width.len()/i.scale)) ||
       !((pivot-i.eye).len()<1.0*i.scale) { return None; }
    let right_axis=width.flat().unit()? * -1.0;
    let native=right_axis.left();
    let mut forward=i.forward.flat().unit()?;
    if (0.0..=0.075).contains(&i.dt) && i.dt>0.0 {
        if let Some(prev)=i.last_forward.flat().unit() {
            if prev.dot(forward)>0.5 {
                forward=(prev+(forward-prev)*(i.dt/(0.035+i.dt))).unit()?;
            }
        }
    }
    // Limit twist to ~25 degrees so the suit stays seated at the waist.
    let alignment=native.dot(forward);
    // During extreme turns ease back to the live rig instead of dropping
    // both arms and resetting calibration at the 90 degree boundary.
    let sine=native.left().dot(forward).clamp(-0.423,0.423)
        * ((alignment+0.25)*4.0).clamp(0.0,1.0);
    let cosine=(1.0-sine*sine).sqrt();
    let half=width.rotate(cosine,sine)*0.5;
    Some(Body{left:pivot+half,right:pivot-half,forward,pivot,cosine,sine,valid:1})
}

#[repr(C)]
pub struct ArmInput {
    anchor:V, wrist:V, forward:V, last_bend:V, side:f32,
    upper:f32, lower:f32, scale:f32, dt:f32
}
#[repr(C)]
#[derive(Default)]
pub struct Arm { shoulder:V, elbow:V, bend:V, valid:u32 }
fn arm(i:ArmInput) -> Option<Arm> {
    if !(0.01..=10.0).contains(&i.scale) || i.side.abs()!=1.0 ||
       !(0.04..=1.5).contains(&(i.upper/i.scale)) ||
       !(0.04..=1.5).contains(&(i.lower/i.scale)) { return None; }
    let forward=i.forward.flat().unit()?;
    let ray=i.wrist-i.anchor;
    let d=ray.len();
    if !(0.02..=2.0).contains(&(d/i.scale)) { return None; }
    let axis=ray.unit()?;
    let reach=i.upper+i.lower;
    let extension=((d/reach-0.8)*4.0).clamp(0.0,1.0);
    let shoulder=i.anchor+axis*(0.010*i.scale*extension*extension*(3.0-2.0*extension));
    let span=(i.wrist-shoulder).len();
    if span<1e-5 { return None; }
    // Project the old bend onto the current elbow circle. At the pole,
    // preserve the previous direction instead of flipping through the wrist.
    let outward=forward.left()*i.side;
    let down=V{x:0.0,y:0.0,z:-1.0};
    let pole=(outward*0.72+down*0.8-forward*0.25).perpendicular(axis);
    let mut bend=pole.unit().or_else(|| forward.perpendicular(axis).unit())?;
    if i.dt>0.0 && i.dt<=0.075 {
        if let Some(old)=i.last_bend.perpendicular(axis).unit() {
            let weight=(i.dt/(0.032+i.dt))*(pole.len()*4.0).min(1.0);
            // A small tangent breaks the exact antipodal tie on recovery.
            let tangent=V{x:axis.y*old.z-axis.z*old.y,y:axis.z*old.x-axis.x*old.z,
                          z:axis.x*old.y-axis.y*old.x};
            let turn=if old.dot(bend)< -0.96 { tangent*0.3 } else { V::default() };
            bend=(old+(bend-old+turn)*weight).unit().unwrap_or(old);
        }
    }
    let elbow=if span>=reach {
        shoulder+axis*(span*i.upper/reach)
    } else {
        if span<=(i.upper-i.lower).abs() { return None; }
        let along=(span*span+i.upper*i.upper-i.lower*i.lower)/(2.0*span);
        let height=(i.upper*i.upper-along*along).max(0.0).sqrt();
        shoulder+axis*along+bend*height
    };
    if !elbow.len().is_finite() { return None; }
    Some(Arm{shoulder,elbow,bend,valid:1})
}

// Edition 2021, C calling convention. Failure returns an unmarked record.
#[no_mangle]
pub extern "C" fn mccvr_h3_body(i:BodyInput) -> Body { body(i).unwrap_or_default() }
#[no_mangle]
pub extern "C" fn mccvr_h3_arm(i:ArmInput) -> Arm { arm(i).unwrap_or_default() }

mod halo3_vr_pose;
