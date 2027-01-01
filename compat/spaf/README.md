# `compat/spaf` — Single-Point AF Subject Detection (v36-lite) external adapter

> **Experimental / optional.** Pass `--with-spaf <checkout>` to build this
> single-point AF extension from stock firmware with the selected modules.
> The standard builder handles placement, ownership, identity and packaging.

## What it adds

- Subject detection in **Photo Single-point AF**, with the AF point box and the
  detection box coexisting.
- Extension entry **Custom Settings → a Focus → Active subject detection options** at the end of the group, with
  per-mode checkboxes and immediate redraw on toggle.
- Mask persistence in the stock setting-save gap (the same technique as the
  upstream project and the real-camera-verified K5 port).
- NFP `v0.5.2` coexistence: when the build contains the NFP opengate Q3 hook, its
  site and stub return are detected dynamically and relocated.

## Origin

- Feature/data: [South-Bridge/z8-single-point-subject-detection](https://github.com/South-Bridge/z8-single-point-subject-detection)
  `v36-lite`, GPL-3.0. 1,552-byte menu/UI core and 7,600-byte arena.
- z8-extended adaptation: relocates the core/arena into the registered alias-free
  `spaf_core` bank (`0x40948000..0x4094B000`, declared in
  `modules/registry.json` and covered by `scan_physical_aliases_dual`), rewrites all
  branches/ADR/ADRP into the old unit ranges, moves the title message id from 3137
  to `0xFAD`, dynamically chains the current menu text handler, and gates
  the menu-text, producer-S1 and dual-box-S2 entries on z8-extended safe bypass.
- **No upstream source tree, firmware, keys, models or prebuilt byte diffs are
  checked into this repository.** The adapter reads only the unmodified external
  checkout's `data/` directory at build time.

## Usage

```bash
# 1) Unmodified external checkout (only needed at build time)
git clone https://github.com/South-Bridge/z8-single-point-subject-detection.git /tmp/z8-single-point

# 2) normal z8-extended full build with the adapter
python3 -B build.py \
  --stock /path/to/Z_8_0311.bin \
  --output-dir build/z8-extended-full-spaf \
  --profile full \
  --with-spaf /tmp/z8-single-point \
  --version 04.71 --tag p3
```

For a full build with NFP `v0.5.2` (3D LUT + Bird AF + SPAF + NFP), add `--with-nfp /path/to/NikonFirmwarePatch` as usual.
When building `z8-extended` without `--with-spaf` for a separate downstream SPAF composition pass, pass `--bird-spaf-gates` so `modules/bird-af/bird_areas.S` compiles with `-DZ8_SPAF`.
The adapter is applied after the normal build has produced its MAIN and before the
final identity/build-id stamp, then the build id is recomputed. The output package
remains a standard complete-profile package; `verify.py --check-package` and the
package verifier accept it.

Menu path:

**Custom Settings → a Focus → Active subject detection options → Single-point AF**

This unnumbered extension row is a sibling of a16, not an item inside the
focus limiter. The Z8 C 3.11 [stock subject type setting](https://onlinemanual.nikonimglib.com/z8/zh-cn/focus_31.html)
remains authoritative. A disabled subject type stays off.

### First use and upgrades

The adapter treats a zero saved word as an uninitialized page. The AF decision,
checkbox list and first toggle all start with the same v36-lite defaults:
photo `0x5F0` or movie `0x6F0`. This covers the wide areas, Auto-area and
the corresponding 3D-tracking or subject-tracking mode. Single-point and
dynamic-area modes remain opt-in. Reading settings performs no initialization
writes. Existing nonzero selections are retained independently per page.

Clearing the last checkbox writes `0x80000000` in the same word using the
existing save path. No mode uses this bit. Older all-off choices encoded as
zero cannot be distinguished from unused settings and must be cleared once
after upgrading. A failed settings transaction may revert on reload. Cold
boot, bank changes and high-bit persistence still need hardware tests.

Run the synthetic instruction checks with Unicorn installed using
`Z8_SPAF_ARM64=1 python3 -B -m unittest discover -s tests -p test_spaf_defaults.py`.

## Dynamic compatibility

- `_relocate_unit` re-encodes **every** B/BL/B.cond/ADR/ADRP against the new PC,
  including calls/returns to stock addresses (e.g. the S2 stub's
  `b 0x403852C8`).  Leaving external branches unchanged biases them by the
  relocation delta and breaks menu/AF paths when SPAF is active.
- The adapter reads the handler at `0x4032E130` after the other selected
  modules and WAV. The miss path and safe-mode path both return to that
  handler. The build manifest records it as `compat_spaf.text_chain_target`.
- The registry pins four input digests for v36-lite. The builder normalizes
  CRLF in JSON files, checks their schemas, stock preimages and offsets,
  then verifies the relocated entry points and continuations in the final MAIN.
- The NFP Q3 site/stub are detected from the built image (not hardcoded to
  `0x40951534`); the relocation happens only when the hook is present.
- Title message id 3137 (claimed elsewhere) is moved to `0xFAD`, which is free in
  both pure and NFP builds.
- The SPAF bank is registered in `modules/registry.json` and audited by
  `audit_bank_overlaps` and the post-apply `scan_physical_aliases_dual` check.
- The menu-text, producer (`0x40DFF688`) and dual-box (`0x403852C4`) entries test
  z8-extended's `Z8NfControlState.magic/safe_bypass`; when `SAFE.FLAG` or no-card
  safe bypass is active they replay the original handler/call/cmp instead.
  Limitation: the upstream spans also rewrite factory tables/AF code in place, so
  safe bypass suppresses the SPAF runtime entries but does not restore every
  byte-level table edit (unlike z8-extended's own native modules).

## Validation status / limitations

- K5 `04.71.k5` port: real-camera validated by the port author (detection box +
  AF point coexistence, checkbox refresh, persistence, NFP retained).
- This z8-extended adapter: static relocation/preimage checks plus application to
  local full and full+NFP `04.71.p3` builds. **Not yet real-camera validated.**
  Coexistence with `modules/ai-af` Hook B1/L4 (`0x40DFF990`), VIP Plane 3 blue box
  (`0x40380A9C`) and NFP v0.5.2 still needs QEMU and real-hardware regression.
- Rebuild with the external checkout when z8-extended changes the relevant AF/menu
  spans; preimage mismatches abort the build instead of silently corrupting code.
- Bootstrap/recovery: keep the official stock update for rollback. Do not combine
  this adapter with the retired `0x40A06000..0x40A10000` window — that region is
  forbidden (legacy movie-hook physical alias).

## License

GPL-3.0-only. Single-point AF data is GPL-3.0 from South-Bridge; this adapter is
GPL-3.0-only. See [NOTICE.md](NOTICE.md).

---

## 中文摘要

`compat/spaf` 是 South-Bridge 单点 AF 主体侦测 `v36-lite` 的 **外部动态适配器**。
仓库不保存任何二进制 diff；通过 `build.py --with-spaf <外部仓库路径>` 读取外部
`data/` 并在完整版构建上动态重定位：

```bash
python3 -B build.py --stock /path/to/Z_8_0311.bin \
  --output-dir build/z8-extended-full-spaf \
  --profile full --with-spaf /tmp/z8-single-point \
  --version 04.71 --tag p3
```

- 「活动拍摄对象侦测选项」是扩展在 a 对焦组末尾追加的同级项目。a16 仍是对焦限制器。
- 照片与视频分别读取保存值。空白页采用扩展默认值，读取不写设置。单点和动态区域需主动勾选。机身主体类型为关闭时仍维持关闭。
- 取消最后一项会在原设置字中保留全关标志。旧版主动清空与未初始化都为零，升级后需要重新清空一次。真实断电、设置库切换和保存失败后的行为需实机确认。
- core/arena 重定位放进注册过的 `spaf_core` bank `0x40948000..0x4094B000`，经过
  `registry` 重叠检查和 `scan_physical_aliases_dual` 物理别名门禁。
- 动态读取当前 `0x4032E130` 的菜单处理器并串联。启用 WAV 时先交给 WAV。检测 NFP
  `Q3_CODE` 钩子并重定位；标题 message id 从 3137 改到 `0xFAD`。
- 菜单文本、S1 producer、S2 双框入口加入 safe-bypass 门控；但上游原地改写的
  工厂表/AF 代码不会在 safe bypass 下逐字节恢复（限制）。
- K5 版本已真机验证；本 z8-extended 适配层做了静态校验和本地完整版应用，
  **尚未真机验证**，`ai-af`/VIP 蓝框/NFP 共存需 QEMU 和真机回归。
- 严禁再使用 `0x40A06000..0x40A10000`（已退役物理别名禁区）。
