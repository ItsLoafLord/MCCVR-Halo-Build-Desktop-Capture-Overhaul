# MCC and Project Reclaimer settings verification

This is an offline compatibility report and a headset test plan. A saved value, a compiled renderer and an accepted OpenXR submission each answer a different question. None alone proves that the headset displayed a smooth frame.

## What the automated checks cover

The player menu test extracts 328 directly referenced configuration members from F1 and its included panels, excluding developer-only controls. It changes each member, checks for a nondefault value after saving, reloads the actual file and selects the same profile. It covers seven MCC profiles and Reclaimer's Halo 3 profile, for 2,624 comparisons. One member can represent an entire array. Indirect controls, buttons and engine behavior are outside this count. The separate player configuration test checks legacy files, including a retired horizon preference next to a saved smoothing value.

The stereo tests cover host selection, fresh and stale pairs, borrowed versus copied depth, partial reconstruction, rate accounting and camera reprojection. The Windows build does not run MCC, Project Reclaimer, an NVIDIA driver or a headset.

## Rendering paths

| Game | Evidence required for an NVIDIA frame | Game brightness |
| --- | --- | --- |
| CE Classic and Anniversary | Same prepared frame and leased pair of color, depth and cameras. A change of depth history resets generation. | Eye resolve |
| Halo 2 Classic and Anniversary | Current synchronous pair with matching depth. Classic uses its own projection. Anniversary validates the Saber camera, reversed-Z world projection and rotation-projection product. Repeats and mixed graphics modes are ineligible. | Eye resolve |
| Halo 3 | Both captured raster eyes and both depth copies match the prepared frame. | Existing engine control |
| ODST | Same raster checks using the ODST generation. | Existing engine control |
| Reach | Both current eye serials under the active render access, with depth from the corresponding eye windows. | Existing engine control |
| Halo 4 | Matched prepared pair from the Halo 4 renderer and two current depth copies. | Eye resolve |
| Project Reclaimer | Halo 3 renderer, including converted ODST levels. Native canvas or two reconstructed eyes. | Existing engine control |

The shared brightness adjustment is a linear color gain in the existing image processing pass. It is applied once, including when DLSS uses a combined sharpening pass. The standard profile value is 1.11. Set 1.00 for unchanged brightness.

## Settings with narrower scope

- Desktop rotation smoothing, eye choice, framing and spectator motion blur use the shared gameplay viewer. Level horizon was removed and its old value is ignored. Match submitted headset eye follows the raw eye crop and bypasses custom rotation smoothing, FOV and vertical framing. Zoom and theater have separate framing.
- Match MCC window uses the actual game window. A forced 16:9 image can have bars there. Use the dedicated 2560 × 1440 spectator window for a matching OBS source.
- Independent capture HUD and visor-region editing use Halo 3 and Reclaimer widget data. Other games retain their own HUD handling. The capture crosshair has a separate control.
- Draw distance can apply in Halo 3, ODST, Reach and Halo 4 when the engine variable is found. CE and Halo 2 keep their stock distance. Bloom controls belong to Halo 3, ODST and Reach. The weather controls are for Reach. Autoexposure override is for ODST.
- Game motion blur control applies to CE Anniversary, Halo 3, ODST and Reach. Spectator blur is separate. Reclaimer host panels, window sizing and flight settings belong to Reclaimer.
- Visibility-mask probing reports runtime support. It does not cull hidden pixels.

## Headset verification

1. Keep the existing config. In F1 under Picture, open Optional temporal upscaling. In MCC use **NVIDIA DLSS Frame Generation 2x (MCC)**. In Reclaimer use **Stereo frame generation** and select **NVIDIA DLSS Frame Generation 2x**. Each host remembers its own choice. Leave mono rendering and debug view off.
2. Start with generation off, play a repeatable scene for 30 seconds, and check **Last gameplay** in F1. Close F1 after each change. Repeat with generation on, first at native resolution and then with DLSS upscaling enabled.
3. At 90 Hz the target is 45 real plus 45 generated frames per second. Check the actual split. Zero generated means no generated views counted in that sample. The log records the selected host and title, NGX startup, reasons for real-only fallback and the OpenXR acceptance rate. A headset rate alone cannot confirm generation.
4. Compare distant fences, moving players and the HUD during head turns. This implementation uses camera motion from depth plus NVIDIA optical flow. It has no native per-object velocity buffer. Record shimmer, doubling, latency and frame times in the same scene.
5. Check pauses, zoom, menu transitions, recentering and level changes. Test CE and Halo 2 graphics switches, then change games without restarting MCC. Look for stale frames, displaced HUD elements, brightness jumps or a failure to resume generation. Repeat a Halo 3 scene after switching back.
6. For spectator testing, compare smoothing at zero and a high value with Match submitted headset eye off. Check both eye choices and vertical framing. Compare the main window and the dedicated 1440p output. Test the independent HUD only where supported.
