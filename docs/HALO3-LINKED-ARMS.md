# Halo 3 linked upper body

This experiment is limited to the on-foot multiplayer Spartan (1708080E, 51 nodes, eight regions). Enable Show chest on foot, Arm IK, Show arms with hands and Link arms to chest in Body & Hands. Leave Show full body and experimental full-body IK off. Linked mode ignores the saved manual region and chest offset. Turning it off restores the original arm solver and manual positioning. An old Spartan arm or leg selection falls back to automatic torso selection.

The Build 79 Reclaimer 0.10.10 log identifies regions 1, 2 and 3 as body, chest and chest_shared. Only explicit headless preview allows extra limbs. The first recognized local submission supplies the model identity and shoulder indices. Each consecutive stereo pair reads both live joints from the same interpolated bank when available. The simulation bank is a fallback. Previous positions are never reused as anchors. A tracking epoch change, new owner, model change, discontinuity or long gap resets filtering.

The DLL feeds copied values into a dependency-free Rust object. The torso correction follows character heading about the live shoulder midpoint and is limited to roughly 25 degrees. Both eyes share that correction. The arm solver adds up to 3.5 cm of reach at the shoulder and stabilizes elbow direction using the last pair. Existing C++ code retains wrist targets, grip ownership, animation, native legs and all engine access. When the existing two-hand grip owns the pose it continues to do so. Missing joints, unsupported models and invalid inputs keep the C++ arm path. The chest remains optional.

## Building

The Windows candidate uses the x86_64-pc-windows-msvc Rust toolchain. CMake invokes rustc directly and links the result into the DLL and halo3_upper_body_tests. No Cargo packages or additional player installation are required. Local C++-only builds can configure with -DHALOMCCVR_RUST_IK=OFF. CI expects rustc in PATH or the standard user Cargo bin directory.

## Headset validation

Look down, turn the head independently, reach across the chest, raise both hands, then alternate between one and two hands. Check both eyes, crouch, respawn and enter a vehicle. Compare with Link arms to chest disabled at Automatic and 0 cm. Check the log for Halo 3 linked arms. Rust pairs counts accepted torso poses versus requested pairs. Arm solves counts calls, which can vary with palette reuse. Timings include pose preparation and Rust arm calls, excluding palette writes and the rest of the frame. Compare headset pacing separately. A first pair waiting for model identity is expected. Persistent fallbacks or zero arm solves in one-handed play need investigation.
