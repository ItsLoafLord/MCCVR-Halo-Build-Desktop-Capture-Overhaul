# Halo 3 local VR body candidate

The test scope is a multiplayer Spartan on foot with Arm IK and visible hands. Campaign models, seats, carried items and death views retain their existing paths. The model match, observed facing and comfort still need headset confirmation.

## Compare against the previous pose

1. In F1 under Body & Hands, enable **Show chest on foot (Halo 3)** and **Link arms to chest (Halo 3)**. Leave the two new options off for a baseline.
2. Enable **VR body orientation (experimental)**. It includes the upright torso while active and preserves the separate upright preference. Hold the headset facing a fixed landmark. Sweep either side of the rear seam, return slowly, then look down. The hips should hold forward. Only the upper torso can follow the hand, fading out by 70 degrees and resuming inside 55.
3. Enable **Decoupled HMD camera (experimental)**. Start with both camera trims at zero and 5 cm extra forward when looking down. Compare against the same landmark. The hand twist should be absent. Try turning with the stick, walking, crouching, strafing, and respawning. Check for foot sliding, drift, bad eye height and jumps near vertical.
4. Enable **Armor calibration**. Start at +4 cm forward, 0 cm up, 0 degrees tilt and +5 cm when looking down. The last control adds forward travel relative to the automatic look-down fit. Clearance can limit the requested amount. Check the shoulder seams and both eyes. Compare with **Adaptive chest clearance (armor)** on and off.
5. Test on both MCC co-op and Reclaimer with a second player observing normal animations and hit registration. The correction operates on render data only. Record edition, map, model and camera settings with the log and clip.

## Reading the log

The periodic `Halo 3 VR body` line separates eligible pairs, identified local first-person rows and corrected palette uploads. A nonzero upload count does not prove the result looked right. The yaw fields are sampled headings in degrees. Visor is the horizontal direction retained near vertical, view is the raw center camera, hand is the tracked primary direction, native is the biped forward vector, and hips is the desired visual orientation. 999 means no usable horizontal sample. Check `Halo 3 linked fit` for suppression and clearance. Turning off VR body orientation restores the native leg draws. Disabling armor calibration leaves the old unlinked chest settings intact.
