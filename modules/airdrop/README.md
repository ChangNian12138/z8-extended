# AirDrop in still playback

The full profile includes this optional module. Its setting starts at **Off**. Other profiles can select it with `--enable airdrop`. Use `--disable airdrop` to omit the menu row, handlers and playback hooks.

The sender requires a compatible Z8 `FWEXT/AIRDROP.BIN` on a card. This repository does not include the external Linux package, radio firmware, kernel modules or camera firmware. Only use a trusted package. The loader checks the payload format and CRC, which do not authenticate its origin.

1. Turn on **Z8 Extensions → AirDrop**.
2. In full-frame playback, open a JPEG or HEIF image. For a NEF pair, the sender uses the accompanying JPEG or HEIF. It skips movies and NEF-only records.
3. Tap the white, black-outlined AirDrop symbol above the photo details on the rear monitor to start discovery. You can then switch to the viewfinder and use the physical controls. Outside the picker all playback buttons keep their original functions, including OK, zoom and the Live Photo REC shortcut.
4. Tap a device or use up/down to select a nearby Mac and press right or OK. The confirmation names the device over the dimmed photo. Press OK or tap **OK Send** to send. A repeated OK within 0.6 seconds of choosing the device is ignored.
5. MENU returns to the device list from confirmation. Left or MENU exits the list. During transfer only MENU cancels the request, or a tap on its guide.

On the LCD, slide across receiver rows to move the highlight. Release and tap to choose. Moving off Send disarms the press even if it returns to the same button. Switching displays also cancels a pending touch. The EVF uses physical keys only. On a full 1280×960 EVF canvas the overlay uses the 1280×852 photo area, centered vertically. A supplied logical canvas is used directly.

The two card settings slots use the `ZAD2` format. Earlier `ZAD1` settings, including the test-only Demo option, are ignored so neither slot can silently enable the radio after migration. Re-enable AirDrop once after upgrading.

## Live Photos and bursts

The **i** guide at the lower left shows what will be sent. Tap it or press **i** in the picker or confirmation dialog to switch between **LIVE** and the still format. A change on the confirmation screen cancels any pending tap on Send.

* A native Live Photo starts in **LIVE** when the selected original, the transaction manifest and the movie's content identifier agree. A deferred still copy is optional. Pairing happens on the outgoing stream and leaves the original on the card unchanged.
* For a JPEG burst, the sender looks for at least five consecutive frames with consistent orientation, Nikon metadata and subsecond capture times. The suggested clip can include neighboring images. It starts in **STILL**. Check the frame count before selecting **LIVE**.
* Missing or inconsistent pairing data leaves the single photo available. The sender rechecks the selection after confirmation. A changed pair stops the transfer.

The external companion must support both the native and burst commands before its packager advertises bit 1 (`Z8_AD_BLOB_FLAG_LIVE_PHOTO`) of the header flags. SHM version 2 alone also describes earlier still-only packages. With one of those packages, choose **STILL**. A **LIVE** request reports a file error before streaming any image data.

## Implementation and verification

The settings row uses the shared menu's binary control. The playback overlay follows two stock playback pages: the receiver list uses the geometry of the **i** menu popup, and every other state uses the translucent dialog of the delete confirmation. It is drawn on the LCD or EVF with the camera's language setting. Key guides are boxed only on the touch screen. It supports English, simplified and traditional Chinese, and Japanese. Receiver names use the sender's 16-character ASCII field. Registration and display names do not verify device identity.

During transfer, the panel distinguishes preparation, connection, the receiver's decision and the final reply when the companion reports those phases. Progress stays below 100% until completion. If the rounded MiB counters would appear equal, the panel shows a status message. The camera accepts completion only after the companion has acknowledged the current request and consumed the final slot, with the expected byte count. The sender's reply cannot verify a later import into Photos.

The worker reserves queue space for acceptance, final progress and completion. It can skip intermediate updates while the display is busy. The default producer checks the shared slot every 10 ms. Defining `Z8_AD_EARLY_CREDIT` when compiling the controller enables an experimental check at 4 ms after each nonfinal chunk, followed by a 6 ms wait on a miss. The benefit depends on the timer and the card. The additional wakeups may cost power.

The controller accepts `-DZ8_AD_BODY_CHUNK_KIB=128` for legacy readers, `160` or `192` (default). This setting changes the maximum read only after acceptance for a single still or a native Live Photo's still and video. The 256 KiB shared window has one 192 KiB data slot. Loader, CRC, burst frames and burst key images retain the 128 KiB limit. Larger chunks can reduce handoffs and increase the time spent in one card read. Throughput and cancellation latency depend on the card and companion.

For an unknown reader, build with the explicit 128 KiB override. The shared version alone does not establish the reader's buffer capacity. Use a larger value only after verifying both reader paths can consume that many bytes per slot. There is no negotiation or automatic retry at a smaller size.

Run `python3 -B -m unittest discover -s tests -p test_airdrop.py -v` from the repository root. The tests compile the freestanding target, exercise host-only playback with mock radios and cards, and generate previews in a temporary directory. These tests do not verify reception by a Mac.

## Attribution

This Z8 adaptation is based on [kaconAh/zr-airdrop](https://github.com/kaconAh/zr-airdrop/tree/59548f2c22db7ca12cb0c7918e92a7ac5ad0c055). The upstream source is GPL-2.0-or-later. This port uses GPL-3.0-only for its code. The port changes the firmware bindings, playback, UI, external package loader and session lifetime.

The firmware build regenerates MENU, OK, i, the (!) sign and the list arrow from the supplied C3.11 MAIN. CJK builds generate the playback subset from the stock HIF faces and the fitted Stage 3 supplements. Keep generated headers in the build directory. For the same rendering in the host tests, set `Z8_STOCK_MAIN` and `Z8_AD_HIF_DIR` to the decoded MAIN file and the matching Stage 3 fonts directory. Without the firmware fixture the host tests use text placeholders for stock controls.

The fallback playback text coverage data in `src/airdrop_font.inc` is generated from the [bundled Noto Sans SC](../../third_party/noto-sans-sc/) and retains the [SIL Open Font License 1.1](../../third_party/noto-sans-sc/OFL.txt). Regenerate it after editing `src/labels.h` with `python3 modules/airdrop/make_font.py` using Pillow and fontTools. Normal builds need neither library for the overlay.

AirDrop is a trademark of Apple Inc. This independent project has no affiliation with Nikon or Apple.
