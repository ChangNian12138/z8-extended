# Human pose head AF

Select `--enable pose18` at build time. The default profiles omit this module and use the standard XM6 Core 2 image. The optional image also runs the original eye path. A matching eight-registry BC2U v7 `FACE_C2.BIN` is required for pose inference. Model weights are separate from this repository.

In the camera menu, enable **Human pose head AF** and **Back-turn head anchor**. Select the People subject and enable the Core 2 face path. The status row shows the inference count, applied head anchors and most recent Core 2 execution time in milliseconds. The switch defaults to off.

The People worker uses neck and shoulder measurements for a tracked body when native eye, face and head indicators are absent. It can hold an observation for up to two frames, following that same torso. It never creates an eye detection. An unrecognized tensor layout leaves pose output disabled. A change of mode or a cancelled shutdown invalidates previous results.

With **Live overlay** set to **Skeleton + HUD**, the pose model also runs while an eye, face or head is followed, only to draw the main person's joints and torso frame. Focus is not affected. The model gets at most every second Core 2 tick, or one tick in four while the eye pass is busy with small or close faces. Joints stay on screen for up to four ticks. When a pass finds fewer than six joints, the next one looks at a 1.7 times wider (or again the close) part of the picture. The camera draws joint squares for the main person only, without connecting lines.

## Validation

The host tests exercise synthetic back turns, native detection priority, expiry, concurrent menu changes and metadata validation. The stock integration test checks the standard and optional Core 2 payloads independently. Verify subject tracking, optical focus and timing separately on hardware. This feature is experimental.
