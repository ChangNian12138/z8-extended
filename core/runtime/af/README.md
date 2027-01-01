# Shared AF services

The module registry requests two services. The compiler and hook installer
use the same plan. `core/pipeline/af_services.py` lists shared translation
units by basename, including units kept alongside their original ARM64
intrinsics or assembler includes. `native.owner` assigns those units to
the automatically placed core range. A service selects no menu item and sets
no feature bit.

| Selected module | Services | Module-specific behavior |
| --- | --- | --- |
| `ai-af` | `af-runtime`, `af-people` | Subject policy, enhanced B1, HD menu, Route B and optional non-bird IPU models |
| `face-priority` | `af-runtime`, `af-people` | Gallery, enrollment, recognition models, A0 and VIP selection |
| `bird-af` | `af-runtime` | Bird finder, tracking, scheduler and AF packet override |
| `pose18` | `af-runtime`, `af-people` | People-mode pose decoder and torso-to-head assistance |

With all four omitted there is no AF worker or AF hook. The remaining UI
consumers link to the inactive playback and overlay functions in
`core/runtime/af_absent.c`.

## Single CPU1 worker

The task ABI lives in `task.h`. Both worker implementations include
`platform.inc` (RTOS, memory and pool access), `frames.inc` (context
publication, Layer 0 snapshots, crop workspace and bounded strip copies)
and `start.inc` (one-time startup). These are included once per build.

* With Face Priority, `modules/face-priority/integration/z8_faceprio_worker.c`
  runs the combined scheduler and owns the gallery and enrollment buffers.
* Otherwise, `worker.c` runs only the selected bird, people or HD tasks.
  The frame context excludes the recognition and enrollment buffers.

The `z8_faceprio_worker_start_once` entry and `z8_fp_*` frame functions keep
their existing ABI. They use the same task priority, stack, Pool 0 lock,
cache maintenance and frame publication rules in either build.

## Routing

`af-runtime` supplies Layer 0, B1/L4, IPU loading and the Core 2 transport.
`af-people` adds the people crop coordinator and video power hooks. The A1
trampoline dispatches to the policy and VIP callbacks independently. Only
Face Priority uses A0 or runs the body recognition model. Both the load
queue and the direct loader reject model families without a consumer.

The bird switch uses the existing AFOPT field. Without `ai-af`, changing
that field preserves the stored policy and master switch. Pose can request
People mode while enabled without saving an HD preference. With enhanced
AF off, pose follows the camera's primary, respects manual override and
custom areas, and submits a matched head estimate through the same B1/L4
mailbox used by the combined build.
