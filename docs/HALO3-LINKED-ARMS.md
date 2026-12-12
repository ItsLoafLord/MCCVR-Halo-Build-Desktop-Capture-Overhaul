# Halo 3 linked upper body

This experiment is limited to the on-foot multiplayer Spartan (1708080E, 51 nodes, eight regions). Enable Show chest on foot, Arm IK, Show arms with hands and Link arms to chest in Body & Hands. Leave Show full body and experimental full-body IK off. Linked mode ignores the saved manual region and chest offset. Turning it off restores the original arm solver and manual positioning. An old Spartan arm or leg selection falls back to automatic torso selection.

The Build 79 Reclaimer 0.10.10 log identifies regions 1, 2 and 3 as body, chest and chest_shared. Only explicit headless preview allows extra limbs. The first recognized local submission supplies the model identity and shoulder indices. Each consecutive stereo pair reads both live joints from the same interpolated bank when available. The simulation bank is a fallback. Previous positions are never reused as anchors. A tracking epoch change, new owner, model change, discontinuity or long gap resets filtering.

The DLL feeds copied values into a dependency-free Rust object. The torso correction follows character heading about the live shoulder midpoint and is limited to roughly 25 degrees. Both eyes share that correction. The arm solver limits shoulder travel to 1 cm and stabilizes elbow direction using the last pair. Visible arm segments can scale up to 35% on long reaches. Existing C++ code retains wrist targets, grip ownership, animation, native legs and all engine access. A two-handed grip keeps its authored support point and solves both arms together. Missing joints, unsupported models and invalid inputs keep the C++ arm path.

## Eye position and clearance

For the first second of valid samples, the mod measures the rendered head marker against the game camera before headset motion. It adds a 4 cm visor allowance and limits the correction to 3 cm back, 10 cm forward, 2 cm down and 6 cm up. Both eyes and the rendered controller targets share the same correction. No marker rotation or lateral sway is applied. The marker is an estimate of eye position. A missing marker leaves the current fit alone.

The chest and shoulder anchors bend together about an estimated waist plane. The collar retracts as the headset approaches, then the local torso disappears for both eyes at a conservative clearance cutoff. This uses an estimate based on joint height and eye spacing. Looking down also moves the shoulder sockets and plate back together. The front guard estimates clearance at the shoulder plane and 8 cm below it, allowing for both eyes. With Adaptive chest clearance off, at full downward pitch it hides the local chest below 16 cm of estimated forward clearance and restores it at 18 cm. The log records the last front gap and counts blocked stereo pairs. These distances are relative to the skeleton. The guard cannot measure individual armor triangles. The optional chest stays hidden while waiting for a valid linked pose. Chest armor only defaults on to isolate regions 2 and 3. Disable that checkbox to include region 1 if there are gaps or missing armor.

### Options in Body & Hands

**Adaptive chest clearance** defaults on. As the estimated gap narrows while looking down, the upper armor and both sockets ease back and down by up to another 5 cm each. At maximum relief the front guard hides below 10 cm and restores at 12 cm. The vertical cutoff stays at 14.5 cm. Test for visible armor interiors as well as disappearance. The estimate cannot guarantee a clear view.

**Follow Spartan head position** defaults off. Turn it on to keep sampling the animated head relative to the native camera after calibration. This only affects the rendered view and hand positions. Rotation still comes from the headset. Forward travel is limited to 6 cm around calibration, sideways travel to 3.5 cm and vertical motion to 8 cm before scaling. Smoothing defaults to 75% and vertical motion to 15%. Forward and up trims range from -5 to +5 cm within the movement limits. Missing samples hold the offset. Disabling follow eases back to the fixed fit.

Disable both options to compare with Build 82. Check near cover and while crouching with follow on and off. Compare the reticle with actual impacts and have another player check animations and hit registration. Neither option changes torso heading, game aim or simulation. The linked mode still requires the multiplayer Spartan. Campaign characters are outside this test.

## Building

The Windows candidate uses the x86_64-pc-windows-msvc Rust toolchain. CMake invokes rustc directly and links the result into the DLL and halo3_upper_body_tests. No Cargo packages or additional player installation are required. Local C++-only builds can configure with -DHALOMCCVR_RUST_IK=OFF. CI expects rustc in PATH or the standard user Cargo bin directory.

## Headset validation

Look down, turn the head independently, reach across the chest, raise both hands, then alternate between one and two hands. Check both eyes, crouch, respawn and enter a vehicle. Compare with Link arms to chest disabled at Automatic and 0 cm. Check the log for Halo 3 linked arms. Rust pairs counts accepted torso poses versus requested pairs. Arm solves counts calls, which can vary with palette reuse. Timings include pose preparation and Rust arm calls, excluding palette writes and the rest of the frame. Compare headset pacing separately. A first pair waiting for model identity is expected. Check Halo 3 linked fit for measured and applied offsets, suppressed pairs, peak solved shoulder travel and support calls. These are solver diagnostics. Verify actual seams, grip placement, sight alignment and clipping in the headset. Persistent fallbacks or zero arm solves with either grip need investigation.
