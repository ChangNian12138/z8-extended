# Internal i-menu settings for C3.11

Experimental and off by default. Build a development image with `--enable imenu-rows --enable imenu-nand`. The card-backed variant needs only `--enable imenu-rows`.

**No hardware qualification.** The current layout assumes exclusive use of physical erase blocks 1200–1202 on a specific controller and geometry. Blank reads alone cannot establish ownership. Verify the allocation against the target camera, factory maintenance and alternate resource layouts, including any new spare mappings, before considering a hardware trial. Physical program, erase, power interruption and wear remain untested.

## Data and recovery

- The same f1/g1 editor serves both variants. The first twelve slots stay with the camera's native settings. Each snapshot holds twelve extra assignments per mode and bank, 96 values in total. No card settings are read, migrated or changed by this backend. The existing diagnostic file paths and card rotation are unchanged.
- Only the background worker accesses the controller. A confirmed empty slot or missing extension directory permits the internal worker. A physical safe flag at boot suppresses it. Changing a tile during a save leaves another save pending. A reset before a save finishes can lose the latest change.
- Each of the three blocks holds 64 pages of 2048 bytes. One page contains an IMN5 tag, relative page number, a 108-byte IMG1 record with sequence and CRC32, erased padding and a footer. There is no separate commit log. A cold scan reads up to eight pages per tick and selects the newest complete record. A blank store stays blank until an edit.
- Each save goes to the next usable block. When that block is full, the worker reads back the surviving snapshot and checks every victim page under the controller lock. Only a full block of older valid records can be erased. The worker checks every erased page, including the 24 accessible spare bytes, and verifies each new snapshot before advancing.
- A recognizable torn record or a gap retires its block. Two retired blocks, unrecognized data or a controller error stop the store. An unsuccessful initial scan leaves the stock menu. A failed save leaves the edit in RAM and stops further writes until restart. No automatic card fallback or forced erase is provided.

The host suite in `tests/run_host_c_tests.sh` exercises the controller against simulated NAND. A standard emulator without matching NAND can check the stock fallback, but cannot validate persistence on hardware.
