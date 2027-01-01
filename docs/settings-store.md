# Shared extension settings

The worker loads the newest valid snapshot from `FWEXT/Z8SET0.CFG` and `FWEXT/Z8SET1.CFG`. The files belong to the current card or the selected internal FWEXT store. Changing the source loads a separate set. Import to internal storage replaces its visible snapshot. Back up the entire FWEXT folder before migrating.

## Coverage

The pair contains persistent manifest settings, Live Photo, FilmSim switches, LUT gates and dial assignments, portrait video, S&Q, the C64 selector, face preferences, AF strategy and the extra shooting i-menu rows. The optional raw imenu-nand backend takes precedence for those rows only. Session-only settings have no key. A disabled feature's existing snapshot records survive saves by other features.

The boot drive selector (SLTCARD) must be available before source selection. The LUT path journal (FXPHOTO), film recipes (FLMREC), UI package preferences (UISET), custom subject policy, recording jobs and C64 archives keep their own protocols. Models, LUT data, face identities, wake profiles, credentials and logs are separate.

## Migration and recovery

A missing logical record falls back to the old file of that name on the same source. Existing module decoders still check their own version, checksum and ranges. The next successful settings save carries loaded records forward. Old files stay in place and are no longer updated. A rollback reads older preferences. Keep legacy files for features that have not yet been loaded.

CFG1 uses four little-endian 32-bit fields (magic, generation, entry count and IEEE CRC32 with the checksum field cleared). Each of up to 64 entries occupies 144 bytes, including a 13-byte NUL-terminated logical key, one length byte, two reserved bytes and a 128-byte payload area. The worker writes only the used prefix to the opposite bank, closes it and checks the generation and checksum on readback. A torn write leaves the prior bank available. An inaccessible or unrecognized bank blocks writes. With a valid peer it permits read-only recovery. Capacity exhaustion refuses a new key without evicting existing entries.

This format trades extra bytes per save for fewer files. The internal journal still requires periodic reclamation. The host suites exercise simulated flash and interrupted card writes. They do not establish physical wear, endurance or boot timing.
