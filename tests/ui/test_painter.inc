/* SPDX-License-Identifier: GPL-3.0-only */
/* Force-include in the display tests. On a host native_display.c would
 * otherwise compile the RPC lock and the GPU fence into no-ops. */
void mock_rpc_lock(void);
void mock_rpc_unlock(void);
void mock_vg_finish(void);
#define Z8_VG_RPC_LOCK()   mock_rpc_lock()
#define Z8_VG_RPC_UNLOCK() mock_rpc_unlock()
#define Z8_VG_FINISH()     mock_vg_finish()
