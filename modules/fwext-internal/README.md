# FWEXT on internal NAND

**Experimental, disabled by default.** Use synthetic data on simulated media. Camera-specific block ownership, hardware erase behavior, lifetime and recovery remain unverified. The v2 allocation excludes both Q8 resource plans, their alternate blocks and their anchors. It does not read, migrate or erase the previous experimental store in Q8 space.

A development build with `--enable fwext-internal` includes a **write-capable** driver. For inspection only, define `FWEXT_INSPECT_ONLY` for both [store.c](store.c) and [nand.c](nand.c). That variant stays in Card mode, rejects all storage commands except inspection and compiles out the driver's NAND program and erase operations. This restriction covers the extension store only. It does not prevent firmware installation or ordinary card writes.

## Menu flow

Open **Setup Menu → Z8 Extensions → Diagnostics & Reset**.

1. In **Card** mode select **Internal storage → Check without writing**. The scan covers 18,432 pages. Expect **Blank** on a new fixture. **In use** means at least one page passed the store's ownership checks. Stop on unexpected use, **Failed** or **Unavailable**. Blank pages alone cannot establish exclusive ownership.
2. **Import to body** starts on **Cancel**. The base import includes models, settings, LUTs and C64. The other choices add face data, programs, or both. Only import programs from a trusted card. Keep power and the active card in place until **Imported** appears. The source is the selected card's `FWEXT/` directory. Back it up separately.
3. Select **FWEXT next boot → Internal** and restart. An internal snapshot can activate the runtime without a card. A physical `SAFE.FLAG` at the card root takes priority in either mode. Removing the card directory alone only disables the runtime in Card mode.
4. Before another import or maintenance, select **Card**, restart with an active FWEXT card and keep it inserted. Import replaces the visible snapshot, including internal-only changes. There is no merge or reverse sync.
5. Use **Internal storage → Reclaim space** to compact settings and the journal and free unreferenced blocks. **Erase internal faces → Erase now** requires a second confirmation that defaults to **Cancel**. Wait for **Reclaimed** or **Erased** respectively.

If interrupted before publication, the previous snapshot remains authoritative. Repeat the intended command after a clean mount. After publication, **Resume** blocks internal boot and further changes until **Resume cleanup** succeeds. It continues the previously confirmed operation, including an erase. Invalid headers, torn pages, foreign data, failed erase verification or excessive ECC corrections can require offline intervention. Never force an erase to recover space.

## Data and privacy

- The [allowlist](store.c) includes known models, film grain, voice data, core and module settings and `.cube` files at the root or under `LUTS/<category>/`. Use printable ASCII components up to 31 characters and relative paths up to 63 characters. Unsupported names may be skipped. Each LUT is limited to 2 MiB and each model to 8 MiB. Import checks sizes, paired files and consistency between two reads. Consumers validate their own formats. The legacy face worker inputs `FACEPRIO.CFG` (up to 255 bytes) and `FACEMDL.BIN` (39,152 bytes) are read-only resources. Face identities are imported separately.
- The active source owns settings and gallery edits, including later enrollment even when import skipped faces. Missing managed files and failed writes do not redirect to the card. Switching sources never merges changes. Reimporting replaces the visible snapshot, so an omitted companion also disappears from that snapshot.
- Internal C64 uses the same picture and movie slot format as the card. It scans the newest `SCxxxxxxxx.REC` header and imports only the generations that still own records. The header, store identity, entry CRCs, file footer and referenced slots must agree. A broken latest generation or missing dependency aborts import. The card reader's recovery behavior remains available in Card mode. A successful slot commit drops obsolete generations from the index. Reclaim space later to erase retired pages. Selector changes use `SCSEL0/1.CFG`, and drive preferences use `SLTCARD0/1.CFG`. C1–C9 stay with the camera.
- Film simulation loads `ZF_GRAIN.BIN` and `FLMREC0/1.CFG` from the selected source. Storage also accepts `UI01.ZUI` through `UI32.ZUI` and `UISET0/1.CFG`. The UI plugin manager must be integrated separately for those files to affect rendering.
- The program options include `AIRDROP.BIN`. Individual modules retain their existing runtime checks. File checksums do not establish publisher identity. When Internal is active, an inserted card cannot supply a missing companion. Executing a program still requires its feature to be enabled.
- Capture files, playback media, exported images, logs and the clip-specific Gyroflow job list remain on the card. The job list holds paths to recordings and can match unrelated clips after a card change. AirDrop still needs a photo to send. Physical safety and diagnostic flags are never imported.
- Face data is **unencrypted**. Finish pending gallery transactions before importing faces. Switching sources, deleting a face, reimporting or reclaiming space does not guarantee removal of old copies.
- Explicit erasure excludes `FACEGAL.BIN`, `FACEGAL2.BIN`, `FACETHM.BIN`, both paired backups and `FACEPAIR.TXN` from the replacement. It cleans both banks, including abandoned writes, while retaining settings and static resources. The driver checks each erased page with ECC disabled for all-ones data across 2,048 bytes and 24 accessible spare bytes. **Erased** requires successful cleanup and a final journal commit. The card, earlier layouts, inaccessible spare bytes, remapped blocks and other copies are outside this operation. This is not certified forensic sanitization.

The [shared settings pair](../../docs/settings-store.md) is imported with base settings. With imenu-rows, this also covers lower-row assignments. The separate raw imenu-nand backend takes precedence only when explicitly selected.

## Storage model

The 288 fixed blocks contain two 40-block banks and a shared 208-block pool. Each 2,048-byte page reserves 12 bytes for a format tag, relative page number and CRC32. The store supports 320 files. Each bank has 128 journal pages and about 4.72 MiB for mutable data and indexes. Writes append until manual reclamation. A journal slot is reserved for returning to Card mode.

The shared pool has about 25.85 MiB for immutable files. Imports reuse byte-identical content. Changed files need contiguous free space alongside the live version. Reclamation releases whole unused blocks and leaves partly occupied pool blocks in place. Large replacements can still report **Full**. There is no wear leveling.

The driver validates chip geometry and the existing controller state under the stock lock. It refuses to erase blocks referenced by the live generation or containing unknown pages. The new root is published only after copying and verifying data. A pending record protects the subsequent cleanup.

## Host checks

Run `bash tests/ui/menu.sh fwext` for navigation and translated statuses. The host C suite builds [storage tests](../../tests/test_fwext_store.c) in both modes with zlib. A [mock controller](../../tests/fwext_controller.h) exercises the production driver, including last-page faults, spare bytes, ECC errors, interrupted imports and cleanup recovery. Host tests cannot establish physical NAND persistence or reliability.

The [C64 integration suite](../../tests/test_fwext_slots.c) drives the actual slot state machine through this store, including dependency validation, multi-file edits, selection journals, deletions, collection and failed publication. The AirDrop host suite checks that internal mode cannot silently load a card program.
