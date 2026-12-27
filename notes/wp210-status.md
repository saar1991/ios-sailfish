# WP210 iOS port: status notes (updated 2026-11-14 22:30)

Working notes so the state survives session resets. Times are local
(Asia/Jerusalem) unless stated. The newest state is at the top; the older
notes are kept under "History" at the end.

## Summary

- **Hardware:** Oukitel WP210, SoC MT6896Z/CZA (Dimensity 8200) per its device tree. The repo calls the platform "MT6895".
- **Software:** iOS 16.7.16 (20H392), iPhone 8 (D20) userland. The UI is laid out at 750x1334.
- **Display:** drawn by the `sweetgl.dylib` shim (Mesa softpipe, all on the CPU), injected into backboardd.
- **Status:** iOS boots to the home screen with correct colours and rounded corners. It is usable but very slow: taps, Home presses and swipes lag by seconds, and heavy screens take seconds per frame.
- **Cause found:** CoreAnimation draws each frame as about 85-110 mostly full-screen layers, and softpipe interprets every pixel of every layer (see "Why the UI is slow").
- **Work in progress:** CPU fast paths in the shim for CA's simple draws (`SGLFAST`).
  - The first version (bb529ae) matched softpipe exactly but did not raise the frame rate: it covered too little, and its loop was slow.
  - **eed85c5** widens it (half-float colours, straight-alpha blending) and makes the loop much faster. It is pushed and waits for the CI build.
- ~~**Also open:** Control Center draws without its background~~ fixed in later runs (see wp210-a55-step run).

## Phone state now

- **Shim installed:** build **e0ea1da** (`f2f7b4b4edfd025d6c1802bf9a744e893a4a2baa08bfc731bf26c719466d3604`), `INSTALL VERIFIED` at 19:46 (field-level check passed).
  - It replaced eed85c5 (`141eb8a7…`), whose backup is `/data/local/tmp/sweetgl-check.9BMeTY/before.bin`.
  - Check what's installed, read-only, from Android:
    `adb shell "su -c '/data/adb/magisk/busybox dd if=/dev/block/sdc bs=4096 skip=122729397 count=4202 iflag=direct 2>/dev/null | sha256sum'"`
- **boot_a:** `wp210-boot-fast1.img` (`SGLFAST=1`, which self-checks since e0ea1da), flashed again at 19:46 for the e0ea1da run.
- **Boot images in `C:\Users\artzi123\Downloads\wp210-shim`:**
  - `wp210-boot-fast2.img`: verify mode, 7442432 bytes, built 17:17
  - `wp210-boot-fast1.img`: speed run

  Both use the k-watch kernel (wp210-auto-input 6c51db1, `kernel.development.sweet` `1ca9bd9b…`), `wp210.adt` with 8 cores, the stock `boot.img` (`74d48f32…`) and `notes/bootargs/args-fast2.txt` or `args-fast1.txt`. Those are `args-freq.txt` plus `SGLFAST` in sweetenv, with `sweetperf=2`, `wp210auto=90`, `wp210cpumhz=2400` and `sweetprof=backboardd,SpringBoard`.
- **Settings on the phone:** Reduce Transparency and Reduce Motion are on.
- **Backups:**
  - original pre-BGRA shim `2db9d1eb…`: PC copy in `C:\Users\artzi123\Downloads`
  - BGRA shim `309a61d7…`: `before-bgra.bin`, on the PC and on the phone
  - the allocation files (`sweetgl-diag-<commit>-allocation.bin`) for each install were pushed from `C:\Users\artzi123\Downloads\wp210-shim`; keep them there
  - every install keeps the replaced shim as `before.bin` in its `/data/local/tmp/sweetgl-check.*` folder

## Branches

| Branch | Head | What |
|---|---|---|
| `main` | 1465988 | BGRA upload for format-0 4bpp IOSurfaces (the copy-error fix) |
| `sweetgl-diag-0x502` | af43d32 | shim work on top of 1465988 (table below); softpipe builds with workflow `sweetgl-sw` |
| `llvmpipe-test` | c5543ad | llvmpipe testing, made 2026-11-16 from `sweetgl-diag-0x502`: build with workflow `sweetgl-llvmpipe` (LLVM + Mesa with llvmpipe); llvmpipe-only shim changes go here, softpipe work stays on `sweetgl-diag-0x502` |
| `wp210-auto-input` | 6c51db1 | kernel patches 0204-0207, `mkadt.py --bigfirst` |
| `wp210-a55-step` | 91bd138 | 0208 cpufreq step; 0209 once-a-second clocks, domain 1 re-requested when halved; 0210: no more domain 0 re-requests, the DSI waited for (DSI_INTSTA bit 31) before writing the panel buffer and before START, planar surface layouts logged (`SWEET PANEL:` / `SWEET SURF: id N fmt … plane …` lines); 0211: frames started on the panel's TE when found (`SWEET TE:`), wallpaper image bytes logged (`SWEET PIX:`); 0212: large images sampled once a second while booting; 0213: their bytes at lookup and free; 0214: wallpaper file opens (`SWEET OPEN:`); 0215: without poster descriptors; 0216: posters' RuntimeSnapshot .atx hidden from readers (`sweetsnap=0` keeps them); 0217: 0216's use-after-free fixed; 0218: launchd/mediaserverd syscall counts (`SWEET SYS:`), black-rectangle scan of presented frames (`SWEET BLACK:`); 0219: launchd's received messages, mediaserverd's port flags; 0220: `sweetjit=NAME` (code-signing enforcement off for NAME, for llvmpipe); 0221: the presenter copies the swapped surface before the slow panel copy, swaps wait for that copy (`SWEET COPY:`, `sweetfb_stage=0` = off), first messages between launchd and mediaserverd with body strings (`SWEET MSG:`); 0222: `sweetdeny` (Bluetooth audio HAL plug-in not loaded); 0223: 4 spare rows after kernel-allocated surfaces (`sweetsurfpad`) for llvmpipe; 0224: the same for the display's own buffer; 0225: profiler samples by CPU and thread; 0226: CPU PLLs and clock dividers (`SWEET CLKTREE`, `wp210lldiv`); 0227: A55 divider written back by default (A55s at 2 GHz); 0228: clear bit 12 whenever set; 0229: the framebuffer's own surface mapped cached (`sweetfb_cached`), copies timed by surface and CPU; 0230: `wp210slow=N`, A55s only for llvmpipe's workers; 0231: derecommended cores run only bound threads; 0232: DRAM PLL and DVFSRC registers logged (`SWEET DRAM`, hung: whole-page reads); 0233: only known words, from 60 s (sleep+0x50c: SError); 0234: without it (DRAM at 3068 Mbps); 0235: DVFSRC page dump; 0236: DVFSRC_INIT SMC (vendor sequence; accepted, no speed change); 0237: bandwidth test (23.6 GB/s: the 3200 step); 0238: DRAM level 8 requested (kept, no switch); 0239: SPM status (firmware parked, no DVFSRC event); 0240: DVFSRC_START (accepted, SPM never wakes); 0241: DRAM code off by default; 0242: SPM command table (= Android's after INIT); 0243: DVFSRC page after START; 0244: all 416 SPM registers; 0245: SPMI_CON + SCU_CTRL1 to Android's values (after START: nothing; SCU_CTRL1 read-only); 0246: SPMI_CON before INIT |
| `wp210-status-notes` | this file | notes, install scripts, tools, boot-args |

## Shim builds (sweetgl-diag-0x502)

The installed file's catalog size is 17208704 bytes, and a build must fit that. Since e98dfef, `build-sw.sh` strips local symbols (`strip -x`, about 950 KB) and the artifact also carries `sweetgl.unstripped.dylib` for reading profiles.

| Commit | What | Size | Allocation SHA-256 | Installed |
|---|---|---|---|---|
| 22ec055 | trace-window code removed | 17208160 | `552d50d6…` | yes, then replaced |
| d17061a | fbfetch trace 12 -> 200 per program | 17208160 | `08cc1bf0…` | yes, then replaced |
| 3d67b58 | 200 errors per call; fbfetch setup error check | 17208240 | - | no (fedeca3 went in instead) |
| fedeca3 | **glFlush before the fbfetch barrier: fixes the square corners** | 17208272 | `22a39989…` | yes, then replaced |
| 41be079 | per-frame stats (`slow frame` lines); per-draw tracing removed | 17208272 | `13e97388…` | yes, then replaced |
| 75b34d3 | per-draw list for the first 4 frames of 2 s or more | 17208480 | `da79097d…` | **yes, current** |
| e98dfef | CPU fast paths (`SGLFAST`), stripped build | - | - | CI failed: implicit declaration of `fast_shader` |
| bb529ae | forward declaration of `fast_shader`; stripped build | 16274576 | `f7c8d02b…` | yes, then replaced |
| 14f179d | fast-path diagnostics: time per reject reason, top 6 programs, reject details (logging only) | 16275200 | `b1059f33…` | yes, then replaced |
| eed85c5 | half-float colours (fill, tint, alpha-tint), straight and mixed alpha blending, fast rows (memcpy for 1:1 copies), dispatch_apply over cores, map/pixel timing, program log at link | 16275584 | `141eb8a7…` | yes, then replaced |
| 57394b7, e0ea1da | copy+noise and tint+noise kinds, atop blend, whole-pixel edges, clamped blends; SGLFAST=1 self-checks first | 16275808 | `f2f7b4b4…` | yes, then replaced |
| a09c1a7 | softpipe's column coverage rule instead of whole-pixel edges | 16275792 | `b8bf661b…` | yes, then replaced |
| 27eb0f3 | turned textures (u along y), shape reject reasons | 16275872 | `da8d58c3…` | yes, then replaced |
| 92e026d | map failure reasons; RGBA copy for sources in other formats | 16275936 | `577d72ae…` | yes, then replaced |
| 3a1708a | darken-over-backdrop kinds, clamped texcoords | 16276064 | `a6f61661…` | yes, then replaced |
| f7ea6b1 | multi-rect draws, mask kind, check budget 10, summary in two lines | 16292624 | `142cccbf…` | yes, then replaced |
| 9a67231 | nine-slice pairing, mipmaps when not minified, luminanceCurve, dst-out | 16292736 | `14dd9a0c…` | yes (about 21:57) |
| e5f492c | flat nine-slice cells, ONE/ONE blend, colour matrix over the backdrop | 16292800 | `e18828d6…` | **yes, current** (about 22:17) |
| 5956cb2 | diagnostics: draws over 300 ms, unrecognised fragment shaders logged whole | 16292912 | `cb25b600…` | yes (about 22:40) |
| 9bfed51 | supercircle / circle shapes, masked supercircle icons, mix over the backdrop; unrecognised vertex shaders logged | 16292992 | `3d2abd4a…` | yes (about 07:52) |
| d8a55df | CA's blur passes; per-kind detail budget, mesh lines for pairing failures | 16310032 | `e0f2c5c9…` | yes (about 08:25) |
| 0e13161 | self-check: 3 draws covering 1M pixels is enough; nine-slices checked as a whole; CPU time by kind | 16310160 | `f9d8ab6d…` | yes (about 08:55) |
| 47ab084 | threads from 4096 pixels; draw time by CPU | 16310432 | `a313176c…` | yes (about 09:16) |
| e38a725 | spot checks the whole run (1 in 50 draws, 1 in 400 over 256K px); program in mismatch lines | 16310544 | `6eda66af…` | yes (about 10:40) |
| 2e46631 | IOSurfaces written into immutable (glTexStorage) textures instead of failing with 0x502 | 16310592 | `4d5a9d63…` | yes (about 11:12, 2026-11-15) |
| af43d32 | `SGLFRAMES=A-B` frame listings (draws, clears, scissors, IOSurfaces); llvmpipe code is not in this softpipe build | 16310928 | `ec73133a…` | **script ready** (`install-sweetgl-diag-af43d32.sh`, OLD `4d5a9d63…`; simulated: check, install verified, refuses a second time) |

bb529ae was checked before sending: signature page hashes all valid and the signature ends at EOF. The FILL and COPY shader patterns don't appear as strings because clang turned those two strcmp calls into inline 8-byte compares; the constants were confirmed in the disassembly. The padded file has 936816 zero bytes after the Mach-O.

The install scripts that were sent for each build are in `notes/scripts/install-sweetgl-diag-<commit>.sh`. Their metadata hashes are the values at the time of that install.

## Installing a new shim build (the procedure that works)

**From eed85c5 on, the install script checks the catalog by field** (`notes/tools/catalog-check`). It checks:
- the volume geometry and the catalog's location
- that node 19204 is in use
- the shim's live record: file 318814, 17208704 bytes, 122729397 x 4202
- the four index nodes, by hash

So `--check` passes after an ordinary iOS boot without refreshing hashes. If it prints `CHECK PASSED`, `--install` can follow directly; a `STOP` line names the field that changed. The steps below are the old procedure, needed only with scripts before eed85c5.


1. **Download the artifact.** Run the `sweetgl-sw` workflow on `sweetgl-diag-0x502` and download its zip.
2. **Check and pad the dylib.** It must be at most 17208704 bytes, with the code signature ending at EOF. Pad it with zeros to 17211392 bytes (4202 blocks of 4 KiB); that is the allocation file.
3. **Write the install script.** It needs:
   - `OLD` = the allocation hash of the build that is currently installed
   - `NEW` = the new allocation hash
   - `INPUT=/data/local/tmp/sweetgl-diag-<commit>-allocation.bin`
   - the current list of 9 metadata block hashes
4. **Push the files** to `/data/local/tmp`: the allocation file, the script and `check-metadata-readonly.sh`.
5. **Run `--check`.** Every iOS boot changes the volume header and the first catalog nodes, so `--check` usually stops on `metadata.bin` after a boot. When it does:
   - Run `check-metadata-readonly.sh`. It is read-only and lists which blocks differ.
   - If block 121448308 (catalog node 19204, which holds the `sweetgl.dylib` record) **matches**, refresh only the changed hashes in the script.
   - If 121448308 differs, dump node 19204, diff it against the earlier dump, and confirm that the `sweetgl.dylib` record is unchanged. That record is file ID 318814, parent `lib` 313920, size 17208704, one extent at 122729397 x 4202. Only then refresh the hashes.
6. **Install.** Run `--check` until it says PASSED, then `--install`, which must report `INSTALL VERIFIED`.

The layout is the same as in the History section: the volume starts at device block 119713536 on `/dev/block/sdc`, and the catalog extents are 183682x16384, 211717x8192, 1133760x8192 and 1729132x8192 (volume blocks).

## Boot images

**Rule (2026-12-09): build every boot image with `notes/scripts/build-boot.sh NAME`** (the user keeps a copy in wp210-shim and runs `bash /mnt/c/Users/artzi123/Downloads/wp210-shim/build-boot.sh NAME` in WSL). It refuses to build unless the device tree is `wp210-bigfirst-wlan.adt` (sha256 09487b77…), the boot-args are `args-fbbuf2.txt` (sha256 of the 586 characters 9f73a13f…) and the stock boot.img matches; it checks the kernel ("IP clocks") and, after mkpayload, that the payload's device tree has the wlan node and the boot-args. **Never give hand-written mkpayload steps again**, and never `wp210.adt`: no /arm-io/wlan node means launchd never starts wifid (Settings: Wi-Fi off, the switch dead), and its CPU order is wrong. That happened with 0287 and again with the first 0313 image, because the manual steps below named wp210.adt. When the device tree or the boot-args change on purpose, update the checksums in the script in the same commit.

The manual steps below are the reference for what the script does:

```
python3 tools/mkpayload.py KERNEL wp210.adt payload.bin --cmdline "$(cat args-X.txt)"
bash wp210/loader/build.sh STOCK_BOOT payload.bin wp210-boot-X.img
fastboot flash boot_a wp210-boot-X.img && fastboot set_active a && fastboot reboot
```

Exact paths, from WSL (`build.sh` must run from `wp210/loader`):

```
ADT=/home/saar/ios-sailfish/notes/adt/wp210-bigfirst-wlan.adt   # since 0287w; NOT wp210.adt (no wlan node -> no wifid; cores in DT order)
STOCK=/mnt/c/Users/artzi123/Downloads/OUKITEL_WP210_EEA_V11_20251201/boot.img
cd ~/ios-sailfish
python3 tools/mkpayload.py ~/wp210-build/k-watch/kernel.development.sweet "$ADT" ~/ios-sailfish/payload-X.bin --cmdline "$(cat args-X.txt)"
cd wp210/loader
bash build.sh "$STOCK" ~/ios-sailfish/payload-X.bin ~/ios-sailfish/wp210-boot-X.img
cp ~/ios-sailfish/wp210-boot-X.img /mnt/c/Users/artzi123/Downloads/wp210-shim/
```

- **Stock boot image:** `boot.img` from the firmware package. Its SHA-256 is `74d48f32800d8c3a8e63919bd8383681ab8fd0e949611e231aa7e6842d215aa9`, and `wp210-shim\boot.img` is the same file. `mkboot.py` takes only its ramdisk and OS version.
- **k-watch kernel:** `~/wp210-build/k-watch/kernel.development.sweet`, SHA-256 `1ca9bd9b0d96b133…`.
- Back to Android: `fastboot set_active b` then `fastboot reboot`.
- The boot-args limit is 608 bytes. Check the length before building, and check that the file isn't empty (an empty cmdline still builds an image).
- Copies of the boot-args:
  - `notes/bootargs/args-freq.txt`: the last boot, 594 characters
  - `notes/bootargs/args-fast2.txt`: the same plus `SGLFAST=2` in sweetenv, 604 characters (next boot, verify mode)
  - `notes/bootargs/args-fast1.txt`: the same plus `SGLFAST=1`, 604 characters (the speed run, only after a clean verify)
- **Never use `sweetperf=1`.** It reads Qualcomm clock registers that the WP210 doesn't have, and the boot hangs at the loader. `sweetperf=2` is the WP210-safe probe.

## Logs

- **Pull** (phone booted to Android): `notes/tools/pull-sweetlog.bat` (one command; keeps a time-stamped copy). It does
  `adb shell "su -c 'dd if=/dev/block/sdc of=/sdcard/sweetlog.bin bs=4096 skip=124955639 count=1025'" && adb pull /sdcard/sweetlog.bin`.
  In cmd, chain commands with `&&`, not `;`.
- **Decode:** `python3 tools/sweet-log.py sweetlog.bin` (in the main repo).
- **Profiles:** `sweetprof=PROCS` samples PCs; odd PCs are callers.
  - Shared-cache addresses resolve with `notes/tools/resolve-callers.sh` (needs `ipsw`; the cache is at `/home/saar/ios/dyld/20H392__iPhone10,1_4/dyld_shared_cache_arm64`).
  - Addresses inside the shim resolve with `notes/tools/prof.py` and the unstripped dylib.

## Kernel patches (wp210-auto-input)

- **0204 `wp210auto=SECS`:** scripted input, starting SECS after boot. Three rounds of:
  - idle 4 s
  - home
  - swipe left
  - swipe right
  - Spotlight down
  - home
  - tap dock icon 1, then 6 s
  - home
  - Control Center up
  - home

  Each step logs `WP210 AUTO r= s= name first_ms= frames= last_ms=`, measured from the framebuffer swap count.
- **0205 `sweetperf=2`:** logs MIDR, MHz and memcpy speed per CPU once, then every 10 s the MHz of all 8 CPUs, swaps, gaps, touch moves and `SWEET TOP`.
- **0206 `wp210cpumhz=MHZ`:** MediaTek cpufreq-hw through CSRAM at 0x11b000. Domains are at offsets 0xc10, 0xd30 and 0xe50. It enables each domain and writes the highest table index at or below MHZ.
- **0207:** every 10 s it logs the cpufreq state, hw, limit and cap words, and rewrites the wanted index if it changed.
- **`tools/mkadt.py --bigfirst`:** orders the cores 0,4,5,6,7,1,2,3. The default output is unchanged. Not used, because the 5-core layout halved the clocks.

## CPU findings

- **Cores:** cpu0-3 are Cortex-A55 (part 0xd05), cpu4-6 Cortex-A78 (0xd41), and cpu7 is the top A78.
- **Bootloader clocks:** about 1000 / 1390 / 493 MHz.
- **With `wp210cpumhz=2400` and 8 cores:** the A78s run at 2350 MHz and cpu7 at 2400 MHz, holding steady for the whole run. The phone stays cool. The firmware limit words are 0; the cap words read `0xcb00ce 0xc300c7 0xba00bf 0xad00b4` and never change.
- **Open:** the A55s read about 999 MHz although their domain register says index 0 (2000 MHz). This may be an artefact of the probe.
- **Keep 8 cores** (`cpus=8`, default ADT). The 5-core big-first layout halved the clocks.

## Why the UI is slow

- backboardd composes every frame with about 85-110 GL draws. Most are a single full-screen quad (750x1334) with a trivial shader:
  - colour fill
  - texture copy
  - tinted copy
  - the fbfetch programs
- softpipe interprets each pixel, so draw costs are:
  - full-screen fill: about 58 ms
  - full-screen texture copy: 70-256 ms
  - fbfetch program 9: about 490 ms
  - worst single draw: 1.18 s (program 5 copying a 1271x1823 texture over the whole screen)
- Most of the time goes into offscreen framebuffers, not the one that is presented.
- **Log cbf8881a** (75b34d3, auto test):
  - 36 frames took 250 ms or more: median 2.3 s, maximum 25 s, about 85 draws on average
  - backboardd is pegged at 100% of one core
  - in the auto test, round 1 Home showed its first frame after 97 ms, but most later steps took 0.7-2.7 s, and in round 3 most steps showed no frame at all within their window
- **Also seen, not yet investigated:** launchd at about 70% CPU and mediaserverd at about 48%, both spinning constantly.
- **0x502 errors:** they come from the shim's own fbfetch setup (`fbfetch setup err`), not from CA's draws. Low priority.

## Fast paths (SGLFAST): e98dfef, bb529ae, 14f179d, eed85c5

- **What qualifies:**
  - CA's standard vertex shader, which every program uses
  - one of six fragment shaders, compared as source text with whitespace removed: fill, copy, tint, alpha-tint, opaque copy, alpha copy
  - an axis-aligned rectangle of 6 triangle vertices or a 4-vertex strip, from client arrays of float, unsigned byte or (since eed85c5) half-float, which is CA's colour format
  - blending: none, premultiplied (ONE / ONE_MINUS_SRC_ALPHA), or since eed85c5 straight (SRC_ALPHA / ONE_MINUS_SRC_ALPHA) and mixed (straight colour, premultiplied alpha)
  - a 2D texture with clamp-to-edge, level 0, NEAREST or LINEAR, identity swizzle
  - drawn into a texture-backed framebuffer

  Anything else goes to softpipe as before.
- **How:** `fastpath.c` maps the textures with `pipe_texture_map_3d`, which makes softpipe rasterize its queued draws and flush its tile cache first, and mark the texture as changed afterwards. Then it runs the pixel loop.
- **The loop since eed85c5:**
  - same-order 1:1 copies are memcpy rows, or a direct premultiplied blend
  - unfiltered sampling reads one texel
  - otherwise bilinear with separable tables
  - rectangles of 64K pixels or more run in 16-row chunks with `dispatch_apply_f`
- **Modes** (`SGLFAST` in sweetenv):
  - 0 or unset: only counts how many draws qualify and why the others don't
  - 1: the CPU path draws them
  - 2: verify mode. softpipe still draws; the CPU result is compared with softpipe's, including a 1-pixel border, and up to 60 `fastverify` mismatch lines are logged. Up to bb529ae the first 400 draws were checked; since eed85c5 it's the first 60 of each kind and blend mode.
  - A trailing `s` (`1s`, `2s`) keeps the loop on one thread (eed85c5).
- **Log lines** (every 10 s unless noted):
  - `sweetgl: fast mode M: N draws; fill … copy …: X ms in softpipe, Y ms here; not: …; verify ok A bad B`
  - `sweetgl: fast here: map … ms, pixels … ms; blend none … premul … straight … mixed …` (eed85c5)
  - `sweetgl: fast not, ms: kind … mode … blend … array …` (14f179d)
  - `sweetgl: fast prog P kind K: T ms, D draws, Q qualify, not 0x…` for the 6 costliest programs. The reason bits are 1 kind, 2 mode, 4 state, 8 blend, 16 array, 32 shape, 64 tex, 128 fb, 256 map (14f179d).
  - `sweetgl: fast no <reason> prog …`: the details of the first rejects of each reason (14f179d)
  - `sweetgl: fast link prog P fs F kind K vs V: <shader body>`, at link (eed85c5)
  - `sweetgl: fastverify kind … blend … rect … px differ …`
- **Checked locally:**
  - all of `eagl.c` and `fastpath.c` compile with stand-in Apple headers
  - the new loop is tested on the host with `notes/tools/fptest`: bit-identical to 14f179d's loop for replace and premultiplied blending, and exact against a float model for straight and mixed
  - the half-float conversion is checked on all 65536 values

## Verify run (log fde81b55, bb529ae, `SGLFAST=2`, 17:20)

- **Verification:** all 400 checked draws match softpipe (within 2 per channel, 1-pixel border included), 0 bad.
- **Qualifying draws:** 3224 of 12140 (27%): copy 2785, alpha 420, opaque 19. They took **57.7 s** of softpipe time, about 30% of the slow-frame draw time (188 s).
- **Fill, tint and alpha-tint: 0 draws qualify.** The shaders are classified correctly (programs 3, 7, 17), so the colour or index arrays are the likely cause. They are probably among the 19% `array` rejects; build 14f179d logs the details.
- **Reject counts:** kind 6017 (50%), array 2342, blend 475, mode 62, tex 20, map 5. State, shape and fb: 0.
- **Costliest programs in the per-draw lists:**
  - program 5 (copy): 47%
  - program 9 (darken blend with backdrop fetch, plus noise): 12%
  - program 19 (backdrop mix): 8%
  - programs 7 (tint) and 3 (fill): 7% each
  - program 21 (tint plus noise): 6%
  - program 15 (copy plus noise): 4%
- **Programs:** all of them share vertex shader 1. Programs 15 and 21 are the copy and tint shaders plus CA's noise dither (`texture2DProj` of a noise texture). Programs 9, 11 and 19 read the backdrop.
- **Frames:** 30 slow frames, median 2.4 s, maximum 32 s (verify adds work for the first 400 draws). The previous run had a median of 2.3 s.

## Speed run (log 0ded9c98, bb529ae, `SGLFAST=1`, 17:34, video 17:38)

- **No visible corruption** from the fast path's own pixel writes; the only glitch was Control Center, which was the same before.
- **Per draw:** a qualifying draw cost 5.5 ms on average on the CPU path, against 17.9 ms in softpipe in the verify run. Across the log: 7585 qualifying of 31475 draws, 42 s on the CPU path.
- **Frame rate did not change.** Inside the automated-test window it was 1.28 / 1.25 / 1.30 frames per second for t40 (75b34d3) / verify / speed. In-window slow frames total 88 s over 19 frames, 73 s over 12 and 94 s over 24.
- **Why:**
  - **Coverage:** only about 25% of draws and time qualify. Fill (program 3), tint (program 7), the noise variants (15, 21) and the backdrop programs (9, 19, 25) all stay in softpipe, and program 5 (copy) is still often the costliest program in a frame.
  - **Switching cost:** each CPU draw maps the framebuffer texture. That makes softpipe rasterize what it has queued and write back its colour tile cache, which the next softpipe draw must reload. Part of the saving moves into the neighbouring softpipe draws.
- **Steps (first-frame ms)** vary a lot from run to run and are not clearly better.
- **Next:** the 14f179d run (booted 17:50) shows time per reject reason and per program, and why fill and tint are rejected.

## Diagnostics run (log 22868134, 14f179d, `SGLFAST=1`, 17:50)

- **Why fill, tint and alpha-tint never qualified:** CA's colour attribute is **GL_HALF_FLOAT** (`0x140b`), 4 components with a 48-byte stride, and the fast path accepted only float and byte arrays.
- **Reject time by reason:** kind 97.7 s, array 28.7 s, blend 13.5 s, mode 1.0 s, tex 0.14 s.
- **Blend rejects:** program 15 (opaque copy) blends SRC_ALPHA / ONE_MINUS_SRC_ALPHA for both colour and alpha.
- **Mode rejects:** draws of 4 or 8 rectangles (24 or 48 indices).
- **Tex rejects:** an ALPHA-kind texture with the A,B,G,R swizzle.
- **CPU path:** 30.5 s for 8287 draws. Program 5 (copy) now qualifies 7474 of its 7641 draws but still takes 21% of all time, so the loop needed to get faster.
- **Most expensive programs** (share of time in the top-6 lists):
  - program 9 (darken with backdrop read plus noise, about 640 ms a full-screen draw): 23%
  - program 5: 21%
  - program 3 (fill): 12%
  - program 13 (kind 0, 8-rectangle draws): 10%
  - program 15: 9%
  - program 7 (tint): 6%
  - programs 47, 39, 51 and 19: about 15% together, in very few draws (program 47: 8.6 s in 2 draws), probably blurs
- **Program numbers change between boots** (alpha copy is 23 here, 13 in the shader-dump boot), so eed85c5 logs each program's shader at link.
- **Fixes in eed85c5 (host-tested):**
  - half-float attributes
  - straight and mixed blending
  - memcpy rows for 1:1 copies (15.7 to 0.4 ms for a full screen on one host core)
  - single-texel reads when there is no filtering
  - dispatch_apply over cores
  - verify budget of 60 per kind and blend
  - map vs pixel-loop timing

## llvmpipe (started 2026-11-16): plan and state

Goal: compare softpipe + fast path (today) with llvmpipe (shaders compiled to AArch64 by LLVM, rasterization on all CPUs).

- **Feasibility checked:**
  - *Space:* the llvmpipe dylib (LLVM inside) will be far over sweetgl.dylib's 17 MB. It goes into **`/usr/standalone/update/ramdisk/arm64SURamDisk.dmg`** (software update ramdisk, never used here): file ID 315534, catalog node 19291, owner 0:0 mode 0644, not compressed, data fork 113246235 bytes = 27649 blocks in **one extent at volume block 2164422 = device block 121877958** (catalog dump of 2026-11-14). Same in-place write as the shim, loaded by `DYLD_INSERT_LIBRARIES` from that path. Other big files seen: PingFang.ttc 74 MB, AppleColorEmoji-160px.ttc 130 MB (in use).
  - *Trust:* ad-hoc signatures pass the built-in AMFI (0025/0035), as the shim's does.
  - *JIT:* `MAP_JIT` is allowed (the built-in AMFI has no map_anon hook). Executing unsigned anonymous pages is decided by the map's code-signing enforcement (vm_fault: no violation without it). `cs_enforcement_disable=1` is already in the boot args; kernel patch **0220** (`sweetjit=NAME`) turns enforcement off for NAME explicitly and logs `SWEET JIT:`.
- **Build:** workflow `sweetgl-llvmpipe` (branch `sweetgl-diag-0x502`, af43d32): LLVM 19.1.7 for iOS arm64 (AArch64 only, static, no RTTI), built once and cached; host `llvm-config` of the same configuration in the iOS prefix behind a wrapper; Mesa with softpipe and llvmpipe; `build-llvmpipe.sh`. One dylib, both drivers: llvmpipe by default, `SGLDRIVER=softpipe` for softpipe; the fast path is off under llvmpipe.
- **Boot args:** `notes/bootargs/args-llvmpipe.txt` (597 characters): args-big5 without `sweetprof`, `keepsyms=1` and `SGLFAST=1`, with the ramdisk path and `sweetjit=backboardd`.
- **Runs:** the upload of 2026-11-16 08:38 (`386d9e3d-sweetgl-sw.zip`) was the softpipe workflow again: its dylib is byte-identical to af43d32, no llvmpipe in it. The first `sweetgl-llvmpipe` run: 43818233580 on `llvmpipe-test` (started 07:00 UTC, LLVM cache empty, so LLVM is built first). Kernel 0221: xnu run 43818237078, success.
- **Run 1 failed** (43818233580, log zip 37b80f06): LLVM's host tools and almost all iOS libraries built in ~25 min, then linking an iOS `llvm-tblgen` failed (`ld: unknown options: --gc-sections`; utils/TableGen is always configured and CMake's iOS is not "Darwin" to LLVM). Fix 950232f on `llvmpipe-test`: install only `install-llvm-headers install-llvm-libraries`, plus `LLVM_NO_DEAD_STRIP=ON`. Run 2 (43822232731) installed LLVM's 95 iOS libraries and headers, then failed copying llvm-config into the missing `llvm-ios/bin` (fixed, 0df5959). 894eeac saves the LLVM cache right after the LLVM check, so later failures don't rebuild LLVM. Run 3 (43826028095, 894eeac): **success**, LLVM cached. `sweetgl.dylib` with llvmpipe + softpipe: 51,286,880 bytes (fits the ramdisk allocation, 113,246,235 bytes); artifact `sweetgl-llvmpipe` (zip SHA-256 `7292f67e…`).
- **Checked** (artifact received 10:54): `sweetgl.dylib` SHA-256 `c4d8d4c1…`, 51,286,880 bytes, arm64 iOS 16.0 minimum, ad-hoc signature valid (12,420 pages, 0 bad), llvmpipe and softpipe in it; imports only libSystem / libc++ / frameworks that iOS 16 has (no `pthread_jit_write_protect_np`).
- **Install script** `tools/install/install-sweetgl-llvmpipe-894eeac.sh`: writes into the space of `/usr/standalone/update/ramdisk/arm64SURamDisk.dmg` (device block 121877958 x 27649), `/usr/lib/sweetgl.dylib` untouched. The phone gets the artifact's dylib at `/data/local/tmp/sweetgl-llvmpipe.dylib`; the script pads it with zeros to 113,250,304 bytes (SHA-256 `5bd83463…`). Field-level catalog check: volume header, catalog header (depth 4, root 20212, node 19291 in use), index path 20212 → 275 → 19391 → 19291 by child pointers, and the leaf record (file 315534, mode 0644, size, one extent). The current content is unknown, so `--check` prints its SHA-256 (and keeps a backup) and `--install HASH` writes only if the content still has that hash. Simulated: check, install verified, wrong/missing hash refused, a second run refuses, a changed extent byte stops the check.
- **Boot:** kernel 0221 with `args-llvmpipe.txt` (598 characters; `sweetjit=backboardd`, backboardd inserts the ramdisk path). Softpipe stays one boot image away (`args-frames.txt`).
- Kernel zip `xnu-kernel_19c085.zip` is 0221 (`SWEET COPY`, `SWEET MSG`, `sweetfb_stage` present), SHA-256 `ffb108b6…`.
- **Comparison:** the same scripted test, kernel 0221 in both; baseline = today's shim with `args-big5` minus `sweetprof`. Compare `SWEET PERF` swaps/s, slow frames (count, mean, worst), the `WP210 AUTO` step times (first_ms, last_ms; Phone launch), CPU per core (`SWEET TOP`), and the video.
- **Still to do:** install script for the ramdisk allocation (field-level catalog check on node 19291, backup of the 108 MB region first), once the dylib exists.

## DRAM clock (kernel 0232, read-only)

- Device tree (`fdt/fdt.dts`, the LK-passed tree): `dramc@10230000` `mediatek,mt6895-dramc`, LPDDR5 (`dram_type` 8), 4 channels, `freq_step` 6400 6400 5500 4266 3200 2667 2133 1866 800 Mbps, `fmeter_version` 1, crystal 26 MHz. Fields: `pll_id` sleep(0x10006000)+0x50c bit 8, `shu_lv` bits 16-17, `shu_of` 0x900; in DDRPHY_AO ch0 (0x10238000): `sdmpcw` 0x904/0x924 bits 16-31, `prediv` 0x908/0x928 bits 18-19, `posdiv` bits 0-2, `fbksel` 0x90c bit 6, `pll_md` 0x944 bit 8, `ckdiv4` 0xef4 bit 2, `cldiv2` 0xf34 bit 1, `dqsopen`/`dqopen` 0xef0 bits 20/21, `ckdiv4_ca` 0xe74 bit 2.
- `dvfsrc@1c00f000` `mediatek,mt6895-dvfsrc` (+ SPM page 0x1c001000): 9 OPPs, peak bandwidth 0 / 4.8 / 11.9 / 13.6 / 17.0 / 19.8 / 27.3 / 35.2 / 40.9 GB/s (opp8 → opp0). Upstream register maps for relatives (mt6873): SW_REQ 0xc, LEVEL 0xd44, TARGET_LEVEL 0xd48, SW_BW 0x26c, SW_PEAK_BW 0x278, SW_HRT_BW 0x290, VCORE_REQUEST 0x6c.
- **0232 (kwt 34e8332, xnu run 44166515030):** `SWEET DRAM:` the raw PLL words each second when they change; `SWEET DRAMDUMP:` the sleep, DVFSRC and SPM pages once (non-zero words); `SWEET DVFSRC:` DVFSRC words that change (6 changes per word at most). `wp210dram=0` turns it off. Decoded offline against `freq_step`.
- Test: kernel 0232 + `args-default.txt` (5 cores).
- **0232 hung the phone** (video 22:34:24): the boot console stops right after `SWEET CLKTREE: 19 s` (the DRAM probe's first call, in the same loop); the persistent log was never flushed (its first flush is later), so the pulled sweetlog (ea57ff31) is byte-identical to the previous boot's (9f057b7e). A whole-page read (sleep page 0x10006000, the DVFSRC page or SPM page 0x1c001000) stalled the bus.
- **0233 (kwt a31cd57, xnu run 44171302007):** only sleep+0x50c and the DDRPHY fields (what MediaTek's dramc driver reads), and 12 DVFSRC words at the mt6873 driver's offsets (0x0-0x10, 0x6c, 0x26c, 0x278, 0x290, 0xd44-0xd4c); starts at 60 s (`wp210dramat`); before each group a `SWEET DRAM: about to read …` line and a forced log flush (`sweet_log_kick` + 2 s), so a hang leaves its last line in the sweetlog.
- **0233 result (log a0696775, photo 22:54):** the phone reached the home screen, then panicked at 60 s with `Unhandled implementation specific error` (an SError) on cpu 4; the log ends with `SWEET DRAM: about to read sleep+0x50c`. **The sleep register 0x10006000+0x50c is not readable from our kernel** (most likely also what hung 0232, whose dump began with that page).
- **0234 (kwt 81438e3, xnu run 44174671075):** no sleep register; the DDRPHY fields for both shuffle slots (+0, +0x900) and both PLLs, then the DVFSRC words, each group announced and flushed first.
- **0234 result (log 2bf58c3e, full test, no crash):** `shu0/shu1 904 0x76000002 908 0x40000 90c 0x12d 944 0x11 ef4 0x8c001c81 f34 0xf006a00d/0xf0002005`, both PLLs the same, unchanged the whole run. MediaTek's fmeter (2021 dramc patch, mt6779 v0; v1 adds `<< fbksel`): `((crystal >> prediv) * (sdmpcw >> 8)) >> posdiv >> ckdiv4 >> pll_md >> cldiv2`, crystal 0x34 = 52: (52 >> 1) * 118 = **3068 Mbps**, the 3200 step (5th of 9; 6400 would be sdmpcw ~0xf600). dqsopen/dqopen (0xef0) not read yet (both set would halve it). DVFSRC at the mt6873 offsets: 000=8, 290=0x60400020, everything else 0 (0xd44/0xd48 level = 0): the mt6895 layout differs.
- **0235 (kwt 2cc1a73, xnu run 44179306754):** at 90 s, 0xef0/0xe74 of both slots, then the DVFSRC page in four announced, flushed quarters.
- **0235 result (log 6fdfe1a0, full test):** `ef0 0x13000` (dqsopen/dqopen 0: no halving), so **3068 Mbps** stands. The DVFSRC page is nearly empty: `000=8 22c=1 230=1 288=ffffffff 28c=ffffffff 290=60400020 31c=100 3ac=7`, 0x400-0xfff all 0. Whole-page reads of 0x1c00f000 are safe.
- **Vendor driver** (Xiaomi xaga MT6895 6.12 module tree, github.com/BkaNeko/android_kernel_modules_xiaomi_mt6895-6.12, `drivers/soc/mediatek/mtk-dvfsrc.c`): `mediatek,mt6895-dvfsrc` → `mt6983_data`, registers `mt6983_regs`: BASIC_CONTROL 0x0, SW_REQ 0x18 (DRAM level bits 12-15, EMI 0-3), VCORE_REQUEST 0x80, SW_BW 0x1e8, SW_PEAK_BW 0x1f4, SW_FORCE_BW 0x200, SW_HRT_BW 0x20c, DEFAULT_OPP_1/2 0x22c/0x230, TARGET_FORCE_H/FORCE 0x5dc/0x5e0, FORCE_MASK 0x5ec, LEVEL = TARGET_LEVEL 0x5f0 (current = bits 0-5 + 1, target valid bit 16). Ours: SW_REQ 0, LEVEL 0: **the DVFSRC was never started.** The probe calls `arm_smccc_smc(MTK_SIP_VCOREFS_CONTROL = 0xc2000506 (SMC64 fast SIP 0x506), MTK_SIP_DVFSRC_INIT = 0, dvfsrc-flag, dvfsrc-vmode)` (our device tree sets neither flag nor vmode nor bringup → 0, 0); a0 = 0 success, a1 = DRAM type. `mtk-dvfsrc-start.c`: the DVFSRC holds the high OPP until a late-initcall SMC `MTK_SIP_DVFSRC_START` (1). No kernel-side SPM firmware loader in that tree (the bootloader loads it).
- **0236 (kwt d369a3d, xnu run 44240006667):** at 65 s, after a flush, SMC 0xc2000506 (0, 0, 0); logs a0-a3 and the time taken, then the DVFSRC words at the mt6983 offsets and PLL changes. `wp210dvfsrc=0` skips. Default on in this kernel (the 5-core args are at 598 of 607 characters).
- **0236 result (log 47af0995, video 07:12:50, full test):** `DVFSRC_INIT returned a0 0 a1 0` in 89 us; BASIC_CONTROL 0x8 → **0x65ac02ab** (the DVFSRC is running), but SW_REQ, LEVEL (0x5f0) and the force registers stay 0 and **the PLL stays at 3068 Mbps** (no change line all run). Frames 967 (0229: 968; 5-core runs 922-968). In the vendor driver LEVEL counts down (current OPP = num_opp - (LEVEL & 0x3f) - 1), so LEVEL 0 = the top OPP {vcore 4, DRAM 8}; that contradicts 3068 unless the decode is off by 2x. MediaTek's 2025 mt8196 fmeter (`posdiv_freq = (ref * (sdmpcw >> prediv)) >> posdiv >> 1; vco << fbksel; >> clkdiv`) gives 3068 as well.
- **0237 (kwt 903a724, xnu run 44243004658):** DRAM read bandwidth, 32 MB per worker bound to big cores 1-4, 6 passes, best of 3, 1 core and 4 cores, at 62 s (before DVFSRC_INIT) and 70 s (after). 3200 Mbps x64 = 25.6 GB/s peak, 6400 = 51.2 (DT top DVFSRC OPP 40.9 GB/s): 4 cores well over ~26 GB/s would mean faster than 3200.
- **0237 result (log e2d7d881):** before DVFSRC_INIT: 1 big core **19.12 GB/s**, 4 big cores **23.64 GB/s**; after: 19.44 / 23.43. Four cores only 1.24x one: saturated at 96% of 3068 Mbps x 8 bytes = 24.5 GB/s. **The DRAM really is at the 3200 step** (the PLL decode is right; LEVEL 0 isn't "top"); DVFSRC_INIT alone requests nothing.
- **0238 (kwt 4efdba9, xnu run 44245985857):** at 82 s (after a flush) writes DVFSRC SW_REQ 0x18 bits 12-15 = 8 (the vendor's `mt6983_set_dram_level`; level 8 = top in `dvfsrc_opp_mt6983`), logs SW_REQ/LEVEL/PLL every 10 ms for 1 s when they change, then measures bandwidth again at 86 s. `wp210ddrlvl=N` (0-8), -1 skips.
- **0238 result (log 6f07c237):** `SW_REQ 0 -> 0x8000` written and kept (still 0x8000 at 88 s), no crash; but LEVEL stayed 0, the PLL stayed 0x76000002 for the whole second and after, bandwidth 19.0 / 23.6 GB/s. The DVFSRC takes requests but nothing performs the switch.
- **0239 (kwt 0794183, xnu run 44250085200):** the SPM (0x1c001000; registers from the vendor's `lpm_legacy/modules/debug/k6895/inc/k6895_spm_reg.h`): POWERON_CONFIG_EN 0x0, PCM_CON0 0x18, **MD32PCM_PC 0x194** (sampled 4 times 1 ms apart: moving = SPM firmware running), DVFSRC_EVENT_STA 0x380, SPM_DVFS_STA 0x388, SPM_DVS_DFS_LEVEL 0x38c, SPM_DVFS_LEVEL 0x390, SPM_DVFS_OPP 0x394, SPM_DVFS_CON 0x39c, SPM_SW_FLAG_0/1 0x600/0x608, SPM_SW_RSV_0 0x610; before the level request and at +10 ms, +100 ms, +500 ms, +1 s after.
- **0239 result (log 1eaef471):** SPM, identical in every sample (before, 1 ms apart, and +10 ms to +1 s after the request): `000=1 018=4 194=6b0 380=0 388=0 38c=100001 390=1 394=0 39c=50 600=2080000 608=0 610=0`. **MD32PCM_PC stuck at 0x6b0** (the firmware parked, likely waiting for an event) and **DVFSRC_EVENT_STA 0**: the DVFSRC never signals the SPM. PLL and bandwidth (23.4 GB/s) unchanged.
- **0240 (kwt 14601fe, xnu run 44252570419):** at 84 s SMC 0xc2000506 with MTK_SIP_DVFSRC_START (1) (the vendor's `mtk-dvfsrc-start.c`, "let dvfsrc free run"), then BASIC/SW_REQ/LEVEL/PLL every 10 ms for 2 s when they change, SPM lines at +10 ms, +100 ms, +500 ms, +2 s, bandwidth at 90 s. `wp210dvfsrcstart=0` skips.
- **0240 result (log 789f5235):** `DVFSRC_START returned a0 0 a1 0`; BASIC 0x65ac02ab, SW_REQ 0x8000, LEVEL 0, PLL 0x76000002 unchanged for 2 s; SPM identical in every sample (PC 0x6b0, DVFSRC_EVENT_STA 0); bandwidth 18.9 / 23.7 GB/s. **Both vendor SMCs and the level request change nothing: the SPM never wakes.**
- The vendor `lpm_legacy/inc/lpm_module.h`: `MT_SPM_SMC_UID_FW_INIT = 142857 /* call from lk load_spm */`: the SPM firmware is loaded by LK, not the Android kernel, and the Android kernel's DVFSRC path is just INIT + START + requests (all done). What differs on our boot path is below the kernel (LK/ATF state, or something Android's userspace or another driver triggers). Lead: read the same registers on stock Android (needs root) to see the working state.
- **Stock Android, rooted (dvfs.txt, `notes/firmware/android-dvfsrc-dump-idle.txt`):** `/sys/devices/platform/soc/1c00f000.dvfsrc/1c00f000.dvfsrc:dvfsrc-helper/` (`dvfsrc_dump`, `spm_cmd_dump`, `dvfsrc_opp_table` …) and `/sys/bus/platform/drivers/dramc_drv/dram_data_rate`; no `/dev/mem`. Idle: **DRAM 1866** (`dram_data_rate`), OPP 26 of 27 (Vcore 550 mV, DRAM opp 8 = the lowest; the DDR table is 800 … 6400, 27 OPPs from {787.5 mV, 6400} down). DVFSRC CONTROL 0x65ac02ab (= ours after INIT), **CURRENT/TARGET 0x1a** (ours 0), SW_REQ all 0, DVFSRC_LAST history 8 entries. SPM: PC_STA **0x6b0** (so 0x6b0 is its normal wait, not dead), **SW_FLAG_0 0x02190067** (ours 0x02080000), SPM_DVFS_LEVEL (0x38c) 2 (ours 0x100001), DVS_DFS_LEVEL (0x390) 0x10080 (ours 0x1), DVFS_STA 0, **SPM_DVFS_CMD0-23 filled** (0x024e0058, 0x024e005c, 0x024e0064, 0x024e0074, 0x024e007e, 0x04110001 …: PMIC vcore writes). No kernel driver writes the command table (ATF or LK does). Android scales DRAM with load; it doesn't hold 6400.
- **0242 (kwt e5c8568, xnu run 44353360432; 44350421638 got no runner):** the SPM command table 0x310-0x36c, STA/LEVEL/DVS_DFS, PC and SW_FLAG before INIT, after INIT, after START (offsets: the vendor debug driver's `mt6877_spm_regs`, which `mt6983_dvfsrc_config` uses). Needs `wp210dram=1`: `args-dram.txt` = `args-default.txt` without `sweetgpu=0` plus `wp210dram=1`, 599 characters.
- **0242 result (log 893e1d60):** the SPM command table is filled from boot (by LK: `24e005c 24e0060 24e0068 24e0074 24e0078 …`) and after INIT **matches Android exactly** (CMD0-4 rewritten to `24e0058 24e005c 24e0064 24e0074 24e007e`, the rest identical). SW_FLAG_0 before INIT **0x80f00** = DISABLE_VCORE_DVS | DISABLE_DDR_DFS | DISABLE_EMI_DFS | DISABLE_BUS_DFS | RUN_COMMON_SCENARIO (vendor `lpm_legacy/modules/debug/k6895/inc/lpm_spm_comm.h`), after INIT **0x2080000** (the disables cleared: INIT really enables DVFS); Android's extra bits 0x110067 are idle options (DISABLE_INFRA/DPM/MCUPM_PDN, SYSRAM/SSPM_SRAM sleep, KEEP_CSYSPWRACK_HIGH, DEEPIDLE_OPTION). SPM_DVFS_LEVEL 0x100001 / DVS_DFS 0x1 all along (Android 2 / 0x10080). The vendor probe does nothing else (INIT, the timeout IRQ, the start device). **Only difference left: the DVFSRC level stays 0 (Android 0x1a at 0x5f0, which the debug driver reads for both CURRENT and TARGET on mt6983).**
- **0243 (kwt 0896137, xnu run 44359591157):** the whole DVFSRC page after START, to compare DEBUG_STA (0x29c-), LAST (0x3ac), RECORD (0x3b8-) with Android's dump (DEBUG_STA_0 0 0 0xf00 3; _4 0 0 4; _7 0 0 0xd2; LAST 1).
- **0243 result (log 3eb7a4d8):** DVFSRC page after START, 88 non-zero words. Same as Android: CONTROL 0x65ac02ab, 0x2a4 f00, 0x2a8 3, 0x2b4 4, 0x2c0 d2, 0x290 0x60400020. Different: **DEBUG_STA_0 (0x29c) 0x20000** (Android 0), **RECORD 0x3b8- all 0** (Android 8 entries), LAST (0x3ac) 7 (Android 1), LEVEL 0x5f0 0 (Android 0x1a); also 0x00c = 6, SW_REQ (0x18) = our 0x8000. **The DVFSRC has a request in flight (bit 17, most likely waiting for the SPM) and has never completed a level change; the SPM never sees an event (DVFSRC_EVENT_STA 0, PC parked at 0x6b0).** Probable cause: the SPM's wake/event masks, which Android's low-power driver sets up through other secure calls (MTK_SIP_MTK_LPM_CONTROL, mixed with suspend/idle), closed in ATF and not visible from Android's sysfs.
- **Stock Android through kprobes (no module):** the kernel has `CONFIG_KPROBE_EVENTS=y` (`notes/firmware/android-kernel-info.txt`). `notes/tools/android/kp1b.sh`: probe `mtk_dvfsrc_helper:dvfsrc_dump_reg` (the names are duplicated, so module-qualified) → the helper struct's words 4 and 5 (+32, +40) are the DVFSRC and SPM ioremaps. `kp2.sh`: reads through them (`+0xOFF(+32(%x0)):x32`), checked first (DVFSRC CONTROL 0x65ac02ab, SPM PC 0x6b0); the whole DVFSRC page and all 416 registers of `k6895_spm_reg.h` (`notes/tools/android/mt6895-spm-regs.txt`) read without trouble: `notes/firmware/android-kp2-dvfsrc-spm-regs.txt`.
- **DVFSRC, Android vs ours (0243):** configuration identical word for word (0x0fc-0x12c, 0x258-0x2c0, 0x320-0x3a8 …). Status only: 0x29c Android 0 / ours 0x20000; LAST 0x3ac 3 / 7 and RECORD 0x3b8- filled / empty; **0x5c8 0x4000000 / 0x1** (not named in either vendor map); LEVEL 0x5f0 0x1a / 0. So the difference is on the SPM side.
- **0244 (kwt 5194dc9, xnu run 44369976591):** the same 416 SPM registers on our boot before INIT, after INIT, after START (`SWEET SPMALL:`); `notes/tools/android/spmcmp.py LOG` lists every register that differs from Android, by name.
- **0244 result (log e1f4b8fe; `notes/firmware/spm-diff-0244-vs-android.txt`):** 98 SPM registers differ before INIT, 90 after INIT/START. Explained: power-domain states (CONN/AUDIO/ADSP/DIS/MM/SCP PWR_CON, PWR_STATUS), CPU power (CPU_PWR_STATUS, SPM_CPUx_PWR_CON), timers and sleep records (SYS_TIMER_*, PCM_TIMER_OUT, SPM_BK_*, PCM_WDT_LATCH_SPARE_*), idle resource masks (SPM_SRC_MASK_0/2/4/5/6; SPM_SRC_REQ ours has REG_SPM_DDREN_REQ), the DVFS level/OPP outputs. **Candidates:** `SPM_PMIC_SPMI_CON` 0x308 ours 0x83 (CMD 3, **SLAVEID 0**, DBCNT 1), Android 0x13 (CMD 3, **SLAVEID 4**): the PMIC the SPM's vcore commands go to; `MD32PCM_SCU_CTRL1` 0x104 ours 0x3ff920, Android 0xbff820 (bit 23 set, bit 8 clear); SPM_ULTRA_REQ 0xc0000 / 0x1c0000 (ack bits).
- **0245 (kwt 33842e4, xnu run 44377707034; 44374901417 got no runner):** after START, writes SPMI_CON = 0x13, then SCU_CTRL1 = 0xbff820 (one at a time, flushed first), logging LEVEL, DEBUG_STA_0, SPM PC/event/levels and the PLL every 10 ms for 2 s when they change, then bandwidth. `wp210spmfix=0/1/2` (default 2).
- **0245 result (log 484ece15):** SPMI_CON 0x83 → 0x13 took; nothing moved in 2 s (LEVEL 0, DEBUG0 0x20000, SPM pc 0x6b0, event 0, PLL 0x76000002). **SCU_CTRL1 ignored the write** (still 0x3ff920): only the secure side or the SPM itself can set it. Bandwidth 23.6 GB/s, no crash.
- **Next (`notes/tools/android/kp3.sh`):** on a freshly booted Android with USB connected (no suspend yet): SCU_CTRL0-3, STA0, PC, SPMI_CON, DVFS regs, SW_FLAG/RSV_7, DVFSRC CTL/DEBUG0/LAST/0x5c8/LEVEL, suspend count, DRAM rate; then 60 s of SIP SMCs (`__arm_smccc_smc`, x0 in 0x82…/0xc2…, all args); registers again. Shows whether SCU_CTRL1 bit 23 comes from Android's suspend path or from a call we can replay.
- **kp3 result (fresh Android, USB on, no suspend; `notes/firmware/android-kp3-*.txt`):** at 19 s: **SCU_CTRL1 0x3ff920 and SW_FLAG_0 0x2080000 = ours**, yet DVFS already works: DRAM **5500**, LEVEL 1, LAST 5, DEBUG0 0, 0x5c8 2, lv 0x100002/0x10, **SPMI_CON already 0x13**. At 80 s: SCU_CTRL1 0xbff820, flag 0x2190067 (idle set-up, later), DRAM 1866, LEVEL 0x1a, 0x5c8 0x4000000. So SCU_CTRL1/flags aren't the blocker. 60 s of SIP SMCs: 0xc2000276 (UFS, 309), 0xc2000514/0518 (display/MMSYS), 0xc2000507 a1 0xda000001 every 5 s from idle, 0xc2000232 (sensors), 0x8200026a (hwrng); no DVFSRC call (its INIT runs at probe, before the trace). Ours: SPMI_CON 0x83 (slave 0, LK's) before and after INIT; Android's kernel sets 0x13 before its DVFSRC probe. A first transition with vcore commands to the wrong PMIC would hang → the stuck request (DEBUG0 bit 17), which a later fix can't rescue.
- **Probe kit result (Android boot e1e8eab2, `notes/firmware/android-probe-e1e8eab2/`):** Magisk's earliest hook (post-fs-data) runs at 5.2 s with all 351 modules loaded and the DVFSRC already initialised. **At 5.5 s Android's DVFSRC is already switching** (LEVEL 3/2/1/0x15/0xc/8/0x1a, DRAM 5500→1866→2133→3200…). **DEBUG_STA_0 0x20000 appears briefly on Android too: bit 17 = transition in progress** (ours is stuck on it). **0x5c8 = 1 << current level** (level 3 → 0x8, 0x1a → 0x4000000): ours 0x1 = the DVFSRC thinks it is at level 0 (the top OPP) and is trying to leave it. At 5.5 s SCU_CTRL1 0x3ff920 and SW_FLAG 0x2080000 = ours; SPMI_CON 0x13 (and it alternates 0x13/0x17 while switching: the SPM uses it every time); SPM levels 0x80004/0x10 (ours 0x100001/0x1). Secure calls from 5.3 s: VCOREFS 0x12 (= GET_VCORE_INFO, read-only, a daemon), MMSYS/display 0x514/0x518, 0x505 (CCCI), 0x517, 0x52c/0x52e (vcodec), 0x507 (LPM, every 5 s from idle), UFS 0x276. Nothing DVFS-related beyond INIT/START (`mtk-dvfsrc-start.c` also has PAUSE_ENABLE 0x21, panic only). So the remaining difference at INIT time is SPMI_CON.
- **0246 (kwt 91bd138, xnu run 44383509942, built):** SPMI_CON = 0x13 **before** DVFSRC_INIT (`wp210spmi=0` skips), then watches LEVEL/LAST/DEBUG0/0x5c8/SPM/PLL for 3 s after INIT; the 0245 post-START copy off by default.
- **0246 result (log 497312a3):** SPMI_CON 0x83 → 0x13 before INIT took; INIT a0 0; **3 us after INIT: LEVEL 0, LAST 7, DEBUG0 0x20000, 0x5c8 0x1**, unchanged for 3 s, through START and to the end; SPM pc 0x6b0, PLL 0x76000002, 23.7 GB/s. DEBUG0 was 0 before INIT: INIT's first transition hangs whatever SPMI_CON is. **SPMI_CON ruled out.** Next suspect: the PMIF (SPMI master the SPM sends its vcore commands through), whose channels Android's PMIF driver sets up before its DVFSRC probe and our kernel never touches: compare its registers Android vs ours (kit + kprobe on the PMIF driver).
- **Stopped here.** DRAM stays at 3068 Mbps (LK's speed; 23.6 GB/s on 4 big cores). Everything DRAM is off unless `wp210dram=1`. Default stays `wp210-boot-0229.img`. Next lead if picked up again: MediaTek's LPM/SPM ATF sources for mt6895/mt6983 (the SPM event mask set-up), or Android's lpm debugfs.
- **0241 (kwt e50236d, not built yet):** `wp210dram` defaults to 0: the probe, bandwidth tests and DVFSRC steps run only with `wp210dram=1`. Default image stays `wp210-boot-0229.img`.

## 8 cores with the A55s only for llvmpipe's workers (kernel 0230, `wp210slow`)

- Layout with `cpus=8` (log 03157eac MHz line): cpu0 A55, cpus 1-3 A78 3.0 GHz, cpu4 A78 3.1 GHz, cpus 5-7 A55. With `cpus=5` the one A55 is cpu0 (the 0229 copies by CPU: cpu0 0.83 ms, the others 0.4 ms).
- **0230 (kwt df0f2e6):** `wp210slow=N` takes the A55s (physical cores 0-3, from MPIDR in the 1-second clock thread) out of the scheduler's recommended set (`sched_perfcontrol_update_recommended_cores`, the performance controller's mechanism: a core out of the set runs only threads bound to it). llvmpipe's workers `llvmpipe-N`, `llvmpipe-N+1`, … bind themselves to the A55s, one each, when they name themselves (hook in `proc_info` `PROC_SELFSET_THREADNAME`). Everything else, CA's render thread included, runs on the 4 big cores. Logs `SWEET SLOW:` lines (applied mask, each bind, and every 30 s: recommended mask, failsafe, threads named/bound).
- Boot args `args-8core-slow.txt`: `args-8core.txt` without `sweetgpu=0` (off is the default) plus `wp210slow=4` (llvmpipe-4..7 on the A55s, llvmpipe-0..3 on the big cores), 598 characters.
- First build failed (the declaration isn't visible from BSD code; fixed); then GitHub had no macOS Intel runner twice (runs 44149185357). Built: **xnu run 44155246115** (success).
- **Result (log 60c5f619, video 21:33:17, kernel 0230 + `args-8core-slow.txt`):** applied at boot (A55s 0xe1 out, recommended 0x1e, no failsafe all run); llvmpipe-4..7 bound to cpus 0,5,6,7, llvmpipe-0..3 on cpus 1-4 only (PROF round 3: big workers 248-288 samples, A55 workers 147-167; CA's render thread 1 of 90 samples on an A55, was 35%). Frames 819 (old 8-core 685, 5-core 0229 968); rounds 2-3 574 (630). **But this was a cold shader cache:** llvmpipe's cache key hashes `util_cpu_caps` (`nr_cpus`, `max_cpus` in its first 5 dwords), so an 8-core boot can't use the 5-core cache. 17 slow frames 16.5 s (5 of them, 3.1 s, in rounds 2-3). Needs a second 8-core boot for a fair number. Video: no one-frame glitches.
- Leak: the presenter's staged copies ran on A55s 200 of 1762 times (0.82 ms there, 0.40 on big cores): `sched_clutch_choose_thread` on a derecommended core with bound threads queued also takes shared threads. **0231 (kwt a48a1aa, xnu run 44160395950):** derecommended cores take only bound threads (choose_thread, csw_check, queue_has_priority), and unbound threads avoid them (`thread_avoid_processor`). No effect without `wp210slow`.
- **Result 0231 (log 9f057b7e, video 22:04:41, `args-8core-slow.txt`, warm 8-core cache):** no leak left: all staged copies on cpus 1-4 (0.40 ms), CA's render thread 0 samples on A55s, A55 workers 136-172 samples each in PROF round 3 (big-core workers 277-328). Frames **939** (5-core 0229: 968), rounds 2-3 618 (630), slow frames 7 / 4.3 s (one of 1.1 s in round 3). Video clean. **8 cores with the A55s for llvmpipe only is no better than 5 cores (-3%, likely within run-to-run noise): stay on 5 cores (`wp210-boot-0229.img`).** The A55 workers add rasterizer threads but the big cores don't get faster; rasterization is probably held back by memory (the cached-surface fix and the A55 clock fix were both memory-side wins). Next lead: the DRAM clock (MediaTek DVFSRC/EMI), which nothing in our kernel requests.

## Frame copy 4-11 ms: the framebuffer's own surface was write-combined (kernel 0229)

- `SWEET COPY` staged-copy averages across runs: 3.5 ms (log3g), 3.7, 4.6, 4.9, 5.1, 5.5, 6.3, 6.7, 7.7 and 8.6 ms (8 cores). The copy is 4 MB (750x1334, 3008 bytes a row): 0.5-1.1 GB/s. Cached memory would be about 0.5 ms.
- CA swaps between surface 2 (backboardd's IOSurface, ordinary cached memory, bpr 3072) and **surface 1, the framebuffer's own** (`sweet_surface_create_physical` over fShadow, bpr 3008), which was mapped **write-combined** for the kernel and for backboardd. Every CPU read of it is uncached: the staged copy, and llvmpipe reading tiles back to blend. fShadow is ordinary RAM that only CPUs touch (the DSI sends fPanel), so it doesn't need write-combining.
- How fast a run's copy was depended on how much of the copy came from surface 1, and on which core did it (A55s and memory contention with the rasterizer).
- **0229 (kwt 47feb9f, xnu run 44033305723):** surface 1 mapped cached (`sweetfb_cached=0` = write-combined as before; `sweetgpu=1` keeps write-combined by default, since the GPU path reads it by DMA). Logs `SWEET FB: own surface mapped cached` and a second `SWEET COPY` line every 30 s: own-surface copies against other surfaces, and copies by CPU.
- Test: kernel 0229 + `args-default.txt` (the shader cache is already filled), compare with log ca95c935.
- **Result (log 100a1caf, video 20:04:09): the copy is 11x faster and frames are up 16%.** Staged copy **0.48 ms** average (was 3.5-8.6 ms), max 1.1 ms (was 38-40 ms every run), own surface 0.48 ms and other surfaces 0.50 ms alike; by CPU: cpu0 0.83 ms, cpus 1-4 0.39-0.41 ms. Swaps that waited for the copy: 3 (was 20). Frames, all 30 steps: 836 → **968**; round 1 300 → 338, rounds 2-3 536 → 630 (+18%). Slow frames 10 / 6.7 s → **4 / 2.0 s**, none over 1 s (max 856 ms). A55s 1999 MHz. The video has no one-frame glitches. The panel copy (scaling into the DSI buffer) is still ~4.9 ms.
- **Default now: kernel 0229 + `args-default.txt`** (`wp210-boot-0229.img`).

## Shader cache works (c5543ad; logs 4048b139 = boot 1, ca95c935 = boot 2, video 08:31:20)

- The `disk shader cache off` line is printed too early to mean anything: llvmpipe creates its cache in `llvmpipe_screen_late_init` (first shader), after screen creation. Mesa could name the dylib's mtime (dladdr `/usr/standalone/update/ramdisk/arm64SURamDisk.dmg`, stat 0, mtime 1777518794, uid/gid 501), so the build-id fallback isn't used.
- **Boot 1** (fills the cache): 20 slow frames, 21.9 s, 6 over 1 s (max 4.9 s). **Boot 2:** **10 slow frames, 6.7 s, 2 over 1 s (max 1.4 s)**. Round 1 233 → 300 frames: first Spotlight 2 → 15 frames, home after Spotlight 12 → 55, Control Centre 2 → 6. Whole run 788 → 836.
- llvmpipe at 3 GHz, A55 at 2 GHz, 5 cores, shader cache = the default now (`wp210-boot-0228.img` = kernel 0228 + `args-default.txt`, shim c5543ad in the ramdisk space). Softpipe fallback: `args-softpipe.txt` (`/usr/lib/sweetgl.dylib`).
- To do: print the cache state after the first frame instead of at screen creation.

## Shader-cache shim: install script (2026-11-17 07:45)

- **First boot with it (log 2fbde5ff; the user rebooted twice by accident, the log holds only the last boot):** `sweetgl: shader cache in /private/var/mobile/Library/Caches/sweetgl/run43962007014 (uid 501)` but `disk shader cache off`. Mesa's `disk_cache_create` returns a cache even when the directory fails, so the cache was never created: `lp_disk_cache_create` returns early when `disk_cache_get_function_identifier` (dladdr + stat of the dylib, for its mtime) fails for `lp_disk_cache_create` or `LLVMLinkInMCJIT`. Frames as before (733; rounds 2-3 523), 19 slow frames, 20.1 s, 5 over 1 s. A55 fix at 41 s, cpu0 1999 to the end.
- **Shim c5543ad (run 44027538880, macos-15-intel, success):** build-llvmpipe.sh patches Mesa's `lp_screen.c` so that the cache id falls back to `SWEETGL_CACHE_ID` (`sweetgl-<build>`, from the cross file's c_args) instead of giving up, and sets `sweetgl_lp_cache_id_fallback`; sweetgl.c logs the cache state, where the id came from, and dladdr/stat (errno, mtime) and uid/gid, to see which part failed.
- c5543ad artifact (`sweetgl-llvmpipe_2.zip`): dylib 51,324,032 bytes, SHA-256 `8a774274…`, signature valid, contains `run44027538880` and `sweetgl-run44027538880`. Install script `tools/install/install-sweetgl-llvmpipe-c5543ad.sh` (OLD = b6214f5 payload `26f658c5…`, NEW `4e829218…`, dylib at `/data/local/tmp/sweetgl-llvmpipe-c5543ad.dylib`), simulated: check, install verified, second run refused.

- Artifact `sweetgl-llvmpipe_1.zip` (run 43962007014, b6214f5): `sweetgl.dylib` 51,323,952 bytes, SHA-256 `ec59bc2a…`, signature valid (12,429 pages), contains `run43962007014` and the cache strings; new imports only libz (deflate/inflate/crc32) and libSystem file calls (flock, rename, fstatat, rmdir, utime, ...).
- `tools/install/install-sweetgl-llvmpipe-b6214f5.sh`: same ramdisk space; current content must be the 894eeac payload (OLD `5bd83463…`), NEW `26f658c5…` (dylib padded to 27,649 blocks); field-level catalog checks as before; the dylib goes to `/data/local/tmp/sweetgl-llvmpipe-cache.dylib`. Simulated: check, install verified, a second run refuses.
- Boot: kernel 0228 + `args-default.txt`, twice: the first boot fills the cache, the second should have no compile stalls.

## 8-core layout with the A55s at 2 GHz (prepared 2026-11-17 07:15)

- **Result (log 03157eac, video 07:36:23, kernel 0228 + `args-8core.txt`): 8 cores lose.** The first sample (19 s) already had bit 12 set (0x030012ff, MCUPM's init ran early with 8 cores); 0228 cleared it at 19 s and **all four A55s ran at 1999 MHz from 21 s**, A78s 3000, prime 3100, to the end. But frames: all steps 790 → **685**, rounds 2-3 524 → 492 (-6%); compile stalls 25.3 → 29.0 s. `PROF`: CA's render thread on the A55s 35% of its samples (16% with 5 cores), llvmpipe's 8 threads 37% on A55s. The A55s add throughput to the rasterizer but the single-threaded work lands on them too often. **Stay on 5 cores** (`args-default.txt`); 0228 is fine for both.

- Idea: with the A55s at 2 GHz, 8 cores (4x A55 2 GHz + 3x A78 3 GHz + prime 3.1 GHz) may beat 5; llvmpipe's rasterizer gets 8 threads. Risk: single-threaded work (CA's render thread, LLVM compiles) lands on an A55 more often (4 of 8 cores instead of 1 of 5); an A55 at 2 GHz does much less per clock than an A78.
- **Kernel 0228 (f370f40, xnu run 44022472551):** the A55 fix clears bit 12 whenever it is set, instead of restoring the first sample: with 8 cores online MCUPM's init (which waits for 8 cores ready) runs before our first sample at ~19 s.
- **Boot args `notes/bootargs/args-8core.txt`** = `args-default.txt` with `cpus=8` (598 characters), same big-first ADT (logical 0 = boot A55, 1-3 A78, 4 prime, 5-7 A55s).
- Compare with the 0227 run (log cab9e7a4): frames per step, slow frames, `PROF` by CPU/thread (where CA's render thread runs), clocks of all 8.

## The A55 halving: fixed (log cff94a30, kernel 0226 + `args-lldiv.txt`)

- At 41 s MCUPM's init set bit 12 (all three words 0x030012ff), cpu0 999, cpu1-3 1499. Kernel 0226 wrote 0x030002ff back to 0x0c53a2a0: it read 0x030102ff (bit 16 set for a moment), wrote again at 42 s, then 0x030002ff stayed. **cpu0 1999 MHz from 42 s to the end of the log (98 s)**, cpu1-3 3000 (domain 1 re-request as before), prime 3100. No panic; crashes the same as in earlier runs (MusicWidgets 8, assetsd 8, driverkitd 4). The log ended before the scripted test (90 s), so no frame numbers yet.
- **Kernel 0227 (473007e, xnu run 44019151975):** the write-back is on by default (`wp210lldiv=0` turns it off), and bit 16 is ignored in the compare.
- **Kernel 0227 run (log cab9e7a4, video 07:06:39, `args-default.txt`):** one write-back at 41 s, then cpu0 1999-2000 MHz to the end (210 s), cpu1-3 3000, prime 3100. No panic, no glitch in the video. Against the 3 GHz run with the A55 at 999 (log 16ff718b): all steps 701 → **790 frames (+13%)**, rounds 2-3 480 → 524 (+9%); swipe back 61-62 → 61-66, home after Spotlight 29-32 → 32-47, home after Phone 31-44 → 43-44; shader-compile stalls 30.4 s → 25.3 s (23 slow frames, 8 over 1 s, as before). Presenter copies 6.3 / 5.2 ms.
- Next: the scripted test with 0227 + `args-default.txt`, frames against 0226/3 GHz; then maybe the 8-core layout again, now that the four A55s would run at 2 GHz (llvmpipe could use 8 threads).

## The A55 halving, again (2026-11-16 night): the clock tree

- **Kernel 0226 run (log 10298a6d, `args-default.txt`):** the PLLs don't move. ARMPLL_LL stays at 1999 MHz (CON1 0x80133b13) through the drop; BL 2999, B 3099, CCI 1599 from 22 s. The only word that changes: at 40 s the three "divider" words (0x0c53a2a0/a4/a8) go from **0x030002ff to 0x030012ff** (bit 12 set), the same second cpu0 reads 999 and cpu1-3 1500 MHz. CCI's (0x0c53a2e0) stays 0x83010aff. The three words always read the same, so they may be one register; bits 21:17 (the assumed ckdiv1) are 0, so the layout isn't the one assumed. Domain 1 came back to 3000 MHz the next second (re-request) with the bit still set, and the prime (B) never halved, so bit 12 is not simply "divide this cluster by 2", but it is set at the moment of the drop, by something other than our kernel.
- **MCUPM firmware (read-only copies of `mcupm_a/b`, `sspm_a/b`, 1 MiB each, SHA-256 in `notes/firmware/SHA256SUMS`):** MTK image `tinysys-mcupm-RV33_A`, 628,353 bytes, RISC-V 32-bit with compressed instructions (plus MediaTek custom opcodes), FreeRTOS 10.1.0, `project/RV33_A/mt6895/...`; slots a and b differ only in the signature (cert2). Feature strings: EEMSN (voltage aging), PTP3 (`brisket3_control`, `fll_control`, `adcc`), COBRA (power budget per cluster/OPP), mcdi (deep idle), FH (frequency hopping), DVCS, timers `CPUDVFSTimer`, `SNTimer`, `CMTimer`. Disassembled with llvm-objdump (riscv32 +c,+m,+a,+zicsr; raw payload from file offset 0x200, wrapped as ELF).
- **Who sets bit 12:** only two functions use the address 0x0c53a2a0 (`lui 0xc53a` at payload 0x12f36 and 0x12f58). 0x12f2c writes a 1-bit field at bit 12 of `0x0c53a2a0 + 4*cluster`, 0x12f4e the same at bit 13 (via the field-write helper 0x10e6a). Their only callers are one init routine at 0x12be4: it sets bit 16 of 0x0c53a814, then polls **0x0c53a840 until its low byte is 0xff** (up to 30,000 tries), and **on success or timeout** (both paths are the same) does, for clusters 0, 1 and 2: clear bit 13, set bit 12. Then per cluster 0x12006, 0x116fe, 0x1018c → 0x10210, 0x12f70 (cluster 7 too), 0x10748, 0x10b90 (writes 0x0c532xxx), and finally a ready flag. So the drop is MCUPM's CPU DVFS init, run once. A low byte of 0xff looks like 8 per-core bits: with 8 cores online the init runs early (A55s already halved at 18 s), with cpus=5 it waits for the timeout (~40 s). That explains the different timing of the two layouts.
- **Next:** `notes/bootargs/args-lldiv.txt` (= args-default minus `sailfishwlan=0` and `sweetgpu=0`, plus `wp210lldiv=1`, 584 characters): kernel 0226 writes 0x030002ff back to 0x0c53a2a0 when it changes, logs what it reads after, at most 20 times. If cpu0 returns to ~2000 MHz, bit 12 is the switch; if the bit comes back, the log shows who fights. The PLL and the cpufreq index stay at 2000 MHz throughout, so the voltage should already be the 2 GHz one.

- **The event:** at 41 s in every recent run (`SWEET MHZ: 41 s 999/1499/1499/1499/3095` at 3 GHz; `999/1175/1175/1175/2392` at 2.4 GHz), logical cpu0-3 drop to exactly half, cpu4 (prime) not; the 10 s watch's re-request brings domain 1 back the next second, domain 0 never. In those seconds the log shows backboardd's first swaps (11-16); in the 8-core runs the A55s were already halved at the 18 s probe.
- **Exactly half suggests a divider, not the PLL.** The phone's DT (`cpuhvfs@00114400`, "mediatek,cpufreq-hybrid") names the clock registers: `apmixedsys = mcusys_pll1u_top@1000c000`, `pll-con = <0x20c 0x21c 0x22c 0x23c>` (ARMPLL_LL = A55s, ARMPLL_BL = A78s, ARMPLL_B = prime, CCIPLL), `clk-div-base = mcusys_ao_cfg@0c530000`, `clk-div = <0xa2a0 0xa2a4 0xa2a8 0xa2e0>`. fhctl's map0 says these PLLs hop via `fhctl-mcupm` (the MCUPM firmware drives them).
- **Kernel 0226 (786f62e, xnu run 43959255883):** `SWEET CLKTREE:` each PLL's CON0/CON1 (MHz from PCW and posdiv) and each divider (ckdiv1 = bits 21:17; 8 = /1, 10 = /2, 11 = /4), printed when any word changes, next to `SWEET MHZ`. `wp210lldiv=1` (off by default) writes the A55 divider back when it leaves its first value; for a second boot, only after the first shows which word moves.
- **Shim build done:** run 43962007014 (macos-15-intel) succeeded at 22:44 UTC: shader cache enabled, zlib 1.2.12, `sweetgl.dylib` 51,323,952 bytes (fits the ramdisk space); artifact `sweetgl-llvmpipe` (digest `a4876126…`).
- **Shim build:** arm64 Mac runners unavailable (3 runs cancelled, "capacity constraints"); b6214f5 adds a `runner` input, run 43962007014 on `macos-15-intel` (LLVM built again for an Intel host, own cache key; host LLVM with `LLVM_TARGET_ARCH=AArch64`).

## Shader cache, llvmpipe as default (2026-11-16 evening)

- **Shim 27de1ce + cd22e90 on `llvmpipe-test`:** Mesa built with `-Dshader-cache=enabled -Dzlib=enabled` (the cache needs compression). Mesa keys llvmpipe's cache on the dylib's mtime, which a raw install never changes, so `sweetgl_cache_setup()` gives each build its own directory, `SWEETGL_BUILD_ID` = `run<GITHUB_RUN_ID>`: `/private/var/mobile/Library/Caches/sweetgl/<build>`, else `/private/var/tmp/sweetgl/<build>`. `MESA_SHADER_CACHE_DIR` in the environment wins, `SGLCACHE=0` = off. Log lines: `sweetgl: shader cache in …`, `sweetgl: build …, disk shader cache on/off`.
- cd22e90: `-DUTIL_ARCH_LITTLE_ENDIAN=1 -DUTIL_ARCH_BIG_ENDIAN=0` for the cross build (run 43949620268 stopped in `program_lex.yy.c`: u_endian.h's `<endian.h>` branch found no byte order).
- Run 43951940034: never started ("not acquired by Runner ... capacity"). Retried as 43955146631.
- **Boot args:** `notes/bootargs/args-default.txt` = llvmpipe at 3100 MHz (= `args-llvmpipe-3g.txt`, 598 characters); `args-softpipe.txt` = the softpipe fallback, `/usr/lib/sweetgl.dylib` + `SGLFAST=1`, 3100 MHz, no SGLFRAMES (572).
- Test: boot the same image twice; the first boot fills the cache (stalls as before), the second should have none.

## llvmpipe, 3 GHz, 4 threads, kernel 0225 profiler (log 3cb6b869)

- **4 threads is worse:** rounds 2-3 480 → 445 frames (swipe back 61-62 → 55-62, home after Spotlight 29-32 → 14-25). Keep the default 5 (`args-llvmpipe-3g.txt`).
- **Where backboardd's CPU goes** (0225 per-thread samples, all rounds): llvmpipe's rasterizer threads `llvmpipe-0..3` **90.8%**, CA's render thread `com.apple.coreanimation.display.primary` 5.5%, unnamed 3%, `render-server` 0.6%.
- **The slow core is not the bottleneck:** 15% of the rasterizer samples and 16% of CA's land on cpu0 (the 999 MHz A55), less than its 1-in-5 share. Busy rounds: cpu0 1353-1769, cpu1-4 2000-4600 each.
- **Inside those samples** (shim symbolized: load address 0x107aa8000, found from the `thread_function`/`impl_thrd_routine`/`rasterize_scene` return addresses): self time JIT shader code 57%, kernel 33%, shared cache 7%, shim C code 4%. Of the kernel part, 83% is one pc, `ml_set_interrupts_enabled_with_debug` called from `Call_continuation` (kernel 0225 = 0221's symbols + 0x1000 here): a timer tick that came while the CPU was idle or switching, counted when the woken thread enables interrupts. Mostly idle time charged to backboardd, not real work. The rest (~6% of all): psynch condition variables (llvmpipe's thread hand-offs), `gate_handoff` 10% of kernel.
- **So:** frames cost pixel shading in llvmpipe's JIT code. More clock helps only in proportion. Next: which CA passes cost most (per-framebuffer timing in the shim with llvmpipe), Mesa's shader cache (the multi-second first-use stalls), llvmpipe's linear path for plain textured quads.

## llvmpipe at 3 GHz (log 16ff718b, video 21:40:53, kernel 0224, `args-llvmpipe-3g.txt`)

- **Clocks held:** domain 1 index 0 (3000 MHz), domain 2 index 0 (3100); `SWEET MHZ` 2985-3015 / 3088-3112 for the whole run, state 0/0/0, never rewritten, limit words 0, cap words unchanged. The A55 still 999 after ~40 s.
- **Gain smaller than the clock (+28%):** rounds 2-3 463 → 480 frames (+4%); swipe back 56-57 → 61-62 (+9%); Spotlight 16-19 → 18-27; whole run 616 → 701 (round 1 depends on compile timing). Compile stalls unchanged (23 slow frames, 30.4 s against 30.1 s), although LLVM compiles on one thread and should be 28% faster on an A78. Suspect: backboardd's render thread (CA + compile + llvmpipe setup) often on cpu0, the 999 MHz A55; or frames paced on the 60 Hz grid.
- Presenter copies 3.5 / 4.2 ms.
- **Next (kernel 0225, 8325306, xnu run 43942677067):** each `PROF` round also prints samples by CPU and, for the busiest 10 backboardd threads, total and by CPU with the thread name. Boot args `args-llvmpipe-3g-t4.txt` (589 characters): 3 GHz, `LP_NUM_THREADS=4` (llvmpipe's rasterizer threads off the A55), `sailfishwlan=0` and `sweetgpu=0` dropped (both default off) to make room.

## llvmpipe works: kernel 0224 run (log 4db271f5, video 21:24:07), compared with softpipe on 0223 (log bfac827b)

- No backboardd crash; the display buffer is now mapped with its spare rows (`physical with managed page 0x1c41a8000:0x3d8000`). Home screen, Spotlight, Phone, Control Centre all draw correctly; no glitch in the video (the only transients are the boot console scrolling).
- **Frames per scripted step** (rounds 2 and 3, ~3 s each; softpipe → llvmpipe): swipe back 23 → 56–57 (~8 → ~19 fps); home after Phone 17–18 → 33–37; home after Spotlight 17–18 → 18–51; Spotlight 4–11 → 16–19; Control Centre 0–1 → 8. All steps over the whole run: 414 → 616 frames.
- **CPU:** idle `SWEET TOP` ~40% → ~20%; during animations backboardd uses about the same CPU (65–140%) for 2–3x the frames. The presenter's copies averaged 3.7 / 4.9 ms (softpipe 0223 run: 10 / 11.5 ms; 0221: 5 / 6 ms), so that spread is not the driver.
- **The cost: compiling shaders.** Each new shader/state combination is compiled by LLVM on first use, inside the frame: 21 slow frames, 8 over 1 s, up to 6.1 s (first Spotlight, first Phone, first Control Centre in round 1). Rounds 2 and 3 are smooth. Mesa was built with `-Dshader-cache=disabled`, so this repeats every boot.
- **CPU first (user's choice, 21:30).** Clocks in this run: A55 (cpu0) 999 MHz, A78s 2340-2360, prime 2380-2396 MHz, held by `wp210cpumhz=2400`. The cpufreq tables go to **3000 MHz** (domain 1, index 0) and **3100 MHz** (domain 2, index 0); domain 0 tops at 2000. Test 1: `notes/bootargs/args-llvmpipe-3g.txt` (= args-llvmpipe with `wp210cpumhz=3100`, 598 characters), kernel 0224, same shim: +28% on the A78s if it holds. The 10 s watch rewrites a domain's state when it differs from the wanted index, so a firmware throttle by state would be overridden: check `SWEET CPUFREQ` limit/cap words and the phone's temperature. Then: llvmpipe threads (`LP_NUM_THREADS=4`, off the 999 MHz A55) and the presenter's copies kept off cpu0.
- **Next:** Mesa's disk shader cache (build with `-Dshader-cache=enabled`, cache directory writable by backboardd, `MESA_SHADER_CACHE_DIR` in sweetenv) so compiles happen once; possibly fewer LLVM optimisation passes for the first compile.

## Kernel 0223 runs (softpipe log bfac827b + video `softpipe.mp4`; llvmpipe log 0a58836c)

- **launchd spin: fixed by 0222.** `SWEET DENY: 2 read opens refused`; launchd's syscalls per 10 s fell from ~246,000 BSD + 98,000 Mach (0221, 30 s) to 429 + 245 (50 s) and lower. Idle `SWEET TOP` went from ~140% (launchd 56%, mediaserverd 51%) to ~40% (kernel_task ~25%, backboardd ~11%); launchd and mediaserverd no longer show.
- **Softpipe:** no glitch in the 192 s video (`transient.py`: nothing). Step times about the same as 0221, some animations a few frames fewer (one run each). The presenter's copies took twice as long as in 0221 (staged ~10 ms, panel ~11.5 ms, against ~5 and ~6 ms): to check, possibly the presenter thread now running on the slow core 0 (999 MHz, memcpy 4.6 GB/s against 9.4) now that the other cores are idle.
- **llvmpipe: same crash.** The overrun buffer is not a kernel-allocated IOSurface but the display's own 750x1334 buffer (`fShadow`, bpr 3008, published by `sweet_surface_create_physical`: "physical with managed page 0x1c41a8000:0x3d4000"), so 0223's spare rows didn't reach it.
- **Fix (0224, 90a38ef, xnu run 43930146252):** `fShadow` gets 4 spare rows and the framebuffer surface maps them, without counting them in its size.

## First llvmpipe boot (log 61934921, kernel 0221, `args-llvmpipe.txt`, video 19:48:06): crashes on the first frame

- Install: `--check` passed; the old content was an `IM4P` (the original update ramdisk, no `koly` trailer), SHA-256 `8a75ac07…`, backup in `/data/local/tmp/sweetgl-lp-check.oOOy5q/before.bin`. Installed.
- `SWEET JIT: backboardd may run code it generates`, then `sweetgl: screen llvmpipe (LLVM 19.1.7, 128 bits)`: LLVM compiles and runs shaders on the phone. The first frame took 398 ms.
- Then backboardd crashed four times the same way (Apple logo, then a dim screen in the video): SIGSEGV at an address 0x640 past the end of an IOKit mapping of 0x3D4000 bytes (a 752x1334 surface, bpr 3008: the fault is row 1335, column 0). Symbolized with the unstripped dylib (load address 0x10737c000 in pid 204): JIT code ← `lp_rast_triangle_32_1` ← `rasterize_scene` ← `thread_function` ← `impl_thrd_routine`. llvmpipe draws in 4x4 blocks and reads whole blocks at the bottom edge (rows 1332–1335 of 1334); the page slack after the surface was 1408 bytes, less than a row.
- **Fix (0223, ddeb2a7, xnu run 43922945507):** kernel-allocated surfaces get 4 spare rows (of the widest plane) mapped with them but not counted in their size; `sweetsurfpad=N` (0 = off). Surfaces that wrap a client's own memory can't be padded; if llvmpipe draws into one of those, the same crash would show there.
- Next: softpipe and llvmpipe both on 0223 (which also has 0222's `sweetdeny`), so the comparison stays fair.

## Kernel 0221 run (log fdc99a88, softpipe af43d32, `args-frames.txt`, video 19:35:47): glitch gone, the spin named

- **Glitch:** none. A new detector (`vidtools/transient.py`: a frame that differs from both neighbours while they agree) finds nothing in the 214 s video; on the 0219 video it finds the 111.72 s glitch (7 blocks). No `SWEET BLACK` lines.
- **Cost of the copy:** the presenter's copy of the surface takes 5.1–5.5 ms on average (max 40 ms), not the ~0.5 ms expected: the surface reads at ~0.8 GB/s against 4.5 GB/s for cached kernel memory, so the kernel's mapping of the surface is probably uncached. The panel copy from the staged copy averages ~6 ms. Swaps waited only 10 times in 210 s (avg 11 ms). Step times and frame counts match the 0219 run; nothing got slower.
- **The launchd spin:** mediaserverd sends `0x40000324` = XPC `lookup-handle` of **`com.apple.BTAudioHALPlugin.xpc`** (keys handle, flags, name, type); launchd answers `0x20000000` with `error 3` (ESRCH: no such service). The Bluetooth audio HAL plug-in (`/System/Library/Audio/Plug-Ins/HAL/BTAudioHALPlugin.driver`, only its executable on disk, no XPCServices) retries at once, ~4,700 times a second.
- **Fix (0222, aede029, xnu run 43920560411):** read opens of anything named in boot-arg `sweetdeny` (default `BTAudioHALPlugin.driver`), or directly inside it, fail with ENOENT, so mediaserverd doesn't load the plug-in. `sweetdeny=-` = off. `SWEET DENY:` every 30 s counts the refusals; the `SWEET SYS` tables show whether launchd calms down.

## Kernel 0219 run (log 92a99cec, shim af43d32, `args-frames.txt`, video 08:28:55): the glitch explained

- **Who sends launchd the messages:** mediaserverd. At 40 s launchd had received id `0x40000324` from mediaserverd[28] 46,977 times in 10 s, and mediaserverd had received `0x20000000` from launchd 47,045 times; mediaserverd made a reply port (flags `0x202b`) 46,976 times. So mediaserverd asks launchd for something ~4,700 times a second and gets an answer it doesn't accept (likely a lookup of a service that isn't there). 0221 logs the body strings to name it.
- **The glitch:** video 111.73 s (60 fps frame 6704), about 120.4 s uptime, at the end of `swipe_right` (round 1). For one video frame the rectangle at x 352–736, y 160–672 (750x1334 coordinates; the Calendar widget body, Photos, Mail, Clock, News) shows only wallpaper, with the bottoms of Clock and News already drawn; the frames before and after show it half drawn.
- That rectangle is exactly the scissor of CA's partial redraws in frames F 761–767 (120.37–120.72 s). Each such frame first draws the wallpaper into the rectangle, then the icons ~10–15 ms later. backboardd alternates surfaces 1 and 2, and a partial frame took only ~25–30 ms.
- **Cause:** the kernel presenter reads the swapped surface up to ~12 ms after the swap (it keeps presents 3/4 of a frame apart), then waits for a busy DSI, then copies to the panel by CPU for several ms. The code assumed the GPU quad path (~2 ms), which the wp210 doesn't use. With frames this short, backboardd was already drawing the frame after next into the same surface while the copy was reading it, so the panel got a half-drawn frame. The earlier black rectangles and thin black lines fit the same cause (a clear or a full-screen pass caught mid-way).
- **Fix (0221):** the presenter first copies the surface into a kernel buffer (4 MB, ~0.5 ms at the measured ~9 GB/s), then works from the copy; a swap of the other surface waits while that copy runs. `sweetfb_stage=0` turns it off. New `SWEET COPY:` line every 30 s: presents, staged copies (avg/max), panel copy avg, swap waits (count, avg, max, timeouts).

## Kernel 0218 run (log 7e696cb0, video 07:31): the launchd/mediaserverd loop; the glitch again

- **launchd** runs one cycle about **4,700 times a second**, idle or not: `kevent_id` x2, `__mac_syscall` x2, `proc_info`, `mach_msg2`, `mach_port_deallocate`, `bsdthread_ctl` — receive a request, check the sender, reply. Plus `sendto`/`lstat64` pairs (logging; at 30 s 1000 `sendto` failed with ENOBUFS).
- **mediaserverd** constructs and destructs a port at the same rate, window by window (46,810 vs 46,851; 47,422 vs 47,666; 50,111 vs 50,319), but sends only ~610 messages a second, ~6% of its receives timing out (`0x10004003`). The two loops are one.
- **Glitch** at video 107.6 s ≈ 119.2 s uptime, again in the scripted swipe from page 2 back to page 1 (r1 s3): a rectangle (right half, from the middle of the Calendar widget to the Clock/News row) shows only wallpaper, icons and widget missing, a thin black line on its top edge, for one frame. No `SWEET BLACK` (mostly wallpaper, not black), no odd swaps.
- **Next:** kernel 0219 (198b359): launchd's received messages by id and sender, mediaserverd's `mach_port_construct` flags and results, in the `SWEET SYS` lines. Shim 5549066: `SGLFRAMES=A-B` lists every frame in that uptime window draw by draw with clears, scissors and IOSurfaces. Boot args `notes/bootargs/args-frames.txt` (args-big5 without `sweetprof`, with `SGLFRAMES=119-121`, 589 characters).

## Kernel 0217 run (log 89cc705b, video 22:57): magenta gone

- **Magenta fixed:** `SWEET OPEN: SpringBoard denied r …RuntimeSnapshot-…atx` twice, no panic; the wallpaper goes black (video 18-20 s) → blue (21 s). The black is the time with no snapshot, until the live poster draws.
- **One black rectangle** at video 102.87 s (≈ 120 s uptime, end of the scripted swipe back to page 1, step r1 s3): a band across the Clock and News icons, dark for one frame, solid black for one, then gone. Not the panel noise (that is gone: strip detector found nothing else); looks like a region of one frame left undrawn. No error in the shim's log. Watch whether it recurs.
- **Next kernel (b92fc4b, patch 0218):** `SWEET SYS:` system-call counts of launchd and mediaserverd every 10 s (boot-arg `sweetsys=NAME,NAME`, `-` = off), and `SWEET BLACK:` when a presented frame holds a black rectangle (runs of 140+ black pixels bounded by non-black on 3+ sampled rows, from 45 s, at most 60).
- **Phone app launch:** tap at 128.08 s, first frame after 81 ms, 5 frames over 1722 ms; frame 833 alone took 963 ms of drawing (150 draws, 7 off-screen framebuffers: the zoom over the blurred home screen). First-round launches since 0210: 1678, 1170, 982, 1265, 975, 1722 ms — the usual range, not a new slowdown. At the same time launchd 60% and mediaserverd 35% (the known spin).

## Kernel 0216 runs (videos 22:30:15 and 22:30:24): panic, and magenta still there

- **Panic (my bug):** first boot reached the home screen, then `Kernel data abort` at pc …74b32a8, lr …7575f24, x0 0xfffffe100d3450d3, x1 a kernel constant. 0216 compared `ni_cnd.cn_nameptr` with "RuntimeSnapshot-", but `vn_open_auth` frees that path buffer (`nameidone`, line 695) before the VNOP_OPEN block. Fixed in **0217 (5c0a12b)**: the name comes from `vnode_getname`.
- **Second boot (log 7a3d258a) ran 0215, not 0216:** its open log has `/Library/Wallpaper/…` paths, which 0216 skips, and no `denied` lines; so the magenta in that video is expected.
- **That log shows the reader:** PosterBoard writes `RuntimeSnapshot-home/lock.atx` at about 35 s; at about 36.5 s **SpringBoard reads `RuntimeSnapshot-lock.atx` and `-home.atx`** (and `RuntimeSnapshotMetadata-home.plist`); the very next frame is the magenta one (prog 35's single full-screen draw, swap 14). 0217 refuses exactly that read.

## Kernel 0215 run (log e9bb670e): the snapshot is rewritten at each boot

- At about 35 s PosterBoard writes (write-only) the active poster's snapshots: `PRBPosterExtensionDataStore/59/Extensions/com.apple.WallpaperKit.CollectionsPoster/configurations/C4DB7640-A7AE-481B-8DD7-10A7FABBF8F0/versions/0/RuntimeSnapshot-home.atx` and `-lock.atx` (plus `RuntimeSnapshotMetadata-*.plist`). The magenta shows about 2 s later (swap 10).
- So the snapshot is made anew each boot. Likely mechanism: an .atx holds ASTC blocks; ASTC decoders give **magenta, the error colour,** for invalid blocks, and an all-zero block is invalid. The poster's conversion images are all zero (0213), so the snapshot is encoded from nothing; the dark specks are the few blocks that decode.
- The 300 lines ran out again before any reader (extension binaries, `/Library/Wallpaper/Collections/Bokeh…` plists; the active poster is the Bokeh collection).
- **Next kernel (7cb354c, patch 0216):** open log for any process, only snapshot / .atx / .ktx / .heic / .cpbitmap paths outside system folders and bundles; **read-only opens of `RuntimeSnapshot-*.atx` fail with ENOENT** (logged `denied`; boot-arg `sweetsnap=0` allows them). Expected: black instead of magenta until the live poster.

## Kernel 0214 run (log 6c8df7e3): open log used up by poster descriptors

- PosterBoard rewrites every poster descriptor in `PRBPosterExtensionDataStore/59` at each boot (Emoji 140, Gradient 120, Aegir 20 opens), which used the 300-line budget before the magenta frame; long paths were cut by the log's line limit.
- Seen otherwise: SpringBoard reads widget snapshots (`Caches/com.apple.chrono/snapshot-cache/…`) and `Caches/MappedImageCache/Persistent/highlight-….cpbitmap`.
- **Next kernel (c8a78bf, patch 0215):** skip paths with `descriptors/` or `.app/`, print the last 200 characters of the path.

## Trace run (log b763735b, 0213 kernel + SWEETGL_TRACE=1): the magenta is a cached snapshot picture

- Just before the magenta frame backboardd uploads **one 750x1334 BGRA picture from memory** (`TexImage2D tex 4 … ifmt 0x1908 750x1334 fmt 0x80e1`, row 750); the frame's single full-screen opaque draw (prog 35) shows it.
- No byte order of a blue pixel gives red = blue with little green, so the picture itself is magenta: a ready-made snapshot of the wallpaper (iOS shows one while the live poster loads; the live poster, the blue gradient, replaces it 2 s later).
- That is why no kernel change touched it and why its dark specks never move. Whether the snapshot is a file from an earlier boot or made anew each boot is open.
- iOS 16 keeps poster data under PosterBoard's container, `Library/Application Support/PRBPosterExtensionDataStore/<n>/Extensions/com.apple.WallpaperKit.CollectionsPoster/…`.
- **Next kernel (a8e9079, patch 0214):** `SWEET OPEN: <proc> <r/w/c> <path>` for files with poster / snapshot / wallpaper / .ktx / .heic / .cpbitmap in the path, opened by PosterBoard, SpringBoard, backboardd or a *Poster* process (up to 300 lines).

## Kernel 0213 run (log 809f7331): the wallpaper app's YUV/BGRA images are never filled

- CollectionsPoster's 1105x1160 420f and BGRA images (and the 512x512 420f ones) are **all zero in every plane when freed**, and no other process ever looks them up. They are scratch images for a hardware conversion this phone does not have; the magenta does not travel through them, and the lock result's plane fields are not involved.
- The magenta frame (frame 6 here) is again one full-screen draw of prog 35, the general opaque-image shader (later used ~100 times per sample), 271 ms: just under the 300 ms big-draw log, so its texture is not named.
- **Next run, no new kernel or shim:** the 0213 kernel with `notes/bootargs/args-trace.txt` (args-big5 without `sweetprof`, plus `SWEETGL_TRACE=1` in sweetenv, 587 characters): the shim traces its first 20000 texture uploads and IOSurface binds (sizes, formats, centre pixel), interleaved with the swaps.

## Kernel 0212 run (log 1698ab27, about 18:20): wallpaper images too short-lived to sample

- Magenta still at startup (user).
- The magenta frame (swap 10, frame 7) is one full-screen opaque copy, prog 35, the plain `vec4(t0.rgb,1)` shader, 253 ms: its texture already holds the magenta bytes. The fast path drew it as softpipe would.
- CollectionsPoster's 1105x1160 420f (id 51) and BGRA (52/54/56) images are created between the 37 s and 38 s samples and gone at 38 s; the once-a-second sampler never saw them. backboardd's 1105x1160 copy (id 64, created after the magenta frame) stayed all zero.
- **Next kernel (patch 0213):** large images' bytes when another process looks one up and when the last user frees it (`SWEET PIX: <proc> looked up / freed id …`).
- Suspect if the BGRA image holds the CbCr bytes: the plane fields of the lock result (0x68 + plane * 0x80, from patch 0046), never checked against IOSurface.framework.

## Kernel 0211 run (log ec3478a8, video 17:49): TE fixes the line strips

- **Image checked:** `wp210-boot-0211.img` (`268374d6…`) holds the 0211 kernel (SWEET TE / SWEET PIX strings) and the 5-core command line.
- **Panel TE found:** DSI mode 0 (command), TXRX 0x1023c (EXT_TE_EN off), INTEN 0. `TE_RDY` (INTSTA bit 2) ticks every 16.47 ms (60.7 Hz); `EXT_TE_RDY` only twice in 100 ms at 20 s and not at all at 60 s, nor with EXT_TE_EN. Frames start on TE_RDY: 1112 waits in 210 s, none hit 20 ms.
- **Line strips: fixed.** Same detector, still home screen: 1 strip in 72 s (33.7 s), against about 13 a minute with 0210 and 15 before.
- **No speed cost:** swaps/s through the test match 0210 sample for sample; slow-frame times within run-to-run noise.
- **Wallpaper:** still black, magenta, blue. CollectionsPoster's 420f and BGRA images never pass the kernel's lock/unlock traps, so 0211 logged only backboardd's 1105x1160 copy (id 63): all zero at its first unlock (the black phase).
- **Next kernel (5872b22, patch 0212):** 10-75 s after boot, once a second, the kernel reads 4 bytes at three points of each plane of every large 420f / BGRA / format-0 image and logs them when they change (`SWEET PIX: <s> s id …`).

## Kernel 0210 run (log 24b1a1a9, video 16:45): strips unchanged, wallpaper layouts right

- **Domain 0 left alone, domain 1 restored at 41 s** on the first try. The domain-0 lines at 231-241 s in this log are the previous boot's, left in the ring (identical in e13c888d); this boot ends at 211 s.
- **Thin noise strips: not fixed by 0210.**
  - Video, all frames, row by row against the neighbours: about 20 strips on the still home screen (35.1, 39.8, 43.8, 48.0, 57.5, 58.0, 59.4, 62.2, 65.3, 67.9, 68.3, 75.8, 77.6, 81.1, 82.0, 88.0, 97.1, 97.3, 100.3, 102.6 s) and some later. About 13 a minute; 15 a minute in the 14:37 video with the same detector.
  - Each is a full-width band a few pixels high of **coloured noise** (not a shifted picture), in exactly one video frame (1/60 s).
  - `SWEET PANEL`: 1321 kicks in 210 s, about 8-10 a second on the still screen (backboardd presents about 10 frames/s); the DSI was busy before a START only 23 times.
  - So garbage written into the panel's memory would last about 100 ms, not one frame. More likely the panel scans rows a transfer is writing at that moment: frames are not started on the panel's TE.
- **Wallpaper (black 23.6 s, magenta 24.96-26.97 s, blue after, in the video):**
  - Matches the log: swap 8 shows the home screen, swap 10 the magenta, and frame 8 took 1997 ms before swap 11 (blue; that frame draws the gradient, prog 15 with a 256x1 texture).
  - The planar layouts are right and as CollectionsPoster asked: 420f 1105x1160, Y bpr 1536 at offset 0, CbCr 553x580 bpr 1536 at 2359296.
  - backboardd never binds a 420f image. CollectionsPoster makes a BGRA 1105x1160 image after each 420f one; backboardd makes a 32-bit 1105x1160 one (id 64).
  - In the video's magenta, **red = blue at every spot** (245/245, 244/245, 246/248) and green falls down the screen. A BGRA image read in the wrong byte order cannot do that; Cb,Cr,Cb,Cr bytes shown as B,G,R,A can.
  - The magenta has fixed dark specks (same places for 2 s): part of the wrongly made image.
- **Test run itself:** no rendering glitches (no black bars, no blue widget, no frame that differs from both neighbours); the script did not drift to the Today view.
- **Next kernel (e528e6a, patch 0211):**
  - panel TE: at 20 s and 60 s log DSI MODE/TXRX/INTEN/INTSTA and count TE_RDY / EXT_TE_RDY (INTSTA bits 2/4) for 100 ms, also with EXT_TE_EN briefly if neither ticks; if one ticks like a refresh, every frame waits for it (at most 20 ms) before START (`sweette=0` turns it off). `SWEET TE:` lines; `SWEET PANEL` adds TE waits.
  - wallpaper: `SWEET PIX:` 4 bytes at three points of every plane, at the first unlock of each 512x512+ 420f / BGRA / format-0 image, to find which image first holds the wrong bytes.

## Kernel 6a61c4f run (log e13c888d, about 15:00): the A55 domain does not respond

- **Kernel 6a61c4f ran:** its lines name the method. Domain 1 came back at 41 s on the first try, as before.
- **Domain 0 (A55) stayed at 999-1000 MHz through 19+ tries,** every 5 s, cycling the next index, the far index (1000 MHz), enable 0x301, and enable off/on.
  - Writing index 13 (1000 MHz) did not even move it.
  - **After the 40 s event the A55 clock does not follow this register at all.** Something else (firmware or another block) owns it.
  - With cpus=5 the A55 is only cpu0 (about 3 s of draw time per run), so this is set aside.
- **Next kernel (56e2dff, patch 0210):**
  - stop re-requesting domain 0
  - wait for the DSI to finish a frame before writing and kicking (the line bands)
  - log the planar (420f) surface layouts (the wallpaper)
  - Written against a reconstructed tree: xnu-8796.141.3 from apple-oss-distributions with patches 0001-0209 applied by git apply (0031 and 0041 need blacktop's sweet_hfs).
- **Video (from the user):** the black, magenta, blue wallpaper at startup is still there, plus minor glitches.
  - The wallpaper comes from CollectionsPoster. It creates '420f' surfaces (1105x1160, 512x512) that the kernel's IOSurface reports as `bpe 4 bpr 4480 planes 2` (4 bytes a pixel for a 4:2:0 YUV surface), plus BGRA 1105x1160 surfaces.
  - backboardd's shim never binds a 420f surface (none fails in the log). So the magenta is most likely made inside CollectionsPoster, from YUV planes laid out differently from what it expects.
  - To check: the kernel's plane offsets and row lengths for 420f.

## Run with video (log 895ce656, about 14:35): still kernel 4367afb; display glitches

- **Kernel:** the log's re-request lines are 4367afb's (no "by <method>", three tries), so 6a61c4f's A55 methods were not in this boot.
  - The A78s came back at 41 s again.
  - No draw differed.
- **Boot wallpaper, video 0:39-0:41:** black, then magenta for about 0.8 s, then the right blue.
  - The wallpaper (CollectionsPoster) is a YUV image: surfaces '420f' (bi-planar 4:2:0, full range) and 'L008'.
  - Magenta is what YUV gives with the chroma bytes all high (about 0xFF); zero chroma would be green.
  - So the first frames show the wallpaper's luma with a chroma plane not yet written, or read from the wrong place. To check in the shim: how the 420f planes are bound (plane offsets) at first use.
- **Thin black lines, video 0:41, 0:49, 1:10:**
  - On a still home screen, one camera frame (1/60 s) shows a band a few rows high, across the whole width. In it the picture is cut and shifted sideways (0:49.05 through the Notes/Reminders/Clock/News row, 0:49.55 through the TV/Podcasts row).
  - Not drawing: the frames are the same before and after, and the fast path checks are clean.
  - It is the path from the frame to the panel. AppleCLCD scales each 750x1334 frame row by row into the panel buffer (0197). backboardd alternates two surfaces with different row lengths (surface 1 bpr 3008, surface 2 bpr 3072). The panel is command mode, kicked once per present (0195, `sweet_fbcon_kick(false)`).
  - A transfer that reads the buffer while rows are being rewritten, or without the panel's tearing-effect sync, can show such a band.
  - The earlier one-frame "lower half black" (e38a725 video 1:49) is probably the same family.
  - To look at: present timing against the transfer (TE), or a second panel buffer.

## Re-request run (log 47c1078b, kernel 4367afb, 5-core big-first, about 12:30): A78s restored

- **At 41 s** the halving came again: cpu0 999, cpu1-3 1174.
- **Domain 1 (A78s):** one re-request (neighbour index, then the wanted one) brought it back to 2349-2364 MHz, and it held to the end of the run.
- **Domain 0 (A55):** stayed at 999 through all three tries.
- **The best run so far:**

  | Measure | This run | Previous 5-core runs |
  |---|---|---|
  | Swap rate | **4.51/s** | 3.36-3.49 |
  | Slow frames, mean | **0.59 s** | 0.70 s |
  | Slow frames, median | **0.46 s** | 0.51-0.57 s |
  | Worst frame | 1.4 s | 1.6-2.4 s |
  | Mean first frame | 0.52 s | |

  29/30 steps drew a frame; no draw differed. Draw time 38.4 s (45 s before).
- **Next kernel:** keeps re-requesting for the whole run, and tries three more ways for domain 0.

## Once-a-second clocks (log 189a8195, kernel f007825, 5-core big-first, about 11:55)

- **18-20 s:** the bootloader clocks (cpu0 1999, domain 1 1400, prime 499), state 0/19/29.
- **22 s:** wp210cpumhz has run: 1998 / 2349 / 2399, state 0/6/6.
- **40 to 41 s:** cpu0 1998 -> **999**, cpu1-3 2349 -> **1174**; the prime stays 2380-2404. The state stays 0/6/6 to the end.
- **The first 5-core run** dropped between its 10 s samples around 31 and 41 s, so the same moment. In the 8-core runs the A55s were already at 999 at the boot probe (about 18 s).
- **In the log that second:** a dasd (pid 68) crash report, `exec webbookmarksd`, the first screen frames (swaps 11-15). Nothing that obviously touches clocks.
- **Next (kernel 4367afb):** after a drop, request the index again (neighbour, then wanted) and see whether the clock comes back.

## 5-core big-first run (log f7cd692a, about 11:26): faster despite halved clocks

- **Boot:** `mkadt.py --bigfirst` ADT (from wp210-auto-input, identical to wp210.adt apart from the random-seed), `args-big5.txt` (args-fast1 with `cpus=5`, 604 characters), kernel `1b095684…` (a55-step), shim 2e46631. Boot image `wp210-boot-big5.img`.
  - Logical cpu0 is the boot A55, cpu1-3 the A78s of domain 1, cpu4 the prime A78 (domain 2).
- **Better on every measure:**

  | Measure | 5 cores | Last 8-core runs |
  |---|---|---|
  | Slow frames, mean | **0.70 s** | about 1.0 s |
  | Slow frames, median | **0.51 s** | 0.64-0.70 s |
  | Worst frame | 2.4 s | 2.9-3.7 s |
  | Swap rate | **3.49/s** | 2.9-3.1/s |
  | Mean first frame | 0.58 s | |

  29/30 steps drew a frame; no draw differed.
- **Draw time:** 45 s in the test window, about 62 s before.
  - cpu0 (A55): 5.3 s
  - cpu1-3: 32.5 s
  - cpu4: 7.2 s
- **The clocks halve:**
  - At boot, cpu0 (A55) read **1998 MHz** and cpu1-3 2349. So the A55s can run at 2 GHz.
  - From the second 10 s sample on (as userland starts), and for the rest of the run: cpu0 **999**, cpu1-3 **1174** (exactly half), cpu4 2390-2400 (not halved).
  - The cpufreq state registers do not change (d0 0, d1 6).
  - In the 8-core runs the A55s (logical 0-3) were already at 999 at the boot probe, and the A78s (logical 4-7) never halved.
  - So whatever halves the clock hits the CPUs XNU numbers 0-3, whatever their type, outside cpufreq-hw. Possibly a clock divider, or a kernel path tied to the first four CPUs. **Finding it would give back half the speed of logical 0-3.**
- **launchd (64%) and mediaserverd (56%) still spin;** with 5 cores they take A78 time.

## 2e46631 run (log 89095bc7, about 11:13): the 0x502 errors are gone

- **No 0x502 at all:** no `EGLImageTargetTexture2D error 0x502` and no `copy error 0x502` in the whole log, at boot included (there were 6-20 per run before). Also not a single `texture N immutable` line.
  - So the textures were not immutable: the errors were **stale**. glGetError returns the first error recorded since the last call, and CA's own earlier GL calls had left one pending. The shim read it after its upload and took a good bind for a failure.
  - The fix works because it calls glGetError right before the upload, which clears the stale error. To do properly: clear the pending error before each upload (it does now), and log what was pending, to find the CA call that raises it.
- **Video** (WhatsApp 11:14): the weather widget stays "No weather data" on the Today view the whole time.
  - A scan for one-frame dark bands (15 fps, rows suddenly dark against the frames on either side) finds nothing but an app-launch zoom. The same scan on the previous video finds its glitches (1:49, 2:34, and 2:27, 3:01, 3:06).
  - The News app did not open this run (the script's path differed), so its launch is not retested directly.
- **Run:** 28/30 steps drew a frame. Swipe rate etc. as before.

## e38a725 run (log aba34a49, a55-step kernel, about 10:45): spot checks and video

- **Checks:** 402 spot checks and the first checks, **553 compared draws, 0 differed**. The fast path drew exactly what softpipe draws everywhere it was checked.
- **Run:** 30/30 steps. No panic or crash, only the usual boot messages.
- **Video** (WhatsApp 10:49):
  - **Today view, weather widget as a plain blue square:** shows again when the Today view opens, then turns into "No weather data" on glass. With no differences in any check, this is most likely the widget's placeholder look while it loads (the weather widget's background is a blue sky gradient), not a drawing error.
  - **Top Stories widget:** once showed its grey placeholder boxes without its titles. Also a loading state.
  - **One frame (video 1:49, the round 1 swipe right back to page 1):** the lower half of the screen is black and the home screen top is drawn. It is the only one in the run. The fast path is checked and clean, so this is more likely the display path: the single-buffered framebuffer caught mid-copy. To watch for.
  - **Correction (you pointed at 2:32 and 2:34):**
    - The weather widget turns from "No weather data" to plain blue at 2:32.5, after showing correctly: not a loading look.
    - Frame by frame at 2:34, the News app's launch shows black bars over its title and text lines.
    - Both line up with texImageIOSurface failures: surface 114 642x1000 at `exec News`, surface 112 750x184 during the Today view. Both are `EGLImageTargetTexture2D error 0x502`, which Mesa raises only for immutable (glTexStorage) textures.
    - **2e46631 copies into such textures with glTexSubImage2D.**
  - **Not glitches, but not what the script means:** in rounds 2 and 3 swipe right ends on the Today view, and the following taps open Apple News and Spotlight instead of the Phone app.

## wp210-a55-step kernel run (log 7268fa74, kernel `1b095684…`, shim 47ab084, about 10:15)

- **Kernel 0208 ran:** `domain 0 already at index 0: stepped to 1 first`, then index 0 again. **The A55s still read 999 MHz.** Writing the CSRAM state register does not move the A55 clock; something else sets it. Still open.
- **Run:** comparable to the last one. 2.84 swaps/s, 30/30 steps, slow frames mean 0.94 s, median 0.60 s, worst 3.1 s. No draw differed.
- **Video** (WhatsApp 10:16):
  - **Control Center:** its background is now the blurred home screen, as on a real iPhone (it was missing before).
  - **Spotlight:** its blur looks right.
  - **Today view:** for about 3 s (video 2:23-2:26) the weather widget shows as a plain bright blue square, without its glass material and text. It is back to normal at 2:31. Then the scripted tap opens Apple News. Not yet explained: it may be a widget reload or a drawing bug.

## 47ab084 run (log 27f57680, `SGLFAST=1`, about 09:18): the A55s

- **Self-check:** no draw differed.
- **Steps:** 30/30 drew a frame. Median first frame 0.29 s.
- **Slow frames:** mean 0.94 s, median 0.62 s, worst 3.9 s. The mean and median are the best so far.
- **Swap rate:** 2.85/s.
- **Threads from 4096 pixels:** the CPU path went from 20.1 s to 12.7 s per test run.
  - darken tint: 272 to 58 ns/px
  - alpha copy: 166 to 76 ns/px
  - alpha tint: 182 to 69 ns/px
- **Draw time by CPU** (softpipe and the fast path, test window): **60% on cpu0-3** (the A55s at 999 MHz). The A55s total 37.2 s, the A78s 24.5 s. backboardd's drawing thread spends most of its time on the slow cores, because the ADT presents one SMP cluster.
- **The A55 clock:** the domain 0 register read index 0 (2000 MHz) before wp210cpumhz wrote it, and enable 0x301. The A78 domains, left at index 19 and 29, moved when written. Writing the index a domain already holds probably does nothing.
  - **Kernel branch `wp210-a55-step` (cbb5e10, patch 0208):** if a domain already holds the wanted index, write the next index first, wait 2 ms, then the wanted one. It logs `SWEET CPUFREQ: domain N already at index I: stepped to J first`.
  - Built by the xnu workflow (workflow_dispatch on that branch); boot image as above with `args-fast1.txt`.
  - If the A55s then read about 2000 MHz, all softpipe and CPU-path time on them should about halve.

## 0e13161 run (log 0ca183a3, `SGLFAST=1`, about 08:58)

- **Self-check:** no draw differed.
- **Steps:** 30/30 drew a frame. Median first frame 0.25 s (the best so far), mean 0.73 s.
- **Swap rate:** 2.28/s (a noisy measure).
- **Qualifying draws softpipe drew** (self-checks, or waiting for them): 9.6 s per test run, down from 14.8 s.
- **CPU path by kind,** over the test (ms / Mpx, then ns per pixel):

  | Kind | ms | Mpx | ns/px |
  |---|---|---|---|
  | copy | 6603 | 212 | 31 |
  | darken tint | 4108 | 15 | 272 |
  | tint | 1488 | 34 | 44 |
  | noisy copy | 1329 | 85 | 16 |
  | alpha copy | 1278 | 7.7 | 166 |
  | fill | 1269 | 233 | 5 |
  | alpha tint | 1109 | 6.1 | 182 |
  | circle | 891 | 3.6 | 247 |
  | blur | 833 | 7.5 | 111 |

  On one host core: tint 34, alpha tint 17-32, darken tint 34, circle 41 ns/px (`notes/tools/fptest/bench.c`). The phone is 6-8 times slower, as if the draws ran on an A55 at 1 GHz.
- **Next build:**
  - dispatch_apply from 4096 pixels (was 65536)
  - draw time by CPU number, to see where backboardd's render thread runs
  - If it is the A55s: raise their clock (they read 999 MHz), or mark the clusters E/P in the ADT so XNU's AMP scheduler puts UI threads on the A78s.

## d8a55df run (log 62a4a7ac, `SGLFAST=1`, about 08:30): blur on the CPU

- **Blur:** recognised (5 programs) and drawn here. Up to 40 blur draws per 10 s, no differences.
- **Steps:** 30/30 drew a frame (first time), median first frame 0.32 s.
- **No 10 s frames any more:** worst slow frame 3.1 s (11.3 s before), mean 1.0 s.
  - Swap rate 2.65/s. The last runs were 3.72, 2.45, 2.58, 2.65: the swap count is a noisy measure, and the latencies show the change better.
  - tap_dock1, first frame: 0.20/0.08/0.32 s. It was 0.69/5.4/4.4 s in e5f492c.
- **Kinds not handled are almost gone from softpipe:** "kind" was 20-60 ms per 10 s, against about 2 s before.
- **What remains:**
  - **The CPU path:** about 3 s per 10 s; pixels 2.1-3.1 s, map 0.3-0.5 s.
  - **Qualifying draws softpipe drew:** self-checks, and draws waiting for their kind's checks. About 15 s per run.
  - **Shape rejects:** 0.5-0.85 s per 10 s.
    - **Masked nine-slices (prog 13):** rotated (the meshes are logged), so not rectangles.
    - **Mix (prog 27) and masked supercircle (prog 65):** corner cells are single triangles (the cell's other triangle has zero area).
  - **Texture rejects:** 0.3-0.45 s per 10 s.
- **CPUs:** cpu0-3 (A55) read about 999 MHz, cpu4-7 (A78) about 2.36 GHz.
- **Next build (0e13161):**
  - checked enough after 3 draws covering 1M pixels
  - nine-slices are verified as a whole (they could only wait before)
  - per-kind CPU time and pixels

## 9bfed51 run (log 86650232, `SGLFAST=1`, about 07:55)

- **Self-check:** no draw differed. 2.58 frames/s, 27/30 steps, median first frame 0.41 s. It ended on the home screen (10/s).
- **Recognised:** all four new kinds (prog 27 mix, 45 supercircle, 69 masked supercircle, 89 circle).
- **Circle:** drawn on the CPU (130 draws, verified).
- **Masked supercircle (prog 69, about 5 s per run) and mix (prog 27):** almost every draw was rejected as a shape. For prog 27, 8 triangles don't pair into rectangles. The detail lines for prog 69 weren't printed, because the shared budget was used up early in the boot.
- **Blur vertex shaders:**
  - 4 taps at `t0 + offset[i]`, or 14 at `t0 ± offset[0..6]`.
  - The fragment shaders take 4, 8, 10, 12 or 14 of them, in symmetric pairs, weights `weight[0..1]`, and divide by alpha when `divide` is set.
  - `notes/tools/srcs.py` pulls the sources out of a decoded log.
- **Next build (d8a55df):**
  - the blur kind, generic: parsed from both shaders; float bilinear sampling as softpipe does it, clamp to edge
    - host test `blurtest.c`: 4.3M pixels, max difference 1
    - a full-screen 12-tap pass takes 137 ms on one host core (softpipe 2.1-2.6 s on the phone)
  - detail budget per reason per kind
  - meshes of failed pairings logged

## 5956cb2 run (log e556f5f9, `SGLFAST=1`, about 22:42): diagnostics

- **Self-check:** no draw differed. 2.45 frames/s, 26/30 steps (a slower run; this build changed no drawing). It ended on the home screen this time (10 swaps/s after the test).
- **Draws over 300 ms (34):** the blur passes are the big ones. Programs 45, 95 and 39 read 752x1336 and write 756x1340 or 750x1334, at 2.1-2.6 s per draw.
- **Blur shaders** (unrecognised `fs 0 … vs 0` programs): CA's separable Gaussian.
  - Each pass reads 4-12 taps of texture0 at texcoord0..13, with symmetric weights `weight[0..1]`.
  - With `divide`, the result is divided by its alpha.
  - The tap offsets are computed in their own vertex shader, so 9bfed51 logs unrecognised vertex shaders.
  - About 10.5 s per test run in softpipe.
- **Shape helpers, now in the log verbatim:** `supercircleImage` (pow 2.68 superellipse) and `circleImage`, both antialiased with `fwidth`.
- **Time per test run:** softpipe (kinds not handled) about 23 s; the CPU path about 18 s (prog 13, masked nine-slices, 9.6 s in all), so the CPU loops are worth speeding up too.
- **Next build (9bfed51):**
  - supercircle and circle times colour
  - texture times supercircle mask (program 69, 2.3 s)
  - mix(texture1, framebuffer, texture0.a) (program 27, 2.5 s)
  - host test `notes/tools/fptest/shapetest.c`: 17.6M pixels against a double model of softpipe's coarse derivatives, max difference 1

## e5f492c run (log 104d951b, `SGLFAST=1`, about 22:20): 3.72 frames/s

- **Self-check:** no draw differed (the colour-matrix and ONE/ONE kinds included).
- **Test window:** 3.72 frames/s (3.39 for 9a67231; same measure, the mean of the swap rate between start and done). **28/30 steps** drew a frame (best). Median slow frame 0.76 s (0.87 s).
- **Two 10-11 s frames,** both in tap_dock1 (rounds 2 and 3): one unrecognised program (45 this boot, `fs 0`) took 9.1 s for 2 draws. In other frames the same program is the small blur chain (288x139, 721x715, about 10 ms a draw). Without those two frames the mean slow frame would be about 1.0 s.
- **Stuck on Control Center at the end:** in round 3 SpringBoard laid out Control Center again while the swipe was in progress (42 layout warnings between touch down and up). It drew 2 frames in 3 s, and the Home press at 211 s came while it was still opening and changed nothing. Afterwards nothing animates (0 swaps/s; earlier runs went back to the home screen's 10/s), and SpringBoard and backboardd are idle, not spinning. It looks like a missed Home press, not a hang. To check: press Home or swipe it down.
- **Still in softpipe:** supercircle mask (63, 1.9 s per 10 s), circleImage (77), the blur programs, ARGB-swizzled textures (tex rejects).
- **Next build (5956cb2):** diagnostics only. It logs every draw of 300 ms or more, and the whole source of unrecognised fragment shaders, so the blur and circle-mask kinds can be written next.

## 9a67231 run (log 18eee082, `SGLFAST=1`, about 21:58): 3.39 frames/s

- **Self-check:** no draw differed.
- **Test window:** 3.39 frames/s (2.65x the 1.28 before the fast path). Slow frames 1.37 s on average, median of all 0.85 s, worst 6.5 s; the first frame after a step took **0.76 s** on average (best); 26/30 steps drew a frame.
- **Masked nine-slices:** 6027 of 10487 draws now run here. Some nine-slices failed to pair (18 triangles): cells of zero width or height.
- **Other kinds:**
  - luminanceCurve: 45 draws
  - ONE/ONE (additive) blends: rejected (programs 25, 7)
  - colour matrix over the backdrop: programs 31 (4 rows, 5%) and 51 (3 rows, 4%)
  - also left: supercircle masks (63) and blur programs (71, 91, 59)
- **Next build:** flat cells skipped in pairing, the ONE/ONE blend, and the colour-matrix kinds.

## Display: black bars (question at 21:56)

- **Cause:** the panel is 1080 x 2412 (NT37705 FHD+, `goodix,panel-max-x/y` and `tpd-resolution` in the device tree), about 20:9. iOS runs as an iPhone 8 at 750 x 1334 (16:9), scaled to the panel's width (1080 x 1921). That leaves about 245 pixels black at the top and bottom.
- **Options:**
  - render iOS taller: the native way, but costs more pixels and needs a size the iPhone 8 doesn't have
  - stretch vertically: distorts the image
  - zoom: crops the sides
- **Other iPhones:**
  - **iPhone X** (A11 like the iPhone 8, iOS 16, 1125 x 2436): about 37-pixel bars, but 2.7x the pixels, no Home button (gestures), and a different IPSW and device tree
  - XS/XR and later: arm64e userland (pointer authentication), which the WP210's Cortex-A78/A55 cores lack (only the A78C variant adds it). Not practical.
- **Decision for now:** keep the iPhone 8 and its bars until rendering is several times faster.

## f7ea6b1 run (log aebf997c, `SGLFAST=1`, about 21:36): fastest frames so far

- **Self-check:** no draw differed.
- **Test window:** slow frames 1.43 s on average (1.9-2.2 s before), median of all 0.85 s (1.6-1.7 s), worst 4.9 s (9.5-25 s before); **29/30 steps** drew a frame. Frames/s 1.86; the count follows how much is animating, so frame times are the better measure.
- **The mask kind** (program 13, 27% of the time) qualified for 14 of 10289 draws:
  - its mask texture is LINEAR_MIPMAP_LINEAR (tex rejects, 13.5 s)
  - its nine-slices' 6-index groups are not one rectangle each (shape rejects, 11.3 s)
- **Also:**
  - program 5 copies sometimes blend ZERO / ONE_MINUS_SRC_ALPHA (dst-out)
  - program 29 (luminanceCurve over the backdrop) is 14%
- **Next build:**
  - nine-slice triangle pairing
  - mipmapped textures taken when not minified
  - luminanceCurve kind
  - dst-out blend

## 3a1708a run (log 518ec7c1, `SGLFAST=1`, about 21:14)

- **Self-check:** no draw differed, including the new darken kinds (alpha-tint+darken 1486 draws, copy+darken+noise 46).
- **Test window:** 2.44 frames/s. Slow frames averaged 1.9 s (median of all 1.7 s, worst 9.5 s); **27/30 steps** drew a frame (best so far); the first frame after a step took 1.11 s on average.
- **The check budget of 60 was too high for rare full-screen kinds:** the copy+darken shader came only 46 times, so every one was drawn twice (softpipe and CPU, 14 s for 41 draws).
- **The 10 s summary line passed the 512-byte log limit** and was cut.
- **Left in softpipe:**
  - program 13, the masked nine-slice: 16%
  - program 29, luminanceCurve over the backdrop (34 draws, 0.3 s each): 10.5%
  - programs 31 and 51 (colour matrix over the backdrop), 89 (no fast vertex shader), 65 (clamped supercircle mask) and 95 (circleImage tint)
- **Next build:**
  - multi-rect draws (up to 16)
  - the mask kind (`color*s0*s1.a`)
  - check budget 10
  - the summary in two lines (`fast mode` and `fast not`)

## 92e026d run (log bdf90282, `SGLFAST=1`, about 20:55): 2.75 frames/s

- **Self-check:** 519 draws matched, none differed.
- **Test window:** 2.75 frames/s (2.15x the 1.28 before the fast path). Slow frames averaged 2.2 s (median of all 1.6 s, worst 9.7 s); 25/30 steps drew a frame; the first frame after a step took 0.79 s on average.
- **The noise copy now runs on the CPU:** 1212/1212 draws. Its gradient source needed the format copy. Map rejects: 0.
- **Fast path:** 18638 draws, 21.8 s (map 4.6 s, pixels 17.2 s). Rejects: kind 81 s.
- **Left in softpipe:**

  | Program | Shader | Share |
  |---|---|---|
  | 13 | masked nine-slice | 17% |
  | 21 | alpha-tint + darkenSover over the backdrop | 15% |
  | 39 | clamped copy + noise, 29 draws of about 350 ms | 10% |
  | 19 | copy + darkenSover + noise | 9% |

  Then a circleImage tint (program 77) and programs 89 and 29.
- **Next build (commit after 92e026d):** the two darken kinds and clamped variants of every kind.

## 27eb0f3 run (log ec68489c, `SGLFAST=1`, about 20:32): 2.09 frames/s

- **Self-check:** 455 draws matched, none differed.
- **Test window:** 2.09 frames/s (1.28 before the fast path, 1.60 with a09c1a7). Slow frames averaged 2.7 s; 24/30 steps drew a frame.
- **Turned textures fixed every shape reject:** 0, was 41 s.
- **Fast path:** 21248 draws, 28.2 s (map/flush 11.9 s, pixels 16.3 s).
- **Rejects:** kind 75.8 s, **map 39.8 s**.
- **The map rejects are the noise copy** (program 17 in this boot, 29% of the time, kind 7). Mapping its 256x1 gradient source failed. The commit after 27eb0f3 logs why and converts other plain formats to an RGBA copy.
- **Next costs:**
  - program 5 (copy, almost all fast): 18%
  - **program 23** (`color*s0*s1.a`, nine-slices of 54 indices): 13%. The next fast-path target: needs several rects per draw, a second texture and a second texcoord.
  - program 13 (alpha-tint with darken over the backdrop): 11%
  - program 11 (copy with darken plus noise over the backdrop): 6%
  - programs 45, 35 and 25

## a09c1a7 run (log 215a7147, `SGLFAST=1`, about 20:10): best so far

- **Self-check:** 453 draws matched, none differed.
- **Atop blending works:** opaque copies with atop now qualify (1291 draws).

  | Run | Frames/s in the test window | Average slow frame | Steps with a frame | Mean first frame |
  |---|---|---|---|---|
  | t40 (no fast path) | 1.28 | 4.6 s | 14/30 | 1.16 s |
  | eed85c5 | 1.49 | 3.2 s | 23/30 | 1.30 s |
  | e0ea1da (edge rule too strict) | 1.35 | 4.0 s | 22/30 | 1.84 s |
  | **a09c1a7** | **1.60** | 3.2 s | **24/30** | **1.11 s** |

- **Fast path:** 15117 draws, 20.5 s (map 5.2 s, pixels 15.3 s). Rejected draws cost 117 s: kind 75 s, shape 41 s.
- **The noise copy (program 9) is now the costliest program: 32%.** It is classified correctly, but all its draws failed the shape check. Its texture is 256x1, a gradient along the window's y axis (u follows y).
  - **Next build:** turned textures (`fast_uv`) and a reason logged for every shape reject.
- **Next costs:** program 5 (copy) 15%; programs 21, 13 (mask nine-slice), 45, 39, 29 and 19 between 3% and 9% each.

## e0ea1da run (log a685589a, `SGLFAST=1` self-checking, 19:46)

- **Self-check:** 365 draws checked, none differed.
- **The whole-pixel edge rule was far too strict:** 81 s of draws rejected as shape. These were scaled and moving layers with edges like x 2.11-831.44.
  - Copies qualified for only 2942 of 6667 draws; the noise copy (program 9, classified correctly as kind 7) and atop qualified for 0.
  - Test window: 1.35 frames/s, slow frames 4.0 s on average, worst 7.3 s. This is not comparable with 4b54b84f because of the rejects.
- **Cause and fix (a09c1a7):** softpipe (`sp_setup.c`, half-pixel centres) covers rows from `ceil(y - 0.5)` but columns from `(int)(x + 0.5)`, each up to the far edge's value, exclusive. That differs from `ceil(x - 0.5)` only when an edge is exactly on a half pixel, which was the sliver (right edge 739.5). The fast path now uses softpipe's column rule, without the whole-pixel restriction.

## Speed run (log 4b54b84f, eed85c5, `SGLFAST=1`, about 19:05): first real gain

- **Frame rate in the test window:** 1.49 frames/s, against 1.28-1.30 in all earlier runs (+15%).
- **Slow frames in the test window:** 29, totalling 92.6 s, so 3.2 s on average (4.6 s before). The worst frame was 10.7 s (earlier runs: 14-25 s).
- **Responsiveness:** in test round 3, 9 of 10 steps produced a frame (earlier runs: 1-3).
- **Fast path:** 13612 draws in 14 s (map/flush 3.0 s, pixels 10.8 s), about 1 ms a draw.
- **softpipe for the rest:** 124 s (kind 111 s, blend 11 s).
- **Next build (commit after eed85c5):**
  - copy + noise and tint + noise
  - atop blending
  - whole-pixel edges only
  - clamped blends

## Verify run (log d6cfddf3, eed85c5, `SGLFAST=2`, 18:23)

- **Verification:** 383 draws match and 4 do not. All 4 are the same draw: alpha-tint, premultiplied blend, rect x 737-739, y 15-24, a 2-pixel sliver.
  - softpipe colours the column just past the right edge (x 739) and the fast path doesn't
  - so the two use different coverage rules for **non-integer rectangle edges**
  - fix: fast-path only rects with integer edges
- **Qualifying:** 20137 of 46873 draws (43%, was 27%): fill 6248, copy 10640, tint 2067, alpha-tint 277, alpha 903, opaque 2. They took 84.1 s of softpipe time; draws rejected as kind took 104.7 s.
- **No straight or mixed blends seen.** Program 15's blend is **DST_ALPHA / ONE_MINUS_SRC_ALPHA** (`0x304` = GL_DST_ALPHA): source atop destination. Earlier notes misread it as SRC_ALPHA.
- **Time by program:**

  | Program | Shader | Share | Qualifying draws |
  |---|---|---|---|
  | 5 | copy | 27% | 10638 / 10728 |
  | 9 | copy + noise | 18% | 0 |
  | 13 | `color*s0*s1.a`: a second texture's alpha as a mask, 8-9 rects a draw | 13% | 0 |
  | 3 | fill | 12% | 6247 / 6413 |
  | 7 | tint | 8% | 2015 / 2026 |
  | 15 | opaque copy, atop | 5% | 0 |

  Then a few huge draws: program 45 (no recognised shaders, 2 draws, 5.7 s), 19 (darken over backdrop), 39 (clamped copy + noise) and 51 (colour matrix over backdrop).
- **Program list** (`fast link` lines): the noise variants (copy, tint, clamped copy, mask), the backdrop blends (darken, plus-darker `R=S+D...`, mix, luminance curve, colour matrix, vibrantDark), `supercircleImage` and `circleImage` shapes, and `sgl_vcm`, `sgl_nop` and `sgl_vblur`.

## Control Center rendering (video 17:38, seen in every run)

- **What happens:** Control Center opens about 12 s after the swipe-up. Its background is missing, normally an opaque dark or blurred layer (Reduce Transparency is on). The home screen shows through, undimmed and unblurred, and the modules look translucent over the icons.
- **It stays open to the end of the test.** The final Home press probably arrived while it was still animating in.
- **Not caused by the fast path:** it looked the same in earlier runs.
- **Lead:** in the shader-dump boot (log 8e3714c1), CA's `create_shader` hook logged **texture function 0x3d MISSING**. CA drops draws whose texture function its GL renderer lacks; that is how 0x2d, 0x14, 0x26 and 0x27 were found and supplied (`sgl_texfns`). 0x3d is not identified yet.
- **Next:** log the caller address for MISSING functions and symbolicate it with ipsw. The hooks currently install only with `SWEETGL_TRACE=1`.
- **Also seen:** opening the Phone app showed a white screen for about 20 s.

## Next steps

1. **eed85c5:** built and checked (16275584 bytes, signature valid). Install with `install-sweetgl-diag-eed85c5.sh` (`OLD=b1059f33…`, `NEW=141eb8a7…`, field-level catalog check, no hash refresh).
2. **Verify run:** boot `wp210-boot-fast2.img`. This is the first check of fill, tint, alpha-tint and the straight and mixed blends against softpipe, and of the threaded loop.
3. **Speed run:** only if verification is clean, boot `wp210-boot-fast1.img`. Compare against the bb529ae and 14f179d runs:
   - frames per second inside the automated-test window (1.25-1.30 so far)
   - map vs pixel-loop time
   - the program table
4. **Then:**
   - identify the expensive unknown programs from the `fast link` lines (program 9: darken with backdrop read plus noise; programs 47, 39 and 51: few, huge draws)
   - the noise-dither variants of copy and tint
   - draws of several rectangles at once
   - the ARGB-swizzled textures
5. ~~Control Center background~~: drawn correctly since the wp210-a55-step run (blurred home screen) and in the llvmpipe runs; texture function 0x3d never needed supplying. Recheck on 0251.
6. **Lower priority:**
   - ~~the 0x502 setup errors~~ gone since shim 2e46631 (stale glGetError)
   - ~~the launchd and mediaserverd spin~~ fixed by 0222 (`sweetdeny`); 0251 idle TOP 14-17% (kernel_task 7-9%, backboardd 5-6%)
   - the A55 MHz reading
   - llvmpipe or a multi-threaded rasterizer as the long-term renderer (the 17.2 MB installed size limit applies)

## Rules followed

- **No blind writes:** nothing is written to the phone before the `--check` output has been reviewed and the write confirmed.
- **No bypassing the metadata check:** its hashes are refreshed only after the changed blocks are identified (and node 19204 is confirmed unchanged).
- **Keep backups** until a new install is verified working.
- **Commit after cause:** shim behaviour changes only once a cause is known. The fast path is behind `SGLFAST`, and the default is count-only.
- **Verify before speed:** from e0ea1da, `SGLFAST=1` checks the first 60 draws of each kind and blend against softpipe before drawing them itself, and hands back any kind and blend that differs. One fast1 boot gives both the check and the speed numbers; `SGLFAST=2` (verify only) is no longer needed.

## Files in this branch

- `notes/scripts/`:
  - install scripts for BGRA, 0x502, 22ec055, d17061a, fedeca3, 41be079, 75b34d3, bb529ae and 14f179d (each with the hashes it was last run with), and eed85c5 (field-level catalog check)
  - `check-metadata-readonly.sh` (latest version: the same 9 hashes as the 14f179d install)
- `notes/tools/`:
  - `pull-sweetlog.bat`
  - `resolve-callers.sh`
  - `prof.py`
  - `fptest/` (host test and benchmark for `fastpath.c`)
  - `catalog-check/` (the field-level catalog check and its test)
- `notes/bootargs/`:
  - `args-freq.txt`
  - `args-fast2.txt`
  - `args-fast1.txt`

# History (earlier notes)

### Where things are

- `main`: unchanged shim commit 1465988 (BGRA upload for format-0 4bpp IOSurfaces).
- `sweetgl-diag-0x502` (pushed): diagnostic branch on top of 1465988.
  - 37e8346 diagnostic + flush timing (too large to install)
  - 71ca6c4 trimmed flush timing and log strings (too large)
  - c3cc1e7 validation-only diagnostic (too large by 64 bytes)
  - 471a76c validation-only diagnostic, no validate-status query (too large by 32 bytes)
  - 22ec055 old window-trace code removed; built and installed on the phone (latest)
- Build artifacts come from the `sweetgl-sw` workflow (run by hand on the branch).

### Build artifact sizes (sweetgl.dylib)

| Commit | Size (bytes) | SHA-256 (prefix) | Fits 17208704? |
|---|---|---|---|
| 37e8346 | 17208896 | 74b69df0… | no (+192) |
| 71ca6c4 | 17208768 | 60c6886c… | no (+64) |
| c3cc1e7 | 17208736 | 71205f7a… | no (+32) |
| 471a76c | 17208736 | 08df3a47… | no (+32) |
| 22ec055 | 17208160 | (pad 552d50d6…) | yes (-544) |

The installed file's catalog size is 17208704 bytes. The build is ad-hoc
signed and its signature grows 32 bytes per 4 KiB page, so small trims often
don't change the size.

### Install status (2026-11-14 00:51)

- Build 22ec055 installed on the iOS volume with `install-sweetgl-diag-22ec055.sh`.
  - Payload: `sweetgl-diag-22ec055-allocation.bin`, 17211392 bytes, SHA-256 `552d50d6…`.
  - `--check` passed, then `--install` reported `INSTALL VERIFIED`. No reboot performed.
  - The phone's current shim (before the install) was the BGRA build, SHA-256 `309a61d7…`. It's backed up in `before-bgra.bin` on the PC (hash verified) and on the phone.
- Catalog metadata expected hashes were refreshed for the four blocks changed by the iOS boot (see below). Those four current values were cross-checked against the phone's reads and the catalog dump.
- Next: reboot to iOS, run the usual test, then pull the sweetgl log and video.

### Phone state

- Trace boot image (`wp210-boot-trace.img`) flashed to boot_a; set_active a.
  The phone reaches the iOS home screen.
- Shim on the iOS volume: build 22ec055 (installed 2026-11-14 00:51), replacing the BGRA build.
- Backups: original pre-BGRA shim `2db9d1eb…` (PC copy in `C:\Users\artzi123\Downloads`);
  BGRA shim `309a61d7…` (`before-bgra.bin` on the PC and on the phone).

### Trace results (log a9b74635, video 5d43f78e)

- Surface copy errors (`0x80e1`) are gone: all 28 texImageIOSurface/attachImage lines report err 0.
- No upload goes to texture 0.
- Three `GL_INVALID_OPERATION` (0x502) errors remain, all after fbfetch draws
  (programs 19, 21 and 27) into framebuffer 2 / texture 3. Cause not yet known.
- Video: 96.7 s, 60 fps. Motion onsets at about 2.1, 9.5, 16.2, 28.5, 40.4, 68.5, 84 s.
  The sweetlog has no timestamps that match these, so no swipe latency yet.

### Install check: blocked on catalog metadata

The install script (`scripts/install-sweetgl-diag-0x502.sh`) refuses to write
unless the nine catalog blocks match the hashes it expects. They no longer do.
The changes come from the iOS boot in the trace image, not from our install.

- Device layout: iOS volume starts at device block 119713536 (4 KiB units) on /dev/block/sdc.
- Volume header (block 119713536): lastMountedVersion HFSJ; modifyDate
  1970-01-01 00:02:27 UTC, about 2 minutes after the trace boot's clock started.
- Catalog file extents (volume blocks → device blocks):
  - 183682 × 16384 → 119897218
  - 211717 × 8192 → 119925253
  - 1133760 × 8192 → 120847296
  - 1729132 × 8192 → 121442668
- Changed blocks (all inside catalog extent 1): 119713536, 119897218, 119897220 (6 blocks), 119897768.
- Unchanged blocks: 121450324, 121450322, 121448304, 121448452, 121448308.
- The catalog record for `/usr/lib/sweetgl.dylib` (file ID 318814, parent folder `lib` ID 313920):
  - logical size 17208704
  - one extent: device block 122729397 × 4202 blocks
  - this matches the install script's target. The file hasn't moved; only its size limit matters.
- Current SHA-256 of the four changed blocks (after the trace boot):
  - 119713536: 0c8892a2…
  - 119897218: 9493e6ef…
  - 119897220: 6b9dfaed…
  - 119897768: 5bb364e7…
- The expected (old) hashes are in `scripts/install-sweetgl-diag-0x502.sh`.
  Replacing them is a decision to make only after the size problem is solved.

### Open items

1. Reboot to iOS with build 22ec055 installed; confirm the phone reaches the home screen.
2. Check the new sweetgl log: `GL error 0x502` lines and the `sweetgl: diag` validation messages.
3. Swipe latency still needs a sync marker. The shim has no touch timestamps yet.
4. Three remaining 0x502 draw errors (fbfetch); the diagnostic in 22ec055 should show the cause.

### Rules followed so far

- No writes to the phone without `--check` output reviewed first.
- The metadata check is not bypassed by editing its hashes.
- Keep backups (PC and `/data/local/tmp/sweetgl-check.*`) until a new install is verified working.
- The install script copy in `scripts/install-sweetgl-diag-22ec055.sh` is the one that ran (SHA-256 `e0c8df12…`).

### Update 2026-11-14 09:45

- Log cfa49be2 (first boot with 22ec055): no copy errors (91 upload/attach lines, all err 0).
  Three 0x502 errors, each on the FIRST fbfetch draw of programs 19, 21, 27 (fb 1 / texture 1);
  draws 2-9 of the same programs have no error. glValidateProgram log is empty for all three.
  User reports the UI is even slower with tracing on; video testing dropped for now.
- Build d17061a (fbfetch trace limit 12 -> 200 per program): 17208160 bytes, fits.
  Allocation SHA-256 08cc1bf0…; installed with `install-sweetgl-diag-d17061a.sh` (bbccaa85…): INSTALL VERIFIED.
  Replaced 22ec055 (552d50d6…).
- After the 22ec055 boot, five catalog blocks changed: the usual four plus 121448308 (catalog node 19204,
  which holds the sweetgl.dylib record). Diffing that node against the earlier dump: only /usr/lib/dyld's
  access date changed. sweetgl.dylib record unchanged (17208704 bytes, 122729397 x 4202).
- Every iOS boot changes the catalog blocks, so the check needs refreshing each time. Idea: make the
  script verify the shim's catalog record directly instead of whole-block hashes.
### PMIF on stock Android (kp6, 2026-11-18)
- The `spmi_mtk_pmif` driver keeps its mapped bases in its static template `mt6xxx_pmif_arb`
  (+0x00 PMIF, +0x10 SPMI master). Read through those pointers with kprobes:
  `notes/firmware/android-kp6-pmif-spmimst.txt` (PMIF 0x000-0x8fc, SPMI master 0x00-0xfc, uptime 1015 s, DRAM 1866).
- Key PMIF words (mt6xxx_regs): INIT_DONE 0x000=1, INF_EN 0x024=0x7effff, 0x028=1 (clkbuf CONN inf),
  ARB_EN 0x150=0x7affff, CMDISSUE_EN 0x3b8=1, TIMER_CTRL 0x3e4=3, SPI_MODE_CTRL 0x408=0x225d,
  IRQ_EVENT_EN_0 0x420=0x80000000.
- Patch 0247 dumps the same blocks on our kernel before/after DVFSRC_INIT (`SWEET PMIF:` / `SWEET SPMIMST:`);
  compare with `notes/tools/android/pmifcmp.py kp6.txt sweetlog.txt`.
- **0247 result (log 6ab44313, kwt c9f6d7b, run 44394786623):** PMIF vs Android (`notes/firmware/pmif-diff-0247-vs-android.txt`):
  every enable/config word matches (INIT_DONE, INF_EN 0x7effff, ARB_EN 0x7affff, CMDISSUE_EN, TIMER, SPI_MODE 0x225d,
  slp-protect 0x3f0). The 84 differing words are history/status: the command record ring 0x4f8-0x768, last-command
  words (0x054/0x13c/0x388/0x3c0/0x3d4), software channels 0x800-0x8d4 (LK's leftovers), IRQ enable 0x420 (Linux driver).
  Android's record ring holds **writes to slave 4 register 0x24e (VCORE) from a hardware channel** (0x7e40024e / 0x6640024e,
  the SPM command table's 0x024e00xx); ours holds only polling reads (0x1b45/0x1449/0x144d), the same ones Android has.
  SPMI master: identical except SLV_7_4_EINT (0x024) = 4 (slave 4 interrupt pending; Android's driver clears it at probe).
  **The PMIF is set up like Android's; our SPM simply never sends a VCORE command.** PMIF ruled out.
- SPM vs Android **at 5.57 s** (`full-5.57-first.txt`, DVFS already running), timers skipped: 36 differ. Besides power
  domains and CPU power: SPM_PWRAP_CON 0x300 = 3 on Android at 5.57 s (0 when idle: a PMIC transaction in progress),
  DVS_DFS_LEVEL/DVFS_LEVEL/OPP moving on Android, SYS_TIMER_LATCH all zero on ours: **the SPM firmware has handled no event since boot.**
- The kp3 SIP trace started after DVFS was already running (post-fs-data); the kernel's early calls (lpm/spm/dvfsrc module init,
  first ~5 s) were never seen. **kp7:** trace them from the first instruction with a boot-time kprobe
  (`kprobe_event=p:wp210b/smc,__arm_smccc_smc,...` on the command line of a copy of boot_b booted with `fastboot boot`,
  nothing flashed); a Magisk post-fs-data hook saves the trace, dmesg and /proc/bootprof.
- **Boot trace 1 (2026-11-19, boot 7cf56765):** `fastboot boot` is refused ("unknown command"), so the traced copy was
  flashed to boot_b (backup `boot_b.img`, sha256 a9dd144f…, restored after). LK drops the first 20 characters of the
  boot-image command line: pad with a 40-character dummy word first. The kprobe ran; Android's init turns tracing off
  at 3.62 s. Window 1.375-3.616 s (`notes/firmware/android-boottrace1-sip.txt`, PSCI CPU_SUSPEND removed: 655k of them).
  VCOREFS_CONTROL calls at 1.621 s (init, the dvfsrc helper's probe): a1 2 GET_OPP_TYPE, 3 GET_FW_TYPE, 4/5 GET_VCORE_UV /
  GET_DRAM_FREQ per OPP, 7; **no DVFSRC_INIT (0) in the window**. Other SIP: 0xc2000518 (display), 0xc2000276 (UFS),
  0xb2000001/0xb2005704/5 and 0xbb00ffa7 (trusted OS), 0x8200026a (rng). Every CPU's first event is at 1.375-1.376 s
  and modules start loading at 0.97 s (bootprof): something before 1.375 s is missing (buffer reset or overflow of the
  PSCI flood; CPUs 5/6 start at 1.61/1.52, overwritten). dmesg starts at 4.86 s (a warning flood filled it).
  Next: same with `cpuidle.off=1` (no PSCI flood) and the ring-buffer stats saved (kp9 hook).
- **Boot trace 2 (boot c504336a, `cpuidle.off=1`):** complete (ring-buffer overrun 0 on every CPU, 1570 entries, first
  event 0.807 s, tracing off at 3.69 s by atrace.rc): `notes/firmware/android-boottrace2-sip.txt`. Secure calls in order:
  hwrng (0.81 s); **DVFSRC_INIT 0xc2000506 a1=0 a2=0 a3=0 at 1.165 s** (identical to ours); trusted OS 0xbb00ffa4/a5/a7
  (memory sharing); display 0xc2000514/518; the dvfsrc helper's queries at 1.725 s (a1 2, 3, 4×32, 5×36, 7); UFS. Nothing
  else, no DVFSRC_START before 3.69 s. **Android's kernel sends no extra secure call before or after INIT.** Remaining
  differences: when INIT runs (Android 1.16 s of kernel time, ours 65 s) and direct register writes by kernel drivers.
- **0248 (kwt, run 44466407051):** `wp210dram=2` = INIT from SweetPlatformExpert::start (as early as our kernel can),
  2 s watch of DVFSRC/SPM/PLL (`SWEET EARLY:` lines), no INIT at 65 s; the rest of wp210dram=1 unchanged.
  Args: args-dram.txt with `wp210dram=2` (same length).
- **0248 result (log 920c3063):** INIT from the platform expert at 18.7 s (counter time): flag0 0x80f00 before
  (bits 8-11 = DVS/DFS disabled, LK's state) → 0x2080000 after (ATF's INIT enables them, as on Android); 3 us after INIT:
  DEBUG0 0x20000, 0x5c8 1, LAST 7, and nothing else for 2 s or ever; SPMI_CON 0x83. **Timing of INIT ruled out.**
- Android (boot c504336a): SPM_PMIC_SPMI_CON 0x17 (slave 5) at 5.6 s, 0x13 (slave 4) later: **the SPM firmware itself
  rewrites SPMI_CON per PMIC** while it runs DVFS; ours stays at LK's 0x83 because our SPM never runs its DVFS code.
  DVFSRC record (13 MHz SYS timer, 0x504): Android's first two transitions at ≈3.9 s kernel time, 2.7 s after INIT and
  just after trace 2 ended (3.69 s). Next: trace past 3.69 s (`androidboot.fastboot.boottrace=enabled` keeps atrace.rc
  from turning tracing off).
- **Boot trace 3 (boot 6e2a1553, + `androidboot.fastboot.boottrace=enabled`):** complete to 19.1 s, no overrun
  (`notes/firmware/android-boottrace3-sip.txt`). DVFSRC_INIT 1.105 s, helper queries, then from the second-stage modprobe:
  0xc2000232 (3.69), 0xc2000528 a1 3 (3.695), audio 0xc2000517, 0xc2000202 (4.419), 0xc200051e ×8 (4.43-4.46),
  **45 MTK_SIP_MTK_LPM_CONTROL (0xc2000507) calls at 4.638-4.646 s** (`android-lpm-calls-before-start.txt`; decoded with
  lpm_legacy `lpm_module.h`: 0xDA000000 | user<<16 | uid; user 0 CPU_PM irq-remain list + VALIDATE_PWR_STATE_CTRL + CPC_COMMAND,
  1 SPM_DBG RES_USER_NAME/DOE_RESOURCE_CTRL/COND_BLOCK/RC_BBLPM, 2 SPM SET_PENDING_IRQ_INIT 0x12e, 3 CPU_PM_LP irq-remain),
  then **DVFSRC_START at 4.653 s**. Ours never sends any 0x507 call. Android's first DVFSRC record entry ≈ 3.8-4.2 s by the
  13 MHz SYS timer (uncertain mapping; consistent with right after START).
- **0249 (kwt, run 44475059088):** `wp210dram=3` = the wp210dram=1 sequence without the SPMI_CON write, plus the 45 LPM calls
  replayed (Android's order and arguments) right before START at 90 s; START watch logs LEVEL/LAST/DEBUG0/SPM pc/SPMI_CON/PLL.
- **0249 result (log e64e673e):** all 45 LPM calls returned a0 0; nothing moved: SPM pc 0x6b0, SPMI_CON 0x83, flag0 0x2080000,
  DVFSRC LEVEL 0 / LAST 7 / DEBUG0 0x20000 before and after the replay and for 2 s after START; PLL 0x76000002; 23.4 GB/s.
  **Every secure call Android makes up to START has now been replayed: the blocker is not a secure call.**
  Remaining: direct register writes by Android drivers (modprobe 3.6-4.8 s loads vendor_dlkm modules; clk_disable_unused at 4.68 s),
  or the order of the first DVFSRC step relative to them. Next: pin Android's first DVFSRC step to kernel time in one traced
  boot (lib.sh probe() now keeps the trace timestamp: `ts=` + SPM SYS_TIMER 0x504 maps the DVFSRC record's 13 MHz stamps).
- **Boot trace 4 (boot 3748cfe5, kit probe timestamps):** SPM SYS_TIMER (0x504) runs at 13.00 MHz; mapped to kernel time
  with the sp0 probe's timestamps (6.38/20.43/84.01 s). Android's **first two DVFSRC steps: 4.4109 and 4.4112 s** (record
  entries 0x11a7f0e4/0x11a800e3, the only two until 6.4 s) — **before** the LPM calls (4.503-4.510) and DVFSRC_START (4.517).
  Secure calls just before: 0xc2000202 (4.301), 0xc200051e ×8 (4.313-4.336), trusted OS 0xbb00ffa4/0xbb000f0b/0x33000000
  (4.328-4.373); nothing between 4.373 and 4.411. So DVFS starts on Android without any secure call: a driver's register write
  (DVFSRC request, EMI bandwidth, …) from a module loaded ~4.3-4.41 s by the second-stage modprobe. Next: trace module loads
  (`trace_event=module:module_load`) in the same boot.
- **Boot trace 5 (boot ebd99ec7, + module_load events + kprobe on mtk_dvfsrc_send_request):**
  `notes/firmware/android-boottrace5-modules-dvfsrc-req.txt`. First-stage modules before mtk_dvfsrc (1.231 s): clk_mt6895*,
  mtk_dcm/mt6895_dcm, pmic_wrap, spmi, regulators, mtk_vmm_spm, mtk_scpsys*, clk/pd checkers, **mtk_dramc (1.204)**.
  INIT 1.2314; DVFSRC requests (cmd: 0 BW, 2 VCORE, 3 DRAM, 4 HRT BW, 6 PEAK BW): 1.2346 (6/0/4 = 0), 1.283 VCORE 4,
  1.481-1.483 (VCORE 4/2/0, HRT 0xceafe), 3.465 DRAM 6 (init-381, second-stage init), 4.631 (6/0/4 0xceafe, modprobe), 7.65 …
  **First DVFSRC step this boot: 4.6586 s** (13.009 MHz map), between camera modules (mtk_aie 4.647, camera_dpe_isp70 4.655)
  and mtk_lpm (4.681) / mtk_dvfsrc_start (4.693). In boot 3748cfe5 it was 4.411 s; no fixed precursor yet.
  Next: sample DVFSRC registers at each request (struct offsets guessed: driver_data +0x78, regs +0x40/+0x48, checked by
  V_MODE 0x290 = 0x60400020) to see whether Android's DVFSRC also sits at DEBUG0 0x20000 from INIT until the first step.
- **Boot trace 6 (boot 7b4a776c):** the req probe's guessed offsets were wrong (driver_data +0x78 reads 0: GKI's struct
  device layout differs), and without trace_buf_size the default buffer overran (first-stage events lost). kp10.sh finds the
  real offsets on live Android (scan the device struct for a pointer whose struct holds the DVFSRC ioremap from the helper).
- **kp10/kp11 (live Android):** GKI struct device: kobject 0x60 (4 KABI words), driver_data at **+0x98**; mtk_dvfsrc's struct
  holds its own DVFSRC ioremap at **+0x40** (0x290 reads 0x60400020 through it; the helper maps the DVFSRC separately, at a
  different address each boot). Boot probe chain: `+0xREG(+0x40(+0x98(%x0)))` on mtk_dvfsrc_send_request.
- **Boot trace 7 (boot 0b43e338, DVFSRC read at every request; `android-boottrace7-dvfsrc-at-requests.txt`):**
  **Android's DVFSRC is in exactly our state from INIT (1.199 s) to at least 4.585 s**: BASIC 0x65ac02ab, DEBUG0 0x20000,
  LAST 7, 0x5c8 1, LEVEL 0 (SW_REQ 0x40/0x20/0 from VCORE requests, 0x6000 after init's DRAM request at 3.39 s).
  First step at **4.5952 s** (record, 13.006 MHz map), 10 ms after modprobe's BW/peak/HRT requests (4.585, the camera
  modules; in boot ebd99ec7: requests 4.631 → step 4.6586 after mtk_imgsys_v4l2/mtk_aie/camera_dpe_isp70 loaded),
  **before** the LPM calls (4.634) and START (4.646). By 7.47 s LAST 4-5, LEVEL 3, 0x5c8 8.
  So INIT leaves the same stuck request on both; on Android something in the camera/imgsys module loads releases it.
  Next: clk_prepare/clk_enable/regulator events + module loads in the same boot to see what those modules switch on.
- **Boot trace 8 (boot ec7cc2df, + clk_prepare/enable, regulator, module_load):** first step **4.73723 s**; window
  (`android-boottrace8-window-4.5-4.8.txt`): mtk_imgsys_v4l2 loads 4.7164 → its BW/peak/HRT requests 4.7212 (DVFSRC still
  stuck) → **step 4.7372** → mtk_aie loaded 4.7370 then enables vbuck3, imgpll, img/ipe clocks from 4.7379 (after the step).
  No clock enable or regulator enable in the 16 ms before the step: the trigger is something not traced (clock disable,
  runtime PM / power domain, or a co-processor). Delay request→step: 10-28 ms over three boots. Next: + rpm resume/suspend,
  clk disable/unprepare, regulator disable.
- **Boot trace 9 (boot 10d9f05c, + rpm resume/suspend, clk disable/unprepare, regulator disable):** first step ≈4.6610 s
  (map error ~1 ms: the request at 4.6623 still reads LAST 7), right as mtk_imgsys_v4l2 initialises: rpm_resume
  **15000000.imgsys_fw** 4.6594, its BW requests 4.6623 (`android-boottrace9-window-4.55-4.75.txt`). No clock or regulator
  change in between (mtk_ccu at 4.6355 powered CAM clocks on/off without effect). Delay after the imgsys requests over
  four boots: -1, 10, 16, 27 ms. Working idea: the IMG power-up raises resource requests (REQ_STA) that wake the SPM,
  which then serves the DVFSRC's pending request; our SPM never sees a resource change.
- **0250 (run 44487611532):** `wp210dram=4`: at 90 s, on the stuck DVFSRC, set SPM_SRC_REQ (0x818) software request bits
  8 SW_MAILBOX, 3 DVFS, 4 F26M, 5 INFRA, 1 APSRC, 10 VRF18 one at a time for 300 ms (requests only, register restored),
  stop at the first DVFSRC/SPM change; then START as before.
- **0250 result (log 9dac1a47) — RAM SPEED FIXED IN PRINCIPLE:** SPM_SRC_REQ was 0x6360204, REQ_STA_0 0. Bit 8 (SW_MAILBOX):
  nothing in 330 ms. **Bit 3 (REG_SPM_DVFS_REQ): within 11 ms the SPM firmware ran** (pc 0x6b0 → 0x2110, SPMI_CON 0x83 → 0x13,
  DVS_DFS 0x10080, DVFSRC LEVEL 0x10000 / LAST 2 / 0x5c8 0) and **the DDR PLL changed: 904 0x76000002 → 0x8f000002 →
  0x69800002 (shu0; fbksel 1) = 5486 Mbps** (shu1 0x52000002 = 2132). After clearing bit 3 the SPM parked again with the DRAM
  at 5486; START then left the DVFSRC with a new pending request (LAST 7, DEBUG0 0x20000), DRAM unchanged.
  **Read bandwidth: 1 big core 19.5 → 23.7 GB/s, 4 big cores 23.6 → 32.7 GB/s (+38%).** Stable to 150 s+.
  So Android's DVFS starts when something raises an SPM resource request (on Android: the ISP power-up at ~4.6 s).
- **0251 (run 44491297895):** the fix as a default (`wp210ddr=1`, runs only when wp210dram=0): at the platform expert's start
  DVFSRC_INIT, DVFSRC SW_REQ DRAM floor (`wp210ddrlvl`, default 8), SPM_SRC_REQ bit 3 until the PLL changes (≤500 ms), bit 3
  restored (`wp210ddrhold=1` keeps it), `SWEET DDR:` line with Mbps before/after; a bandwidth reading at 40 s.
- **0251 result (log 73ab5d3e, args-default.txt): works on a normal boot.** At the platform expert's start:
  `INIT a0 0, floor level 8, SPM DVFS request pulsed: DRAM 3068 -> 5486 Mbps (904 0x76000002 -> 0x69800002) after 22 ms;
  SPM pc 0x2118 then 0x6b0`. Bandwidth at 40 s: 1 big core 19.7, **4 big cores 32.9 GB/s** (was 23.6). Frame copy
  0.36-0.39 ms staged. CPUs 1999/3003/3003/2999/3095 MHz. Stable to the end of the log.
- **Default now: kernel 0251 + `args-default.txt`** (`wp210-boot-0251.img`). `wp210ddr=0` turns the DRAM switch off.
- Open: 6400 Mbps (level 8 gives the 5500 step; Android also tops out at 5500 under load); keeping DVFS dynamic (we hold
  5500 after one step, no scaling down at idle: costs some power); the 1-core figure moved little (19.7, latency-bound).
- **8 cores again with the DRAM fix (kernel 0251 + `args-8core-slow.txt`, logs first/second, 2026-11-19):** DRAM switch ran
  (5486 Mbps); bandwidth 1 big core 25.0/23.9 GB/s, 4 big 33.8/33.6. Frames, 30 steps: **944 and 952** (5-core 0251: **986**);
  rounds 2-3 612/620 (643). Losses are on the big animations ("home" 27 vs 33, 54-57 vs 60, cc_up 10-13 vs 15); first-frame
  times equal. A55s at 1999 MHz. **Still ~3.5% behind 5 cores: stay on 5 cores.** Faster RAM didn't change the 5-core frame
  count either (0249 slow RAM 984, 0251 986): this test is bounded by the animations / llvmpipe work split, not by DRAM.
- **Idle CPU check (0251 log, 2026-11-19):** the launchd/mediaserverd spin is gone since 0222 (`sweetdeny=BTAudioHALPlugin.driver`,
  `SWEET DENY`); neither appears in any `SWEET TOP` line. Idle total 14-17% (kernel_task 7-9%: our own sampling and log
  threads; backboardd 5-6%). Busy: backboardd 64-137% (the renderer), Spotlight up to 41%.
- **Stale list cleaned (2026-11-19):** the 'Next steps' section predates many fixes: the launchd/mediaserverd spin (0222),
  the 0x502 errors (2e46631), Control Centre's background (a55-step run) and compile stalls (llvmpipe disk shader cache) are done.
  Really open: idle power/heat with DRAM held at 5500; Wi-Fi (`sailfishwlan=0`), USB (`sweetusb=0`), battery (`sweetbattery=0`),
  buttons via the iOS key path (`sweetkeys=0`), audio, camera, cellular; 6400 Mbps.
- **Stock firmware V11 (20251201), part 1 of the split 7z uploaded (400 MB of ~3.68 GB):** the 7z stores a .tar.gz uncompressed,
  so part 1 alone extracts up to the start of super.img (7.47 GB, the rest of the parts). Extracted in the sandbox
  (/home/claude/fw): boot.img, dtbo.img, lk.img, preloader*, **spmfw.img** (18 KB, the SPM firmware), scp/sspm/mcupm/gpueb/
  dpm/ccu/apusys/gz images, scatter, ProjectConfig.mk/HardwareConfig.txt (copied to `notes/firmware/stock-v11/`).
  Hardware from ProjectConfig: Wi-Fi/BT CONSYS (MTK_WLAN_CHIP CONSYS_MT6893, BT MTK_CONSYS_MT6895), gauge version 30,
  smart PA Richtek RT5512, 2 mics / 1 speaker. Device tree: charger/gauge/TCPC **MT6375 at I2C 0x34** (mt6375-chg, -gauge,
  -tcpc, -adc, battery profiles t0-t4: OCV tables), power key on **mt6363-keys** (hw-pwrkey 8), USB `mt6895-ssusb`.
- **All 9 firmware parts (2026-11-19):** total 3,679,564,704 bytes = the 7z's size. Decoded in the sandbox (/home/claude/fw):
  super.img (Android sparse, 12 GB, LP metadata) → vendor_a (ext4, 1.86 GB), **vendor_dlkm_a** (ext4, 208 modules),
  odm_dlkm_a; vendor_boot.img v4 → lz4-legacy ramdisk (pure-Python decoder fw/lz4leg.py) → **198 first-stage modules**
  (mtk-pmic-keys, spmi-mtk-pmif, mt6375{,-battery,-charger,-adc,-auxadc}, tcpc_mt6375, mtu3, xhci-mtk-hcd, i2c-mt65xx, …)
  and vendor_boot.dtb; also vbmeta*, tee, vcp, userdata.img. These are the exact 5.10 driver binaries of this phone.
- **0252 (run 44501037198):** `wp210pmic=1`: MT6363 (SPMI sid 4) reads through PMIF SWINF channel 2 (ACC 0x880, RDATA 0x894,
  VLD_CLR 0x8a4, STA 0x8a8; command (3<<30)|sid<<24|addr, as Android and as LK left it: 0xc400001e). At 25 s: 0x08/0x09
  (identity) and TOPSTATUS 0x1e (mtk-pmic-keys: power key bit 0, active low), then TOPSTATUS every 50 ms for 60 s.
- **0252 result (log 84fe81f3): PMIC link works.** MT6363 identity 0x09/0x08 = **0x63/0x40**, TOPSTATUS 0x1e idles at
  **0x1e**; five power-key presses seen: **bit 1 drops to 0 while pressed** (0x1e → 0x1c, ~200 ms each). (The probe's
  "bit 0" label was wrong; mtk-pmic-keys' deb_mask 0x1 is a bit number.) Device tree mt6363-keys: power (116) and home
  (115 = volume up) in TOPSTATUS.
- **0253 (run 44810001089):** keys thread reads TOPSTATUS every 20 ms (PMIF channel 2, under sweet_pmic_lock): **power key → Power**;
  new default layout `wp210keymap=1`: red side key (GPIO 108) → Home, volume down (GPIO 107) → volume down; every other
  TOPSTATUS change logged to find volume up. `wp210keymap=0` = old layout (volume down = Home, side key = Power).
- **0253 result (log 876fb952, video 22:42):** power key works: press → iOS locks (lock screen "Press home to open"),
  red side key = Home works, volume down sends key 2. TOPSTATUS bits (active low unless noted): **bit 1 power, bit 3
  volume up** (0x1a ↔ 0x12, logged only in 0253), **bit 2 charger present (1 = USB power in)**; boot value 0x1a (no cable).
  **The screen does not go dark on lock:** CoreBrightness fades the backlight, but AppleARMBacklight's DCS 0x51 path is the
  Qualcomm one (sweet_fbcon_dcs: fbcon_dsi NULL on the WP210 → "FAILED (no DSI command done)", nothing written).
- **0254 (run 44814073202):** volume up mapped (bit 3 → KEY_VOLUP); one read-only dump of the MediaTek DSI registers +0x000-0x2fc at 30 s
  (`SWEET DSI:`), to see LK's command queue before sending DCS 0x51 (brightness) to the NT37705 from the DSI CMDQ.
- **0254 result (log 990f0c8f):** volume up/down reach iOS (HID 0xe9/0xea; SpringBoard builds the volume HUD layers).
  DSI dump (MediaTek, base from mtk,dsi-start): START 1, INTSTA 0x16, MODE_CTRL 0 (command mode), TXRX 0x1023c,
  PSCTRL 0x2c050438, CMDQ_CON (0x60) 0x8001; 0x200-0x2fc all 0 (on the MT6895 the command queue is at **0xd00**,
  mtk_dsi.c mt6895_dsi_driver_data reg_cmdq0_ofs; 0x200 is the video-mode VM_CMD block).
- **Backlight command from the stock panel driver** (vendor_boot panel-nt37705-fhdp2412-dsi-cmd-oled-dphy.ko,
  lcm_setbacklight_cmdq, disassembled): DCS **0x51 + 2 bytes big-endian, clamped to 0xdee** (0xfff = HBM path), 3-byte write.
  Frame entry in the queue: 0x002c3909 (mtk_dsi.c), size 1.
- **0255 (run 44817714554):** AppleARMBacklight → sweet_fbcon_mtk_bl(level·0xdee/255): under the kick lock with the DSI idle,
  CMDQ0 = 0x00033 90a (len 3, DCS long write, LONG|HSTX), CMDQ1 = 0x51 hi lo, CMDQ_CON size 2, START 0→1, wait INTSTA bit 1,
  then CMDQ0/1 and CMDQ_CON restored as found.
- **0255 result (log 81c5ff18, video 23:29): brightness works.** Every DCS 0x51 completes ("panel level … (nt37705) set");
  Control Centre slider sends 244 → 70 in steps; power key → fade to **panel level 0: the screen goes black** (video), wake by
  power or Home → level 23 then the fade back up; lock screen shows. No FAILED, no display glitch.
  **Default now: kernel 0255 + args-default.txt** (`wp210-boot-0255.img`): RAM fix, 4 keys, brightness, screen off on lock.

## Panel copy: which LK buffer the panel scans (0256, 2026-11-21)

- **0256 (log 9edec87a):** `SWEET SCAN:` lines at 30 s and 100 s. LK buffers at 0xfe1af000, stride 0xa18000, 3 buffers. OVL0 layer 1 = 0xfebc7000 and OVL1 layer 1 = 0xfebc7870 (right half), both **buffer 1**, the same at both times; RDMA0/1 address 0. Panel copy (writing all 3 buffers) 3.9–5.0 ms, 4.7 ms at 150 s.
- **0256 + `wp210fbbuf=1` (args-fbbuf1.txt = default minus ` sweetgpu=0`, 599 chars; log 86ca0bde):** picture normal. Panel copy **3.8–3.9 ms** (was 4.7). Frames, 30 steps: **985** (default 986): no change. AppleCLCD still writes buffer 0 (its own `fPanel`) and the mirror writes buffer 1, so this is 2 writes instead of 3; writing buffer 1 only would be 1.
- **Conclusion:** the panel copy runs beside the frame work, not in its path (5 cores). Cutting it saves CPU time and memory traffic, but it does not change frame counts.

## Frame work, step 1: GL-thread waits in llvmpipe (2026-11-21)

- **Where frames go (0256b log):** inside animations ~70% of swap gaps are under 20 ms, ~20% 20-37 ms, ~6% 37-54 ms: the slow frames are the 2- and 3-vsync ones. backboardd uses only 1-1.4 cores (`SWEET TOP` 83-139%) while 5 rasterizer threads exist. Kernel symbols of 0256 (new `xnu.yml` input `symbols_from_run`, slide 0): of the backboardd kernel samples, `ml_set_interrupts_enabled_with_debug` from `Call_continuation` (wake-ups), psynch condition variables, `hw_lock_lock_contended`.
- **Cause found in Mesa:** `llvmpipe_set_sampler_views` calls `llvmpipe_flush_resource(..., "sampler_view")`, which does a full `llvmpipe_finish` whenever the texture is written by a queued scene. Core Animation samples its offscreen passes right after drawing them, so the GL thread stops until the queue is empty, and the 5 rasterizer threads then idle while the next scene is binned. The rasterizer runs scenes strictly in order (one queue, two barriers per scene), so the wait is not needed for a fragment-shader read.
- **Shim 8d9994d (`llvmpipe-test`, run 44832310843):** `tools/sweetgl/lp-sweet.py` patches Mesa: no wait for fragment-shader sampler binds (flush the scene being built if it writes the texture; another context's write or a vertex-shader sampler keeps the stock finish; `SGLLPWAIT=1` = stock). Plus a profile every 10 s: `sweetgl: lp N scenes …`, `lp sizes`, `lp commands`, `lp var fs …`, `lp flushes by reason`, `lp GL-thread waits` (with the skipped/flushed counts).
  - dylib 51,325,392 bytes, SHA-256 `fb2da8c1…`, payload `677c56c5…`, ad-hoc signed, contains `sweetgl-run44832310843`. Install: `notes/scripts/install-sweetgl-llvmpipe-8d9994d.sh` (OLD = c5543ad payload `4e829218…`).
  - Symbols of the unstripped dylib come from the same workflow with `hash_from_run=<run>` (no artifact download needed here).
  - New build = new shader-cache directory: the first boot compiles again; compare the second boot with 985 frames (0256b).
- **8d9994d first boot (log d46289a6, video 01:05):** backboardd crashed 6 times (SIGSEGV, black screen with spinner, then back): pc `rasterize_scene+0x500` (shim base found from `impl_thrd_routine`). Cause: the profile read `task->state` for commands before a bin's own SET_STATE; it still points into an earlier, freed scene. Home screen drew correctly between crashes. First profile window: 62 scenes, 7.2 ms each, busy 63% of 5 threads; one shader (fs 165, textured, blended) took 871 of 1419 ms.
- **f920953 (run 44834332488):** commands attributed only after the bin's own SET_STATE. dylib SHA-256 `6a239659…`, payload `22dd0b93…`; `notes/scripts/install-sweetgl-llvmpipe-f920953.sh` (OLD = 8d9994d payload `677c56c5…`).
- **f920953 second boot (log d5da8261, video 09:15):** no backboardd crash; Spotlight, Control Centre, Phone keypad and home screen draw normally. Frames 944 (rounds 1 and 3 match 0256b step by step; round 2 lost 25 on one home step). No-wait sampler binds work (`skipped` ~300, `flushed` ~1600 per 10 s) but frames did not move, because the profile shows the real wait: **`barrier` ~1100 llvmpipe_finish per 10 s, ~3 s of GL-thread waiting** in busy windows. That is eagl.c's `_mesa_TextureBarrierNV` before every framebuffer-fetch draw (`fbfetch_bind`, `feedback_barrier`). Busy windows: ~2200 scenes per 10 s, 1.5 ms each, rasterizers 81% busy within a scene but active only ~3.4 s of 10; ~14 s of rasterizer CPU per 10 s.
- **d2df86b (run 44879587452):** `llvmpipe_texture_barrier` flushes without waiting (scenes are rasterized in order). dylib 51,325,456 bytes, SHA-256 `4153489b…`, payload `0a26306e…`; `notes/scripts/install-sweetgl-llvmpipe-d2df86b.sh` (OLD = f920953 payload `22dd0b93…`).
- **d2df86b second boot (log 195bc13d, video 09:37):** no crashes, Control Centre / Spotlight / keypad / home screen correct. GL-thread waits are **gone** (`texture barriers without wait` ~1050 per 10 s, no `llvmpipe_finish` left) but frames **923** (944 f920953, 985 0256b, all within noise of each other). So the waits were not the limit.
- **What limits frames now:** in a busy 10 s window, 2164 scenes of 1.5 ms each = 3.3 s of rasterizer wall time for ~150 frames, **~22 ms of rasterization per animation frame**, longer than the 16.7 ms frame. Scenes run one at a time on all 5 threads (81% busy inside a scene; barrier wait 2.7 s thread time = ~0.25 ms wall per scene). The render-server thread itself barely runs (52 profiler samples vs ~7700 per rasterizer thread). About half the scenes come from the framebuffer-fetch draws (eagl.c `fbfetch_bind`: glFlush + barrier per draw → `do_flush` ~1150 and `sampler_view (no wait)` ~500 per 10 s).
- **Next options:** (a) framebuffer-fetch draws stay in the same scene (each pixel reads only itself; llvmpipe renders straight into the texture and runs a bin's commands in order) → about half the scenes and their sync overhead; (b) a NEON fast path for plain textured quads (llvmpipe's linear rasterizer is x86-only); (c) less pixel work per frame.
- **21673cf (run 44881563352), option (a):** framebuffer-fetch draws stay in the scene being built. eagl.c skips glFlush + barrier and sets `sweet_lp_fbfetch_draw` around the draw; Mesa skips the sampler-bind flush for it; `lp_setup_whole_tile` keeps the bin's earlier commands (no opaque reset) while a bound fragment sampler reads a framebuffer texture. `SGLFBSAME=0` = d2df86b behaviour. Log line `sweetgl: framebuffer fetch in the same scene: on`; counts in `lp GL-thread waits` (`fbfetch binds in the same scene`, `opaque-tile resets kept`). dylib SHA-256 `aa3e2586…`, payload `a71e0795…`; `notes/scripts/install-sweetgl-llvmpipe-21673cf.sh` (OLD = d2df86b payload `0a26306e…`).
- **21673cf second boot (log ce56646e, video 10:27):** no crashes; home, Spotlight, Control Centre (also opened by hand over Safari), keypad, Safari favourites and lock screen draw correctly. **Frames 1004** (best so far: 985 0256b, 923 d2df86b); round 2 home after Spotlight no longer drops (56 vs 30), cc_up 20/18. Scenes in a busy window 2164 → ~1300 (2.7 ms each), `fbfetch binds in the same scene` ~900-1000 per 10 s, `opaque-tile resets kept` 3000-5000. Remaining scene splits: `lp_setup_bind_framebuffer` ~600 and `sampler_view (no wait)` ~300-580 per 10 s (CA's offscreen passes). Rasterizer CPU per busy window rose to 15-20 s (more frames drawn).

## Frame work, step 2: a fast path for Core Animation's simple draws (2026-11-21)

- **Stock linear path does not apply:** llvmpipe's 8-bit linear rasterizer (x86-only, `DETECT_ARCH_SSE`) only takes shaders that are a texture lookup times constants (`llvmpipe_fs_analyse_nir` → `LP_FS_KIND_LLVM_LINEAR`); no vertex colour, no texcoord maths. On 21673cf all 199 profiled variants were `kind 0` (GENERAL), so porting it with SSE→NEON would change nothing for CA. CA's draws multiply by a per-vertex colour (tint, atint, mask …). Formats seen: `fmt 105` = B8G8R8A8_UNORM, `fmt 84` = R8G8B8A8_UNORM.
- **Plan:** our own rasterizer-side fast path for eagl.c's FPK kinds (fastpath.c already has their per-pixel maths, verified against softpipe), executed in llvmpipe's tile threads (ordering and pipelining kept), with fallback to the JIT path. First: measure which kinds cost the rasterizer time.
- **12dbfe9 (run 44885598252):** profile names each variant by CA draw kind (`lp var fs N.M copy: …; draws D, fast-path Q`); eagl.c sets `sweet_lp_draw_kind`, `llvmpipe_draw_vbo` stores it on the fragment shader. dylib SHA-256 `a5dc5a19…`, payload `b6f02338…`; `notes/scripts/install-sweetgl-llvmpipe-12dbfe9.sh` (OLD = 21673cf payload `a71e0795…`).
- **12dbfe9 result (log 7b6ed54e):** 991 frames. Rasterizer time by CA draw kind over the run (top 14 variants per window ≈ 79% of the 96 s busy): copy premul BGRA 18.8%, copyn (noise) BGRA 14.3%, fill 5.9%, copy premul RGBA 5.8%, tint 5.5%, opaque 5.0%, lumc 4.6%, blur 4.1%, copy replace RGBA 3.1%, copyn RGBA 2.7%, atintdk 2.2%, copydkn 1.9%, cm3/cm4 1.4% each, mask 0.8%. eagl.c's fast-path checks accept ~98% of copy draws.
- **f54d0f3 (run 44887558178): the rasterizer fast path, first kinds.** Fill, copy and opaque copy, replace or premultiplied over. eagl.c `fast_draw` (mode 0) leaves the rectangles in `sweet_lpf_pending` (`tools/sweetgl/sweet_lpfast.h`); `llvmpipe_draw_vbo` → `sweet_lp_fast_draw` (lp_setup.c, `tools/sweetgl/lp-fast.py`) takes the draw when every rectangle is a fill or an exact 1:1 texel copy (scale 1 within 1e-4, texel centre within 1/512 of the pixel centre, rows ±1, inside the texture, clamp not biting) and bins one `LP_RAST_OP_SWEET_FAST` (0x2a) per covered tile; `lp_rast_sweet_fast` draws it in the tile thread with NEON (vqtbl1q channel order, exactly rounded /255 over). Not taken → drawn as before. `SGLLPFAST=0` off. Counts: `sweetgl: lp fast: … draws, … rects, … kpx; not taken: …`; profile command `fast`. dylib SHA-256 `4801d76c…`, payload `1b12bbd4…`; `notes/scripts/install-sweetgl-llvmpipe-f54d0f3.sh` (OLD = 12dbfe9 payload `b6f02338…`).
- **f54d0f3 result (log 62136b1e, video 11:33):** **1036 frames** (best so far; 1004 21673cf, 991 12dbfe9). Picture identical to before (home screen side by side, Control Centre, keypad, Spotlight). The fast path took 500-1800 draws and up to ~210 M pixels per 10 s, in ~20-40 ms of `fast` command time; fills dropped out of the profile (5.6 s → ~0). But the big copies were not taken: `not taken` per busy window `src` 200-470 (display-target / IOSurface textures, `lpr->dt`) and `scale` 300-550; copy premul BGRA still 17.9 s of rasterizer time over the run.
- **a51a1c6 (run 44890391576):** source texels from the bound view's JIT texture (`setup->fs.current.jit_resources.textures[i]`, maps display targets), and `sweetgl: lp fast no (...)` lines for the first 40 draws not taken (then 1 in 500) with texture size, rectangle and scale. dylib SHA-256 `9c6ee28c…`, payload `72a7c740…`; `notes/scripts/install-sweetgl-llvmpipe-a51a1c6.sh` (OLD = f54d0f3 payload `1b12bbd4…`).
- **a51a1c6 result (log 559d8d8c, video 11:56):** 1008 frames (1036 f54d0f3: run-to-run spread is about ±20); picture correct. `src` refusals mostly gone (IOSurface sources now taken: 2100-2300 draws per busy 10 s); one source format 318 left. The remaining refusals are genuinely scaled copies: e.g. 1326x1160 drawn at 1.326x, 1271x1823 at 1.209x, 1326x1326 at 1.457x, 650x683 at 0.78x, a 2x5 texture stretched to 750 px (scale 0.0027); copy premul BGRA still 18.3 s over the run.
- **fc34580 (run 44892240324): scaled copies.** Copies that are not 1:1 get per-column / per-row texel pairs and 1/128 weights at binning (`sweet_lpf_axis`: GL texel centres, clamp to edge, the job's clamp rectangle), stored in scene memory; the tile thread resamples each row with NEON into a 64-pixel buffer and runs the 1:1 row. Only normalized 2D textures, clamp-to-edge, no LOD bias / min LOD, level 0 (mipmapped minification refused), at least 2x2. Host test vs exact GL bilinear / nearest over 10 M samples: max error 2/255. dylib SHA-256 `9704e8bf…`, payload `4240099e…`; `notes/scripts/install-sweetgl-llvmpipe-fc34580.sh` (OLD = a51a1c6 payload `72a7c740…`).
- **fc34580 result (log cef212b7, video 12:21): 1140 frames** (best; +10% on f54d0f3's 1036, +16% on the 985 baseline). Every step at or above earlier runs (swipe_right 76/76/80, home 61-66, cc_up 24-25). Picture correct: home screen side by side with f54d0f3, App Library, Spotlight, Control Centre, keypad, and apps opened by hand (Messages, Mail, Calendar, Notes, Reminders). Fast path per busy 10 s: 2900-5200 draws, 570-1070 of them scaled, 0.3-0.9 G pixels; the only refusals left are source format 318 (L8A8_UNORM). Copies left the profile's top list; now leading: copyn (noise dither) BGRA/RGBA, tint, opaque RGBA, lumc, atintdk, blur, cm4. Photos (MobileSlideShow) aborted twice with the same signature as the long-standing assetsd aborts (sig 6), not a graphics fault.
- **9ee4913 (run 44894873357): copies with CA's noise dither (copyn).** The copy (1:1 or scaled), then rgb += (noise.rgb - .5) * nscale * a, clamped to [0, a], before blending; noise nearest + repeat at the window pixel. eagl.c `lpf_offer` passes the noise texture, `nscale` and the window→noise mapping (same formula as fast_draw mode 1); lp_setup.c finds the bound noise view and precomputes noise columns/rows into scene memory; the tile thread gathers 4 noise texels, reorders them to destination order (`nperm`) and dithers in float with NEON. dylib SHA-256 `12eb5f9f…`, payload `fe66c015…`; `notes/scripts/install-sweetgl-llvmpipe-9ee4913.sh` (OLD = fc34580 payload `4240099e…`).
- **9ee4913 result (log c1933e4a, video 14:59):** 1134 frames (1140 fc34580: same); picture correct. The 8-bit copyn draws are taken, but the big ones were refused: their source is format 56 = **R16G16B16A16_FLOAT** (blurred backgrounds); copyn BGRA still 12 s. Other refusal: 318 = L8A8_UNORM (few).
- **3711804 (run 44906824561): half-float sources** (copy, opaque, copyn; R16G16B16A16/X16_FLOAT): filtered (1:1, bilinear or nearest) in float with NEON `vcvt_f32_f16`, clamped, dithered in float like the shader, quantized to RGBA8, then the 8-bit row (order, blend). Host test vs float reference: no difference over 1/255. dylib SHA-256 `a9b46d8a…`, payload `9e15d745…`; `notes/scripts/install-sweetgl-llvmpipe-3711804.sh` (OLD = 9ee4913 payload `fe66c015…`).
- **3711804 result (log 1635e93d, video 15:26):** 1136 frames (same as 1134/1140); picture correct incl. Control Centre opened by hand. The half-float draws are taken; the big copyn draws are now refused as `turned`: **a 256x1 half-float ramp drawn rotated (texture x along window y) over the whole screen** — CA's background gradient, with the dither. copyn BGRA still ~18 s.
- **3c8136f (run 44909101528):** turned textures one texel high taken (`swap1`): per destination row one colour (texel pair along the ramp from window y, at binning), then per pixel dither + quantize; the float row (half-float and ramps) now clamps / dithers / quantizes with NEON per pixel. wrap_t ignored for 1-high ramps. Host test (scalar) vs float reference incl. ramp: no difference over 1/255. dylib SHA-256 `37bf22a1…`, payload `3d704a69…`; `notes/scripts/install-sweetgl-llvmpipe-3c8136f.sh` (OLD = 3711804 payload `9e15d745…`).
- **3c8136f result (log dd5a9982, video 15:50): 1151 frames** (best; 1136 3711804). Most steps up (swipe_right 81/85/84, home after dock 69/72/72, cc_up 25/30/31, spotlight 24/34/36); one outlier r2 s5 home 18 (63 before; the step after Spotlight varies run to run) — without it ~1196. Home screen gradient identical to fc34580's side by side; Control Centre, Spotlight, keypad correct. copyn left the profile's top list; rasterizer busy over the run 109 s → 73 s. Fast path per busy 10 s: ~4000 draws, ~1100 scaled, 0.6 G pixels; only L8A8 sources refused. Now leading: tint BGRA 10.1 s, opaque RGBA 7.4 s (not offered by eagl.c: check why), lumc 6.4 s, blur 4.4 s, atintdk 4.2 s, copydkn 3.2 s, cm4 2.9 s, mask 2.3 s.
- **d90336c (run 44911212716): tinted copies.** TINT (colour × texel), ATINT (colour × texel.a: source alpha into every byte by the lookup table) and TINTN (TINT then the dither). 8-bit row: × colour after the channel order (exactly rounded /255), then dither / blend; float row (half-float, ramps): × colour in float before the dither, and the 8-bit row afterwards only orders (`perm2`/`orm2`, `post`), so nothing is applied twice. Host test vs exact rounding: no mismatch. dylib SHA-256 `fb857d71…`, payload `fa8a21b0…`; `notes/scripts/install-sweetgl-llvmpipe-d90336c.sh` (OLD = 3c8136f payload `3d704a69…`).
- **d90336c result (log 7eeacc83, video 16:16): 1231 frames** (best; +7% on 1151, +25% on the 985 baseline). swipe_right 85/86/84, home after Spotlight 70/67/65, home after dock 76/77/76, tap_dock1 6/20/21; Spotlight steps lower this run (14/19/31). Home screen labels, icons, status bar, widgets, App Library, keypad, Control Centre correct. Rasterizer busy over the run 66.9 s (73.4 s). Tint left the top list. New refusal: ATINT from **A8_UNORM** sources (format 315, ~1100-1400 per busy 10 s: glyph / symbol masks). Now leading: opaque RGBA 7.9 s (not offered by eagl.c), blur 7.2 s, lumc 6.0 s, atintdk 4.9 s, copydkn 3.5 s, cm4 3.0 s, mask 2.4 s, atint 1.6 s (the A8 ones).

### Frame work, step 3: the rest of the draw kinds (llvmpipe 8b4cdd0, run 44916079709)

- Why opaque RGBA copies (~7.9 s) were never offered: they blend `atop` (s*da + d*(1-sa)), and the offer only took none/premul. All six blend modes (premul, straight, mixed, atop, dst-out, add) are now in the 8-bit row, NEON and scalar.
- A8 sources (format 315, glyphs and masks under ATINT/ALPHA) expand to (0,0,0,a), 1:1 and bilinear.
- New float row for kinds that read the framebuffer: LUMC (luminance curve), CM4/CM3 (colour matrix), ATINTDK/COPYDKN (darken-over, COPYDKN with noise), BLUR (up to 16 taps, per-tap tables in scene memory, optional divide by alpha). The 8-bit row then orders and blends.
- Host test: blends 1-6 within 1 of the reference, colour matrix / curve / darken exact.
- Payload b1c71eb5..., dylib 929f18aa... (51359808 bytes). Install: `notes/scripts/install-sweetgl-llvmpipe-8b4cdd0.sh` (OLD = d90336c payload fa8a21b0...).
- **8b4cdd0 second boot (log 56d43f75, video 17:11): 1400 frames** (d90336c 1231, +14%; baseline 985, +42%). Every step at or above d90336c except two small ones (r1 tap_dock1 5 vs 6, r3 swipe_left 16 vs 21); spotlight_down 42/43 vs 19/31, cc_up 37/37 vs 31/26. Slow frames 9 (d90336c 10). Picture correct: home, Spotlight blur, Control Centre blur, keypad.
- Rasterizer time in the profile, whole run: 15.7 s against 42.3 s for d90336c. Gone from the top list: opaque/84 (7.9 s), lumc (6.0), atintdk (4.9), copydkn (3.5), cm4 (3.0), cm3 (1.7), atint (1.6). Blur all on the fast path (2.1 s against 7.2). Only refusals left: source format 318 (L8A8), ~45 logged.
- Now leading: mask/105 4.5 s, unnamed variants/84 2.5 s, blur 2.1 s, masksup/105 1.5 s, mask/84 1.0 s, mixbd 0.9 s.

### Frame work, step 4: masks, shapes, backdrop mix (llvmpipe 710f034, run 44918520958)

- MASK (colour * texture * texture1.a), MASKSUP (texture1 = CA's supercircle), SUPER / CIRCLE (colour * shape) and MIXBD (mix(texture1, framebuffer, texture.a)) on the fast path, float row. texture1 through its own pair tables (RGBA8, A8, half-float; clamp to edge, not turned). Shapes: per-column / per-row terms in scene memory, fwidth as llvmpipe's (right - left in the pixel's quad row, bottom - top in its quad column).
- Unnamed shaders: profile variants now print the GL program (`p<N>`); match with the `fast link prog N fs M kind 0` lines, which carry the shader body. From the 8b4cdd0 log, kind-0 programs include: 35 mask+rect+noise, 39 opaque mask, 43 clamped masksup+noise, 51 sgl_vcm, 53 sgl_nop, 55 vblur+noise, 59 colorMatrix4x4Bias(fb), 65/67/91/95 plus-lighter style S+D composites, 81 opaque tint, 87 premultiplied colour fill, 89 colour matrix on a texture, 93 vibrantDark(texture, fb), 97 colour * fb, 99 supercircle untinted.
- Host test: mask, mixbd, super, circle within 1 of the reference. Payload 161fd986..., dylib ca804dbf... (51359952 bytes); `notes/scripts/install-sweetgl-llvmpipe-710f034.sh` (OLD = 8b4cdd0 payload b1c71eb5...).
- **710f034 second boot (log 84b6c30b, video 17:36): 1368 frames** (8b4cdd0 1400; same within noise, one r1 home step 44 vs 76). Picture correct (icons, keypad, Control Centre, Spotlight). Profile total 15.9 s (15.7). Circles left the list; nothing else moved, because the new kinds are mostly not reaching the fast path:
  - **mask p19** (4.4 s + 1.0 s): ~1/3 of draws are rotated/meshed (eagl "not 0x20", triangles that do not pair), and most of the rest have an **L8A8 (format 318) mask texture**: `mask format ... 318` refusals, 400-1500 per 10 s.
  - **masksup p67** (1.5 + 0.6 s) and **mixbd p17** (0.9 s): 0 of their draws qualify in eagl: 18 / 8 triangles that do not pair into rectangles (mixbd: four corner triangles plus degenerate ones).
  - Unnamed, now by program: p83 `color * d0` (fb, 1.2 s), p63 `colorMatrix4x4Bias(d0)` (0.95 s), p53 `sgl_vcm(texture)` (0.9 s), p39 `color * vec4(t0.rgb,1) * s1.a` atop (0.6 s), p77 `color * vec4(t0.rgb,1)` (0.46 s), p71 supercircle + plus-lighter composite (0.2 s).

### Frame work, step 5: L8A8, five more kinds, mesh dumps (llvmpipe 78d67c3, run 44920851389)

- L8A8 (format 318) pictures and masks expand to (L, L, L, A): 1:1 and bilinear for texture0, float taps for texture1.
- New eagl kinds, offered only to llvmpipe (`FAST_LP_ONLY`, refused when SGLFAST runs fp_run): CFB `color * d0`, CMB `colorMatrix4x4Bias(d0)` (unpremultiply, color_matrix[0..3] + [4], premultiply; helper checked in the whole source), VCM `sgl_vcm(s0)` (helper checked after the fbfetch rewrite), OMASK `color * vec4(t0.rgb,1) * s1.a`, OTINT `color * vec4(t0.rgb,1)`. color_matrix[5] read as five vec4 uniforms.
- Unpaired-triangle draws dump positions and the texcoords their kind uses (`fast mesh prog P kind K xy|tc0|tc1`), a few per kind (masksup 6, mixbd 6, mask 4, super 4, omask 4).
- Host test: L8A8 rows exact; cfb, cmb, vcm, omask within 1. Payload c1730cd5..., dylib 4a36e75f... (51360128 bytes); `notes/scripts/install-sweetgl-llvmpipe-78d67c3.sh` (OLD = 710f034 payload 161fd986...).
- **78d67c3 second boot (log 91a5bafd, video 18:03): 1371 frames** (710f034 1368, 8b4cdd0 1400). Picture correct (home, Control Centre opening, App Library, Spotlight, keypad). Rasterizer profile total **11.8 s** (15.9 / 15.7 / 42.3 for 710f034 / 8b4cdd0 / d90336c): cfb, cmb, vcm left the list; omask 0.6 s and otint 0.4 s are on the fast path (all draws). Only refusals left in llvmpipe: masks drawn much smaller with mipmaps (L8A8 256x256 at 1/13), ~1100 per 10 s.
- **Frames have not moved for three builds while rasterizer time fell 15.7 → 11.8 s.** Scenes take 1.2-2.0 s of wall time per busy 10 s; backboardd 40-100% CPU, all cores 3 GHz. Swap gaps in busy windows: many under 20 ms, many 20-37 ms (two vsyncs). So the rasterizer is no longer the limit; next is a per-frame timeline (CA render thread work, flush, swap / TE wait, presenter and panel copies).
- Mesh dumps: masksup p69 is a 9-piece mesh (4 corner quads, 4 edge trapezoids, centre square) over the icon's bounding box with texcoord1 not affine across pieces (corner pieces map 0..-1 over ~58 px, centre +-0.7587 over 278 px). Only the centre is a rectangle. mask p13 meshes: rotated nine-slices (clock hands etc.). mixbd p27: four corner triangles.

### Frame work, step 6: triangles and the frame timeline (llvmpipe a3ba805, run 44923656991)

- **Triangles in llvmpipe's rasterizer (lp-fast.py TRI):** eagl offers a draw as triangles (`fast_tris`, up to 32) when its triangles do not pair into rectangles, a rectangle is rotated/sheared, or the list is not a multiple of 6; llvmpipe also turns rectangle jobs refused for mipmaps or turned textures into two triangles each (`sweet_lp_rects_as_tris`). Per triangle: box (clipped to scissor / fb / the rectangle's coverage), three edges in 1/256 pixel (inside >= 0, ties kept on edges going down or right-when-flat: one owner per shared edge), planes for u, v, u2, v2 at pixel centres, per texture the mip level(s) llvmpipe would pick (rho = max of |du/dx|W, |du/dy|W, |dv/dx|H, |dv/dy|H; nearest mip round(log2 rho), linear mip llvmpipe's brilinear factor 2). Rasterizer: one span a row (convex), per pixel float sampling (clamp to edge, linear / nearest, two levels mixed), the kind's maths (fill, copy, opaque, alpha, tint, atint, otint, mask, omask, masksup, super, circle, mixbd, cfb), shapes with fwidth from the pixel's quad (terms computed per row when a coordinate does not change along x), then the 8-bit row orders and blends.
- Host tests: the 18-triangle masksup mesh from the log covers its 306x306 box with no gaps or overlaps; a rotated quad and an 8-triangle fan cover their exact area once; SUPER as triangles matches the rectangle path; rotated/scaled TINT matches a GL bilinear reference.
- **Per-frame timeline (eagl.c `frame_timeline`, SGLTIMELINE=0 off):** a frame = one glFlush end to the next. Every 10 s `sweetgl: frames T: N under 100 ms (<18 a <20 b <34 c <37 d <50 e <100 f), M longer; avg ms wall/cpu/draws/finish/off: fast (<20) ...; slow (20-100) ...`, plus `sweetgl: tl T: wall/cpu/draws/finish` per frame in 0.1 ms, 8 a line, at most 500 lines. off = wall - thread CPU - finish (off-CPU outside the finish: vsync, swap, locks).
- Payload 9e3a37d5..., dylib 05d11475... (51377392 bytes); `notes/scripts/install-sweetgl-llvmpipe-a3ba805.sh` (OLD = 78d67c3 payload c1730cd5...). `lp fast:` report now adds `as triangles N draws (M of them mipmapped / turned rectangles), K triangles`.
- **a3ba805 second boot (log 99a39b42, video 22:31): 1426 frames**, the best yet (78d67c3 1371, 8b4cdd0 1400). Picture correct: icons and their corners, clock hands, widgets, Control Centre, Spotlight, App Library, keypad. `lp fast:` 650-2260 draws as triangles per 10 s (about half of them mipmapped / turned rectangles), no refusals left.
- **Correction:** the "rasterizer time" I quoted for 8b4cdd0..78d67c3 (42 → 15.7 → 11.8 s) was the `lp var` profile, which counts only llvmpipe's JIT shading and not the fast-path commands. The real totals (`lp commands` fast + JIT, `lp N scenes ... busy`):

  | build | JIT var | fast cmds | threads busy | frames |
  |---|---|---|---|---|
  | d90336c | 42.3 s | 16.2 s | 66.9 s | 1231 |
  | 8b4cdd0 | 15.7 s | 41.5 s | 57.5 s | 1400 |
  | 710f034 | 15.9 s | 42.5 s | 58.2 s | 1368 |
  | 78d67c3 | 11.8 s | 43.6 s | 55.0 s | 1371 |
  | a3ba805 | 3.2 s | 51.2 s | 55.8 s | 1426 |

  So since 8b4cdd0 work moved from JIT to the fast path at about the same cost; the fast path itself is now ~92% of rasterizer time (~1 Gpx of rectangles per busy 10 s, ~8 ns a pixel a thread).
- **Frame timeline:** swipes run at 16-18 ms a frame (render-thread CPU ~8 ms + finish ~8-10 ms: at the vsync limit). Control Centre and Spotlight opening: 50-70 ms a frame, finish (rasterizing the frame) 30-50 ms, CPU ~15 ms: rasterizer-bound. Idle/settled screens: 33 or 100 ms pacing with ~2 ms work. The thread-CPU column is wrong now and then (huge values): frames flushed from another thread; fix next build.
- Next: profile fast-path time by path/kind (8-bit row, float fx row, f16, triangles; per kind), then speed up the hottest (the float rows are scalar).

### Frame work, step 7: fast-path profile by route (llvmpipe e6fa8ba, run 45067473273)

- Measurement build. `sweetgl: lp fast by route (ms/Mpx/ns a px): all T/P route.kind ms/Mpx/ns ...` every 10 s, costliest 14: routes rgba (8-bit 1:1), scaled (8-bit bilinear), f16 (half-float / ramps), a8 (A8 / L8A8), fx (float row from the framebuffer / taps), tri (triangles); time is rasterizer-thread time per command, pixels are the tile-clipped area (triangles: pixels drawn).
- Timeline: CPU column only when the previous frame was flushed from the same thread (else 0, counted as "frames from another thread").
- No NEON emulator in the sandbox, so speed-ups for the scalar float rows wait for this data and get host-tested scalar references first.
- Payload 90c12d66..., dylib daeabb47... (51377568 bytes); `notes/scripts/install-sweetgl-llvmpipe-e6fa8ba.sh` (OLD = a3ba805 payload 9e3a37d5...).
- **e6fa8ba (log 574c6ae2): 1399 frames.** Fast-path time by route, whole run (~49 s, top): scaled.copy 22% (7.3 ns/px), fx.blur 14% (90-190 ns/px), f16.copyn 11% (8.9), fx.lumc 6% (18.7), fx.atintdk 5% (20.5), fx.copydkn 4% (30.7), tri.masksup 4% (97), scaled.opaque 4% (9.2), scaled.copyn 2%, tri.mask 1% (150), rgba.fill 1% (0.7), rgba.copy 1% (2.9).

### Frame work, step 8: row-wise loops (llvmpipe e4db841, run 45069830462)

- Scaled 8-bit copies: the run of columns stepping one texel a pixel with one weight (1:1 at a fractional offset) resampled byte by byte; the rest as before.
- `sweet_fx_row_soa`: blur (when every tap steps one texel a pixel), LUMC, CM4, CM3, ATINTDK, COPYDKN a channel at a time over the row (load D de-interleaved, per-kind loops, noise, pack). Same expressions as the pixel code.
- Host test: 475,588 output bytes against the pixel-by-pixel code (8-bit and half-float blur, noise on/off, random taps, uniform and not): identical; resample run identical to the scalar formula. arm64 assembly: fmla.4s / ucvtf.4s / tbl / umlal vector loops. SGLLPSOA=0 restores the pixel rows.
- Payload dc593fff..., dylib 3fc3853e... (51394368 bytes); `notes/scripts/install-sweetgl-llvmpipe-e4db841.sh` (OLD = e6fa8ba payload 90c12d66...).
- **e4db841 second boot (log 3f7380ee, video 23:22): 1449 frames**, best yet (e6fa8ba 1399, a3ba805 1426). Picture correct (Control Centre / Spotlight blur, icons, keypad). Fast-path time 49.4 → 47.8 s, threads busy 54.1 → 52.4 s. Per pixel: blur 108 → 77 ns, lumc 18.7 → 10.6, atintdk 20.5 → 15.5, copydkn 30.7 → 26.1, cm3 15.6 → 10.5. **scaled.copy unchanged at 7.3 ns/px (1.58 Gpx, now 24%)**: these are real rescales, not 1:1 at an offset, so the new run path is not taken. Control Centre opening: wall 35.9 / 37.0 / 38.9 → 27.8 / 41.4 / 33.1 ms a frame; Spotlight 42.6 / 40.8 / 42.5 → 37.0 / 32.1 / 38.0.
- Next: scaled copies (24%) and half-float dithered copies (12%): log a sample of their scales and sizes, and resample in two passes (rows blended over the source span in a vector loop, then the columns).

### Frame work, step 9: row cache for rescaled pictures (llvmpipe faff098, run 45072141582)

- Rescaled 8-bit copies (24%) and half-float dithered copies (12%): each source row is resampled along x once per tile (this tile's column pairs and weights) and kept, three rows a tile; a destination row is the vertical blend of two kept rows (8-bit: a vector loop). Upscales reuse a row for several destination rows; downscales never do more than before.
- Logs the first 40 rescaled rectangles, then 1 in 3000: `sweetgl: lp scaled #N: kind blend fmt tex WxH -> wxh px (rect) scale sx,sy linear/nearest [ramp] [noise]`.
- Host test: 4,644,864 bytes against sweet_resample_row / sweet_f16_row (scales 0.25-1.6, offsets, noise, tint, opaque): identical. SGLLPSOA=0: as before.
- Payload 1973d801..., dylib 36cd54cc... (51410992 bytes); `notes/scripts/install-sweetgl-llvmpipe-faff098.sh` (OLD = e4db841 payload dc593fff...).
- **faff098 (log f55a03e2, video 23:45): 1366 frames, worse** (e4db841 1449). scaled.copy 7.3 → 9.6 ns/px. The sample log: the big rescaled pictures are photos / wallpaper drawn smaller (1326x1160 → 750x602, 1271x1823 → 750x1121, 1326x1326 → 750x907, scale 1.21-1.46) or a little larger (650x683 → 719x712, 0.78); a kept row is rarely reused when shrinking, and the row pass was plain code, slower than the NEON pixel it replaced. The half-float dithered copies are gradient ramps (256x1, format 56, stretched over 750x1334 / 750x200 / 296x296), not rescales.

### Frame work, step 10 (llvmpipe 71db0e0, run 45074097314)

- Row pass for rescaled 8-bit pictures: sweet_resample_row's own NEON first step (vmull_u8 by the weight pair, halves added), so a row costs what it did before and is reused when it can be.
- Ramp rows (swap1): one colour a row; clamp / opaque / tint once, then only the dither: a channel at a time, four pixels a step, the per-pixel loop's operations lane by lane (vsub, vmul_n, vmla, vmax, vmin, vcvtn); no dither: one colour copied.
- Host tests (scalar paths) still identical. Payload 2caef7b5..., dylib 7d5fe54e... (51410992 bytes); `notes/scripts/install-sweetgl-llvmpipe-71db0e0.sh` (OLD = faff098 payload 1973d801...).
- **71db0e0 (log fc270e2b, video 00:05): 1440 frames** (e4db841 1449, faff098 1366). Picture correct, gradients included (Control Centre, Spotlight). Ramps (f16.copyn) 9.0 → 7.6 ns/px. scaled.copy 8.6 ns/px, still above e4db841's 7.3: the kept rows do not pay for shrunk photos.

### Frame work, step 11 (llvmpipe a557923, run 45075891428)

- Row cache only when the picture is drawn taller than its texture part (scy < 1); shrunk pictures use sweet_resample_row as in e4db841. Ramp rows kept.
- Payload 0ac8d983..., dylib 0042f01c... (51411008 bytes); `notes/scripts/install-sweetgl-llvmpipe-a557923.sh` (OLD = 71db0e0 payload 2caef7b5...).
- **a557923 second boot (log 1d56ad45, video 07:11): 1460 frames, best so far** (e4db841 1449, 71db0e0 1440). Picture correct throughout (gradients, Control Centre and Spotlight blur, icons, keypad). scaled.copy back to 7.3 ns/px, ramps 7.4 ns/px (9.0 in e4db841). Fast-path time ~49.9 s, threads busy ~54.7 s. Remaining by cost: scaled.copy 24% (7.3 ns/px, mostly shrunk photos / wallpaper), fx.blur 14% (82 ns/px), f16.copyn ramps 10% (7.4), scaled.opaque 6%, tri.masksup 5% (100 ns/px), fx.atintdk 5%, fx.lumc 4%.

### Frame work, step 12 (llvmpipe 242e54d, run 45116795178)

- Blur: taps that do not step one texel a pixel (rescaled passes) gathered a channel at a time over the row (same sums), instead of pixel by pixel. New 10 s line `sweetgl: lp rows: blur N stepping, M gathered, K pixel by pixel; triangles A with column tables, B without`.
- Triangles drawn straight: per tile the shape terms of a coordinate that depends on x only, per column; texture0's texel pairs and weights per column when u depends on x only and v on y only (one level, linear, 8-bit), the row's pair and weight once a row. No powf / floor per pixel for CA's icon mesh.
- Host tests: blur rows identical (stepping and gathered taps, 8-bit and half-float); triangles 78.6 M bytes identical with / without tables (super, circle, masksup, copy, tint, atint, opaque; straight and rotated; clamp). SGLLPSOA=0: old paths.
- Payload 43bbae66..., dylib 554735ee... (51411280 bytes); `notes/scripts/install-sweetgl-llvmpipe-242e54d.sh` (OLD = a557923 payload 0ac8d983...).
- **242e54d second boot (log 7c3a9ab9, video 07:33): 1478 frames, best so far** (a557923 1460, baseline 985: +50%). Picture correct (icon edges, clock, Control Centre / Spotlight blur, keypad). tri.masksup 100 → 72 ns/px; blur 82 → 79.5 ns/px. Row counts over the run: blur 968,747 stepping + 341,561 gathered + 0 pixel by pixel (so blur was already row-wise; its cost is the taps themselves); triangles 2,288,595 rows with column tables, 2,492,805 without. Fast-path time 49.9 → 47.7 s, threads busy 54.7 → 52.5 s.

## 0257: battery, touch latency, crash reasons, USB probe (2026-11-23, xnu run 45121132727)

- **Battery:** USB power from MT6363 TOPSTATUS bit 2 (charging = external && percent < 100). Voltage/current from the MT6375 ADC over I2C5 (0x11280000, polled FIFO; bank addresses 0x4e/0x34/0x1a/0x4a/0x64/0x3f; VBAT ch 4 1.25 mV/step, IBAT ch 6 2.5 mA/step), percent from the 25 °C OCV table. Log `SWEET BATTERY: wp210 ...`; boot-arg `wp210battery` (default 1).
- **Touch-to-panel latency:** SweetHID arms a probe on first finger down and on ≥ 30 units of movement; AppleCLCD::swap and presentPending stamp it. Logs `WP210 LAT2 down|move ... frame +S ms, panel +P ms` and per gesture `WP210 GESTURE N ms, frames F (M during movement: R per s)`. Boot-arg `wp210lat` (default 1).
- **Crash reasons:** default sweetscan = backboardd, SpringBoard, assetsd, MobileSlideShow (heap STR scan on SIGABRT). Symbolicated before (workflow `dyld_a2s`, run 45119346524): assetsd = uncaught exception in a dispatch block; MusicWidgets = `strlen(NULL)` in `-[MPMediaLibrary(MediaLibraryCore) _MediaLibrary_coreLibrary]`; driverkitd = `read()` in `-[NSData initWithContentsOfFile:...]`.
- **USB step 1 (read only):** at 230 s (`wp210usbprobe=SECS`, 0 off) logs pericfg_ao 0x11036000 CG0/CG1 (+0x3c/+0x40; usb_sys bit 10, frmc 8, xhci 11) and, only if usb_sys is on, IPPC (0x11203e00) and MTU3 MAC (0x11201000) registers left by LK.
- Args unchanged (args-fbbuf1.txt, 599 chars): all new options default on.

### 0257 results (log 522c92d3, `notes/firmware/sweetlog-0257.txt`)

- **Battery:** I2C5 and the MT6375 work (DEV_INFO 0x72: vendor 0x70 rev 2; ADC CFG1 0xc0). Plugged in, VBAT 4370-4410 mV → 94-98%, charging. Unplug and replug seen at once (TOPSTATUS 0x1e → 0x1a → 0x1e, `external 0`). Unplugged, VBAT 4400 mV → 96%: the battery really is nearly full. **IBAT always reads 0.**
- **Latency, manual swipes:**
  - touch read ~5 ms (I2C);
  - first move → frame 3-90 ms (sometimes 130-270);
  - **frame → panel 20-25 ms almost every time**;
  - home-page swipes 21-25 frames/s while moving;
  - bottom-edge swipes 8-10 frames/s, with the first frame 200-420 ms after touch-down.
- **assetsd:** `'assetsd requires TCCPhotosService access'`. tccd's reply is `auth_error_code 6`, "Failed to issue Sandbox Extension for kTCCServicePhotos". The SWEET Sandbox policy returned ENOENT for op 5 (extension issue).
- **USB, as LK leaves it:**
  - pericfg_ao CG1 0 (all USB clocks on);
  - IPPC: CTRL1 1 (host port down), CTRL2 0 (device on), STS1 0x01003d0f, OTG_STS 0x16c016c0 (VBUS valid), U2_CTRL_0P 0x48, HW_ID 20180724 / sub 0x1006 (gen2cp);
  - MAC: DEVICE_CONF 0x18000000 (the host had given address 24), POWER_MANAGEMENT 0x60a1 (**SOFT_CONN 0**, HS_ENABLE 1), MISC_CTRL 0x80000003 (VBUS forced), CAP EP0 0x200, TX/RX FIFO 0x2000, EPINFO 0x808 (8+8 endpoints).
  - So LK only dropped the pull-up.
- **libsystem_sandbox 20H392** (new workflow input `dyld_disass`, run 45125084503):
  - op 5 arg = {class, type (0 file / 1 mach / 3 generic), data, flags, out (malloc 0x800), pid, pidversion};
  - op 6 arg = {token, strlen+1, int64 *handle}.

## 0258 (xnu run 45125949680)

- **Sandbox:** op 5 writes a Sandbox.kext-shaped token into the caller's buffer. Op 6 returns a new handle. Both are logged (`SWEET Sandbox: X issues ... / consumes`).
- **Battery log:** also VIN (ch 1, 6.25 mV), IBUS (ch 5, 2.5 mA) and die temperature (ch 8, −56).
- **USB step 2:**
  - `wp210usb=SECS` (default 25; 0 = only the dump, at 230 s);
  - drops and re-raises the pull-up, then a polled thread (0.25 ms when busy, 2 ms when idle) handles bus reset, speed change and ep0 by PIO, following mtu3_gadget_ep0.c;
  - the device is CDC NCM with IAD (0525:a4a1, bcdDevice 0258, strings "Sailfish" / "WP210 iOS (CDC NCM)" / MAC 02D0E2100001);
  - NTB parameters 16 KB in/out, 16-bit;
  - endpoints PIO, slot 0: TX1 interrupt 16, TX2 bulk 512 (FIFO 512), RX2 bulk 512;
  - selecting alt 1 queues NETWORK_CONNECTION and CONNECTION_SPEED_CHANGE (480 Mbit/s);
  - every SETUP is logged (`SWEET USB: wp210 SETUP ...`). No data path yet.

## 0259 / 0260: USB networking works (2026-11-30)

- **0258:** pull-up on, host saw nothing.
- **0259:** the XSPHY U2 port (0x11e40000 + 0x300) was in LK's save-current state (DTM0 0x2be00d4: suspend/xcvr/pulldowns forced; DTM1 0). Linux u2_phy_instance_power_on + device-mode IDDIG left DTM0 0x2000000 and DTM1 0x226. Windows then enumerated it: "Sailfish CDC NCM" (Ethernet 5, UsbNcm), with SET_INTERFACE data alt 1. But it showed "cable unplugged": TX1 had been refilled while still FIFOFULL.
- **0260 (xnu run 46489699687), PIO data path:**
  - RX2CSR3 bits 31:16 = OUT packet length (confirmed: 100, 108, 92 ... bytes);
  - RXPKTRDY (CSR0 bit 16) is acked by writing 1;
  - TX waits for FIFOFULL (bit 25) and TXPKTRDY to clear.
  - NTB16 in and out (one datagram per IN NTB). ue0 = 192.168.7.2/24 (sweet_usb.c ifnet, `wp210_net_*` glue); live console log as UDP to 192.168.7.1:5140.
- **Results:** `ping 192.168.7.2` from Windows, 4/4 replies at 1-2 ms. After about 40 s: in 189 packets / 182 NTBs / 190 frames, 0 bad; out 181 frames / 267 packets. Windows shows "Unidentified network" (connected).
- **PC side:**
  - `netsh interface ipv4 set address name="Ethernet 5" static 192.168.7.1 255.255.255.0`
  - firewall rule for UDP 5140
  - PowerShell UdpClient listener for the log.

## SSH over USB (2026-11-30)

- **Kernel 0261** (xnu run 46494305116): exec of `/private/var/mobile/Library/sweetssh/bin/dropbear` runs it as setuid/setgid root, if the file is owned by 501 and not group/other writable. Boot-arg `wp210ssh=0` turns this off.
- **Bundle** (sweetgl-llvmpipe `ssh_bundle=yes`, run 46500535101 on macos-15-intel; tools/sweetssh):
  - contents: dropbear 2026.94 (patched: root password `alpine`, shell `/var/mobile/Library/sweetssh/bin/sh`, no /etc/shells check, no privilege drop), dbclient, dropbearkey, scp, OpenSSH 10.2p1 sftp-server, dash 0.5.12 (`sh`), toybox 0.8.15 plus 92 applet symlinks;
  - 99 entries, 1734240 bytes, sha256 f3e23884…;
  - format: pack.py, "SWSSHB01".
- **Shim 606a1cb** (run 46505484969, macos-15-intel: no arm64 runners were free for hours; the LLVM cache was rebuilt for an x64 host):
  - sweet_ssh.c runs in backboardd (uid 501). After 5 s it reads the bundle at 96 MiB in its own file (arm64SURamDisk.dmg), unpacks it to /var/mobile/Library/sweetssh (`.bundle-id` stamp), then starts and restarts `dropbear -F -E -R -p 22`, logging to dropbear.log there.
  - dylib 51412768 bytes, b7eaf67a…; payload with the bundle 1f781009…
- **Install script:** `notes/scripts/install-sweetgl-ssh-606a1cb.sh` (OLD = 242e54d payload 43bbae66…; the bundle goes at block 24576 of the space).
- **Workflow changes:** concurrency group per mode/runner; the hash mode takes `bundle_from_run` and can run on ubuntu-latest.
- **0262** (xnu run 46564360386): dropbear's fd-2 writes are copied to the kernel log (`|dropbear[pid]|`), and the SSH server path gets real uid/gid 0 as well (IMGPF_SWEET_ROOT). The log showed `Invalid option -E`: `--disable-syslog` also removes -E. The bundle was rebuilt with syslog (run 46567523734, 1734624 bytes, d3b755c0…; payload 5705ef92…); install script `install-sweetgl-ssh-606a1cb-b2.sh` (OLD = the first bundle's payload 1f781009…).
- **2026-12-01 05:27: SSH works.** `ssh root@192.168.7.2` from Windows' OpenSSH: ED25519 host key generated on the first connection (-R), password `alpine`, root dash prompt `#`. Kernel 0262, shim 606a1cb, bundle 2.
- **0263** (xnu run 46569370318): the kernel calendar is set at boot from the MT6685 RTC (SPMI sid 9, base 0x580, TC_SEC..TC_YEA at +0x12..+0x1e, year since 1968, UTC; read only, two agreeing passes). Boot-arg `wp210rtc=0` turns it off. Log line: `SWEET RTC:`.
- **Bundle 3** (run 46569490567, 1873216 bytes, 5c5ce67f…; payload 4f8e83a5…): adds `ps` (KERN_PROC_ALL + KERN_PROCARGS2 + proc_pidinfo task info) and `dmesg` (proc_kmsgbuf, `-w` follows). Install script `install-sweetgl-ssh-606a1cb-b3.sh`.

## Working from iOS alone (2026-12-01)

- **driverkitd:** jetsam reason 7 (JETSAM_REASON_MEMORY_PERPROCESSLIMIT) inside read() under NSData initWithContentsOfFile. /System/Library/DriverExtensions is empty. **0264** (xnu run 46588293565) logs its reads ≥ 64 KiB (`SWEET READ:`).
- **0265** (xnu run 46591655371; includes 0264):
  - `/dev/sweetlog`: read only, the 4 MiB console ring, oldest byte first.
  - `/dev/sweetboot_a`: the GPT partition "boot_a" on LUN 2, bounded writes through ufs_write_blocks_in(). A write at offset 0 must start with "ANDROID!" before any other offset is accepted. Read-modify-write per chunk; user copies happen outside sweet_ufs_lock. Sync cache on close. Boot-arg `sweetbootw=0` makes it read-only.
  - `PE_halt_restart` = PSCI SYSTEM_RESET / SYSTEM_OFF (smc). Before this, reboot(2) looped forever. Panics still stop in place.
- **Bundle 4** (run 46591518498, 1945384 bytes, f06f62ea…, 103 files): `wp210-flash --check|--install IMAGE` (backup of boot_a, dd, read back and compare sha256), `sweetlog [FILE]`, `reboot` / `poweroff` (reboot(2) via svc), and the ps fixes (mach time units; S/R from numrunning). Installed FROM iOS by `notes/scripts/ios-install-bundle-4.sh`: dd into the shim file at block 24576, with backup and verify.
- **Bundle 5** (run 46669839957, 1945880 bytes, a6360436…): toybox with dd, tr and sync. They are not in its macOS config, so bundle 4's iOS-side install stopped ("no SSH bundle at 96 MiB": its dd was missing). Install: scp the new bin/toybox over the old one first, then `ios-install-bundle-5.sh`.
- **driverkitd (0265 log):** it reads whole files: its own binary (1.4 MB), AppleUserHIDDrivers.dext (80 KB), then DriverKit-AppleBCMWLAN.dext (4 MB). It is killed during that last read with reason 7. In com.apple.jetsamproperties.D20.plist (and D201) driverkitd has no entry; the DriverKit section limits dexts (bcmwlan 36 MB, HID 6 MB). launchd also logs `Could not opt into 50 MB Jetsam high watermark: 22`. **0266** (xnu run 46673248655): memorystatus_log/_error are copied to the console, and `SWEET JETSAM:` prints the limits from memorystatus_update.
- `sweetlog` + scp from iOS works (903 KB log). `/dev/sweetboot_a` = boot_a at 0x31900, 64 MiB.
- **Flashing from iOS works** (2026-12-01): `wp210-flash --install` wrote 0266 (backup boot_a-backup-20261201-071419.img, read back and matched), then `reboot` (PSCI SYSTEM_RESET) came back on 0266.
- **driverkitd fixed.** launchd gives it priority 40, 6 MB active (non-fatal) and 6 MB inactive (fatal), the default for daemons without a jetsamproperties entry. It was killed at 7008 KB ("InactiveHard 6 MB") while reading the 4 MB DriverKit-AppleBCMWLAN.dext. That is the Broadcom Wi-Fi of the iPhone ADT, which this phone lacks. The dext was moved by hand (on the phone only) to `/var/mobile/disabled-dexts/`; undo by moving it back to /System/Library/DriverExtensions. Now driverkitd reads HID, the 4 Ethernet dexts and ECM, stays up (5 MB), and nothing crashes.
- To do: quiet 0266's memorystatus_update logging (two lines per spawn).

## 0267: USB by DMA, faster panel copy, quieter log (2026-12-01)

xnu run 46749582580, patch `0267-wp210-usb-dma-fb-threads-quiet-jetsam.patch`.

- **USB data by DMA (MTU3 QMU, Linux mtu3_qmu.c).**
  - Endpoint 2 IN and OUT each get a 16-GPD ring (one GPD per 64-byte cache line) with 16 KiB buffers. The controller is gen2cp, so GPDs use the "EL" layout with 36-bit addresses.
  - OUT: one GPD = one NTB (it ends on a short packet or ZLP via RX_COZ).
  - IN: queued frames are packed into one NTB16 (datagrams first, NDP16 after), up to the host's SET_NTB_INPUT_SIZE (now honored).
  - Completion is polled; no QMU interrupts.
  - Automatic fallback to PIO until reboot on a QMU CS/LEN error, OUT data left in the FIFO for 100 ms with nothing completed, or an IN GPD not done in 2 s.
  - Boot-arg `wp210usbdma=0` = PIO. Log lines: `SWEET USB: wp210 DMA ...`. The TX queue grew from 32 to 128 frames.
- **Panel copy:** the scaled copy is split by rows over the presenter plus 3 helper threads (`sweetfb_blit=N`, 1..6, default 4). The present gate fMinAbs is now 1/4 of the period (was 3/4); each kick already waits for TE.
- **Log:** memorystatus_update's per-spawn lines are no longer printed. `SWEET JETSAM:` appears only with `sweetjetsamlog=1`. Kills and errors still go to the console.
- Recovery if USB is dead: Android/fastboot `fastboot flash boot_a wp210-boot-0266.img`.
- **First 0267 attempt (2026-12-02 06:00):** no USB. The log (pulled from Android; header total 711270, seq 17) shows the phone actually ran **0266**: SWEET JETSAM lines are present, and there is no "scaled copy over". The image was most likely built from the old xnu-kernel.zip (a browser saves a second download as "xnu-kernel (1).zip").
- **USB down cause:** on this boot LK left the USB IP in reset and the device side powered down (IPPC CTRL0 0x10411021, CTRL2 1, U2 0x4f, MAC reads 0). Up to 0267 the kernel then logged "device side powered down: not started" and gave up.
- **0268** (xnu run 46807590551, includes 0267) powers the IP up the way Linux does:
  - SW_RST off, DEV_PDN off, U2 port DIS/PDN/HOST_SEL cleared;
  - wait for STS1 SYSPLL/REF/SYS125 and STS2 U2 MAC;
  - DEV_SW_RST pulse;
  - MISC_CTRL VBUS forced, POWER_MANAGEMENT 0x60a1 without SOFT_CONN, DEVICE_CONF 0, QFCR ~0;
  - dump "after power-up:".
- Check a kernel before building the image: `grep -a -c 'IP clocks' kernel.development.sweet` must be 1 or more.
- **0268 result (log 465336c7, 2026-12-02 06:26):**
  - USB came up. On this boot LK had left USB on, so the new power-up path was not exercised.
  - **DMA works:** "DMA on", 0 errors, no fallback; 4008 NTBs / 15.7 MB in, 5080 NTBs (11034 frames) / 8.4 MB out.
  - scp of a 7.3 MB file: PC→phone **10.2 MB/s**, phone→PC **22.5 MB/s** (PIO was 5–6).
  - **Panel copy** with 4 threads: avg **2.6 ms** (was 9.0).
  - LAT2 frame→panel: avg **12.5 ms**, median 13.7, max 17.4 (0265: avg 18.5, median 18.0, max 28.0). Touch→panel median 40.7 ms (was 50.3). Touch→frame is unchanged at ~29.5 ms (app/render side).
  - Log: no per-spawn memorystatus or SWEET JETSAM lines; only EXC_RESOURCE and memorystatus errors (9 lines). No crashes.

## CPU layout regression since 0257 (found 2026-12-02)

- **From 0257 (log eec647b9, 2026-11-23 08:31) every boot ran on 4 A55s + 1 A78.** The `SWEET PERF: cpuN midr` lines read 0xd05 ×4, 0xd41. Before that it was 1 A55 + 4 A78s (0xd05, 0xd41 ×4).
  - Cause: the build steps given for 0257 onward used `wp210.adt` (cores in DT order) with `cpus=5`, instead of the big-first ADT (`mkadt.py --wp210 --bigfirst`) the earlier images had.
- **Cost: the auto test (wp210auto=90) fell from 1644-1684 frames to 1048-1178 (-35%).** Mean first frame went from 257-266 ms to 287-296 ms.
- **Fix, no kernel change:** `notes/adt/wp210-bigfirst.adt` (sha256 5ddd48bf…). It was made with `mkadt.py --wp210 --bigfirst`, with the random-seed copied from wp210.adt, so it differs from wp210.adt only in the CPU nodes: cpu0 0x0 A55, cpu1-4 0x400-0x700 A78, cpu5-7 A55. Use it as `ADT=` for every image.
- **0268b result (big-first ADT, log 19db3e7f, 2026-12-02 06:41):**
  - Cores: cpu0 A55, cpu1-3 A78, cpu4 prime (0xd05, 0xd41 ×4). Clocks 1999 / 3000 ×3 / 3100 MHz from 25 s on, holding.
  - **Auto test 1598 frames** (A55-first 1048-1178; best big-first 1644-1684). Mean first frame 254 ms.
  - Panel copy avg 2.4 ms; staged copy 0.41 ms (was 0.64 on the A55s).
  - LAT2 over 130 probes (auto test plus manual swipes and Spotlight):
    - touch→frame median 27.8 ms (down) / 35.4 ms (move);
    - frame→panel median 13.3-13.9 ms;
    - gestures median 20 frames/s while moving.
  - Touch→frame did not change with the faster cores. It is not CPU-bound: likely iOS's two vsync-paced stages (app commit, then render server).
  - DMA on, 0 errors. No crashes. Die 43 °C, charging at 1 A.

## 0269: vsync on the panel TE (2026-12-02, xnu run 46812188343)

- **Before:** the vsync callbacks CA starts frames on came from a free 16.667 ms timer, while the panel TE runs every ~16.49 ms (60.65 Hz). Where a frame got ready relative to the next TE was random. Frame→panel had a median of 13.3 ms, of which ~2.8 ms is copying and the rest is mostly the TE wait. Also, kicks used a 1/60 s minimum gap, longer than the TE period, so a frame on consecutive TEs started 1 ms late, off the TE.
- **0269:**
  - The presenter's TE waits record the TE time and the wait (`sweet_fbcon_te_seen_at`, `_last_wait`). The TE period is estimated from their spacing.
  - Locked, the vsync callback comes `delta` after a TE. `delta` adapts so each present's TE wait w is ~2 ms: e = w − 2 ms, wrapped by −P when a TE was just missed; delta += 0.15·e when early, 0.5·e when late or missed (±3 ms a step).
  - A TE-synced kick uses a 12.5 ms gap.
  - Boot-arg `sweetfb_vlock` (default 2) alternates 20 s locked and 20 s free by uptime. LAT2 lines end in `[lock]`/`[free]`. Every 20 s: `SWEET VLOCK: N s lock|free: presents, TE wait avg, missed a TE, under 1 ms; TE period, phase`.
- Image: kernel 0269 + `wp210-bigfirst.adt` + args-fbbuf1.txt = `wp210-boot-0269.img`.
- **0269 result (log b430ce11, 07:56): the lock does not help.**
  - TE wait averaged 6.7-8.2 ms both locked and free, ~P/2, so uniformly random. Missed TEs ~10% in both.
  - The adaptive phase wandered (13.1, 5.6, 0.8, 13.1, 7.6, 8.9, 0.0 ms): frame readiness is not tied to our vsync callbacks' phase.
  - LAT2 frame→panel mean: locked 13.1/13.5 ms, free 12.4/12.4 ms.
  - Auto test 1591 frames; gestures median 29 frames/s; no crashes; DMA 0 errors.
  - Why this cannot be fixed on the panel side: on this command-mode panel a frame shows in the first scan after it is ready whether the transfer starts at TE or earlier, so the TE wait is the panel's own refresh wait. Only aligning when CA renders, or a faster refresh, would shorten it.
  - Unknown: whether CA's render server follows our vsync ticks at all. A histogram of swap time minus last tick would tell.

## 0270: panel at 120 Hz (2026-12-02, xnu run 46821290600)

- **Android's panel driver** (`panel-nt37705-fhdp2412-dsi-cmd-oled-dphy.ko`, `mode_switch` disassembled) switches the refresh rate with:
  - 120 Hz: **DCS 2F 00**
  - 90 Hz: 2F 01
  - 60 Hz: 2F 30, then 6D 00 00, then 5A 01
  - The three `ext_params` differ in nothing we use: `pll_clk` is 450 in all of them.
  - The link carries DSC: PSCTRL word count 0x438 = 1080 bytes a line, so ~2.6 MB a frame.
- **0270:**
  - At 25 s the perf thread sends the 120 Hz command (`sweetfps`: 120 default, 90, 60, 0 = leave it). Log: `SWEET FPS:`. The 60 s `SWEET TE` probe shows the new period.
  - The TE-paced kick gap is now 1/200 s.
  - Kicks 200-263 time the DSI transfer.
  - `SWEET PANEL` adds the TE wait average and the transfer avg/max.
  - `sweetfb_vlock` defaults to 0 (free). `SWEET VLOCK` lines still give the TE wait per 20 s.
- Expected: the TE wait drops from ~7.5 to ~4 ms if the transfer (DSC) fits in the 8.3 ms scan. If it doesn't, tearing in the lower part of the screen.
- **0270 result (log 4371862b, 08:29): 120 Hz works.**
  - `SWEET FPS: 25 s panel set to 120 Hz: sent`. The 60 s probe shows TE_RDY 12 per 100 ms (every **8252 us**).
  - Frame transfer is 7360 us (max 7381) against an 8252 us scan: it fits, with 0.9 ms to spare.
  - TE wait avg 4.0-5.1 ms (was 6.7-8.2).
  - **LAT2 frame→panel median 7.9 ms, mean 8.3** (0268b: 13.3 / 14.6; 0269: 13.0 / 12.9). Touch→panel median 34.8 ms. Touch→frame varies between sessions (18-32 ms median).
  - Auto test 1579 frames. No crashes.
  - Waits for a busy DSI went up (563 of 2888 kicks): a frame ready within 7.4 ms of the last start waits for that transfer.
- `wp210-boot-0270.img` is the everyday image (the user saw nothing wrong at 120 Hz).

## 0271: vsync callbacks at 120 Hz, faster touch (2026-12-02, xnu run 46825840451)

- **Touch:**
  - The Goodix SPI is bit-banged. Each half clock waited `delay(1)`, which costs far more than 1 µs: a 26-byte report took 2.4-4 ms (`WP210 LAT touch read_us`), all of it before the touch reached iOS.
  - Now a spin of `wp210tpns` ns per half clock (default 250) on the 24 MHz counter, with MISO sampled at the end of the high half. If "BERLIN" is not read within 3 tries, the driver falls back to `delay(1)`. Log: `WP210 TP: SPI half clock N ns: version read in X us`.
  - The IRQ pin is checked every 1 ms (was 4 ms idle, 6 ms while down). With fingers down there is a fallback read 6 ms after the last one; when idle, a fallback every 20 ms (100 ms on the slow clock).
  - `WP210 TP: N reports; reads on IRQ a, on the timer b` every 500 reports.
- **Vsync:** boot-arg `sweetfb_vs120` (default 2) alternates 20 s at 120 Hz callbacks and 20 s at 60 Hz. LAT2 lines end in `[120]`/`[60]`, and every 20 s: `SWEET VS: N s <hz> Hz: callbacks, swaps`. The vlock code stays, off.
- **0271 result (log 11a01d80, 2026-12-03 08:51):**
  - **Touch read 2.4-4 ms → 0.52-0.59 ms** (`SPI half clock 250 ns: version read in 655 us`). Touch works normally.
  - The 1 ms IRQ-pin poll caught the pin low on only 362 of ~10000 reads: the Goodix IRQ pulses are shorter than 1 ms. Most touches are found by the fallback read, at 20 ms idle and 6 ms while down.
  - **120 Hz callbacks: no gain.** Swaps per 20 s were alike (120 Hz: 212-411, 60 Hz: 200-358, besides early boot). Auto mean first frame 300 ms at 120 vs 212 ms at 60. 110 callbacks a second at "120". LAT2 had too few samples (54).
  - Panel 120 Hz still fine: transfer 7358 us, TE wait ~4.5 ms.

## 0272: touch IRQ through the EINT latch (2026-12-03, xnu run 47053631087)

- **Where the IRQ is:**
  - dtbo `goodix-berlin@0`: irq-gpio 135, irq-flags 2 (falling), spi-max-frequency 10 MHz.
  - vendor_boot.dtb `apirq@11e50000` (mediatek,mt6983-eint) has 5 instances: eint-w 0x11e50000, eint-e 0x11ce0000, eint-s 0x11de0000, eint-n 0x11fe0000, eint-c 0x1c01e000. GIC SPI 259 (0x103).
  - `mediatek,pins` (eint, instance, index, debounce) has **(135, 1, 31, 1)**, so EINT 135 = eint-e bit 31.
- **Registers** as Linux mtk-eint.c: STA 0, ACK 0x40, MASK 0x80, MASK_SET 0xc0, MASK_CLR 0x100, SENS 0x140 / SENS_CLR 0x1c0, POL 0x300 / POL_CLR 0x380, DOM_EN 0x400.
- **0272:**
  - Sets falling edge, DOM_EN and ACK, then reads STA every 1 ms together with the pin.
  - If nothing latched while masked after 5000 polls, it unmasks, but only if the GIC has INTID 291 disabled (logged).
  - Counts reports found by EINT, pin or timer every 500 reports. Boot-arg `wp210eint=0` = pin only.
  - Vsync callbacks back to 60 Hz (`sweetfb_vs120` default 0).
- **0272 result (log b8d0efde, 2026-12-03 20:12): the EINT latch works once unmasked.**
  - As left: mask 0xffffffff, sens 0xffffffff, dom 0; GIC INTID 291 disabled.
  - It never latched while masked (2 reports), so after 5000 polls it was unmasked: mask now 0x7fffffff.
  - **Of 2500 reports, 2495 were found by EINT**, 4 by the pin, 1 by the timer. The Goodix report counter in byte 1 is consecutive, so no reports are missed.
  - ~20500 fallback timer reads found nothing: the idle 20 ms fallback is wasted (~2.7% of an A55). It can go back to 100 ms once EINT works.
  - Touch read 0.52-0.59 ms. No crashes.
  - Wanted: needing the unmask means STA latches only when unmasked; the next kernel can unmask right away.

## 0273: vibration motor and flashlight (2026-12-03, xnu run 47172846320)

- **Vibration:** dtbo `vibrator@0` (mediatek,vibrator) plus vendor_boot `regulator_vibrator` (min 2.8 V, max 3.5 V, vib-supply → `second_pmic@5/regulators/VIBR`, an MT6368 on SPMI slave 5).
  - mt6368-regulator.ko's VIBR desc: enable 0x1c31 bit 0; vsel 0x1d99 mask 0xf into {1.2, 1.3, 1.5, 1.7, 1.8, 2.0, 2.1, 2.2, 2.7, 2.8, 2.9, 3.0, 3.1, 3.3, 3.4, 3.5} V. Also seen: 0x1c31 mask 2 (mode?) and 0x1d98 mask 0xf (calibration?).
  - 0273 sets index 9 (2.8 V), then the enable bit; a thread_call clears it.
  - PMIC writes go through PMIF channel 2: WDATA 0x884, command `3<<30 | 1<<29 | sid<<24 | addr` at 0x880, wait for idle.
- **Flashlight:** dtbo `sgm3140@63` with pinctrl en_high/low = pinmux 0x7900 (**GPIO 121**) and strobe_high/low = 0x7a00 (**GPIO 122**).
  - sgm3140.ko ioctl, disassembled: ONOFF with duty ≤ 10 (torch) = en_high only; flash = en_high + strobe_high; off = en_low + strobe_low.
  - 0273 offers only the torch.
- **Interface:** `/dev/sweetctl` (root, write only): `echo "vib 300" > /dev/sweetctl`, `echo "torch 1" > /dev/sweetctl`. A 150 ms buzz when touch is up (`wp210vib=0`: none).
- **Locking:** the touch bit-bang rewrites the whole DOUT word of GPIO 96-127, so it and the torch share `wp210_gpio_lock`.
- **EINT 135** is unmasked at start (if the GIC has INTID 291 off). The idle fallback read is 100 ms once EINT has fired.

### Sound and Wi-Fi inventory (2026-12-03)

- **Speaker:**
  - Awinic AW883xx smart amp on i2c6 @0x35 (dtbo `aw883xx@35`, mediatek,speaker_amp): reset GPIO 70, irq GPIO 18. Firmware `/vendor/firmware/aw883xx_acf.bin` (35656 B). Fed by AFE I2S3 out (`/sound`: mtk_spk_i2s_out 3, echo ref i2s_in 9).
  - AFE `mt6895-afe-pcm@1e100000` (0x2000, IRQ SPI 0x1a0), clocks APLL1/2, i2s0-9 m_sel, audio power domain.
  - MT6368 codec (`second_pmic@5/mt6368codec`) for earpiece, headset and mics.
  - Modules: snd-soc-mt6368.ko, mt6895-mt6368.ko, aw883xx_driver.ko.
  - iOS side: needs a CoreAudio-facing IOKit audio driver.
- **Wi-Fi:**
  - CONNAC "soc7_0" connsys. Modules: conninfra.ko, connfem.ko, wmt_chrdev_wifi_connac2.ko, wlan_drv_gen4m_6895.ko.
  - /vendor/firmware: WIFI_RAM_CODE_soc7_0_1b_1.bin / _1c_1.bin, soc7_0_ram_wmmcu_1b/1c_1_hdr.bin, soc7_0_ram_mcu_*_hdr.bin, BT soc7_0_ram_bt_*, conninfra.cfg.
  - super-vendor_a.img is ext4 and readable with debugfs.
- **0273 result (log c86444f3, 2026-12-03 20:56):**
  - `vib 500` buzzes; `torch 1` / `torch 0` switch the flashlight. The user confirmed both.
  - The boot buzz ran at ~5 s (VIBR enable 1, vsel 9) but was not noticed: too early and too short. Now 300 ms at 30 s (0274).

## 0274: speaker test tone (2026-12-03, xnu run 47181887894)

- **Sources:**
  - OnePlusOSS/android_kernel_5.10_oneplus_mt6895, sparse clone at /home/claude/oneplusoss/…: sound/soc/mediatek/mt6895, drivers/clk/mediatek/clk-mt6895*.c, drivers/soc/mediatek/mtk-scpsys-mt6895.c.
  - awinic-driver/aw883xx (vendor driver).
  - The ACF from super-vendor_a.img (debugfs: /firmware/aw883xx_acf.bin) holds 3 DDEs: monitor, profile 0 multibin, profile 10 multibin. Profile 0's register section is 46 regs ending SYSCTRL 0x4644 (DSPBY = 1: **DSP bypassed**, I2SEN, IPLL from BCK). I2SCTRL 0x04e8: Philips I2S, 32-bit, 64 fs, left channel, 48 kHz.
- **Chain:**
  - AFE memif DL1 (16-bit stereo 48 kHz) → AFE_CONN0 bit 5 / CONN1 bit 6 → I2S3 (AFE_I2S_CON3: I2S4_* fields; 48 kHz = rate index 10, FMT I2S, WLEN 32) on GPIO 21/22/24 mode 1 → AW88394 (I2C6 0x11281000 @0x35, reset GPIO 70, chip id read at runtime).
  - Power: SPM 0x1c001000, ADSP_INFRA ctl 0xe1c (bus prot: VLP 0x1c00c000 clr 0x218, INFRA_AO clr 0xc58 bit 8), AUDIO ctl 0xe14 (SRAM pdn bit 8, ack 12). Status = PWR_CON bits 31:30.
  - Clocks: audio_sel CLK_CFG_8[25:24] pdn 31 upd1 bit 4; aud_intbus CFG_9[1:0] pdn 7 upd1 bit 5; adsp_sel CFG_15 pdn 15 upd1 bit 30. HD mode only: aud_2 CFG_15[0] = APLL2 (upd1 29), aud_engen2 CFG_13[17:16] = 2 (APLL2/4, upd1 23), audio_h CFG_16[17:16] = 3 (upd2 4).
  - APLL2: apmixed 0x1000c000 CON0 0x33c / CON1 0x340 (pd [26:24], PCW_CHG bit 31) / CON2 0x344 pcw / CON4 0x34c pwr; tuner 0x044, AP_PLL_CON3 bit 5.
  - AFE gates: AUDIO_TOP_CON0 bit 2 afe, 9 24M, 18 APLL2 tuner; CON2 bits 9/10 I2S BCLKs.
  - SMC MTK_SIP_AUDIO_CONTROL 0xC2000517 ops 7 (DOMAIN_SIDEBANDS) and 1 (DRAM_REQUEST).
- **Interface:** `echo "tone 1 1500" > /dev/sweetctl` (1 = normal I2S clock, 2 = APLL2 low-jitter). Log checkpoints (sweet_log_kick + 400 ms) come before the power-domain and first-AFE steps, in case the bus hangs.
- **Wi-Fi sources:** Rohail33/Realking_xiaomi_xaga (Redmi K50i, MT6895) and MT6895-Mainline/linux carry gen4m with chips/soc7_0.
- **0274 result (log 6f1341d4, 2026-12-03 21:30): `tone 1` audible on the loudspeaker; boot buzz felt (30 s, Apple logo).**
  - Both power domains were already on (adsp_infra and audio `0xc000000d`): LK/ATF leaves them up.
  - SMC audio ops 7 and 1 returned -5; not needed.
  - DL1 moved 0x850 bytes in 10 ms (~48 kHz stereo 16-bit). I2C6 timing was already set (0x20), so nothing was copied.
  - **AW88394 id 0x2049 at 0x35**; SYSST 0x811 after power-up (PLL locked), 0x311 once on; SYSCTRL 0x4644, I2SCTRL 0x4e8.
  - `tone 2` (APLL2) not needed or run. The kernel speaker path works: AFE DL1 → I2S3 → AW88394 with profile 0 (DSP bypassed).
- **Next for sound:** iOS needs its own audio driver interface. First find what mediaserverd (iOS 16's audio daemon; no audiomxd in this build) looks for: 0275 adds `iolog NAME` to trace its IOKit lookups after a restart (`killall -9 mediaserverd`).

## Wi-Fi research (2026-12-03)

- **Sources:** XagaForge/android_kernel_xiaomi_mt6895 (Redmi K50i, MT6895). Sparse clone at /home/claude/xagaforge/…: drivers/misc/mediatek/connectivity/{conninfra, connfem, wlan (gen4m chips/soc7_0, adaptor), common}.
  - OnePlus tree: mtk-scpsys-mt6895.c (CONN domain), mt6363/mt6368 regulator drivers and headers.
- **WP210 kernel 5.10.236-android12-9 with CONFIG_DEBUG_FS=y** (regmap debugfs available for a later Android reference dump).
  - conninfra.ko is built with MTK_CONNINFRA_CLOCK_BUFFER_API_AVAILABLE=1, so CONN is powered through pm_runtime = scpsys (`[MT6895_POWER_DOMAIN_CONN]` ctl 0xE04, caps BYPASS_INIT_ON | IS_PWR_CON_ON).
  - Bus protection, released last to first with no ack: IFR 0xC48 bit 8, 0xC98 bit 0, 0xC58 bit 12, 0xC98 bit 1.
  - No scpsys clocks for CONN. Clock buffers are HW-controlled (srclken-rc), so no SW clkbuf.
- **DT consys@18000000:** reg list = conninfra's base index order (INFRACFG_AO, GPIO, IOCFG_RT 0x11c30000, IOCFG_RTT 0x11ea0000, 0x18000000 rgu_on, …, 0x18070000 semaphore, SPM, TOP_RGU).
  - emi-addr 0x8e500000 size 0x7e0000 (reserved-memory `consys_emi_reserved` 0x8e500000/0x800000, no-map).
  - wifi@18000000: memory-region = shared-dma-pool 0xbb000000/0x1400000, IRQs SPI 0x20a/0x219.
  - **XNU's RAM is 0x1c0000000-0x2c0000000 (wp210-bigfirst.adt), so both carve-outs are free to use as on Android.**
- **PMIC rails (checked against the WP210's own .ko):**
  - MT6363 (SPMI 4): VRFIO18 en 0x1bcd (bit 0 on, bit 1 LP), vsel 0x1f2c (0.6-2.1 V in 0.1 V steps; Android 1.7 V = 11). VCN13 en 0x1d07, vsel 0x1b3f (table 0.9/1.0/1.1/1.2/1.3/1.7/1.8/1.81 V; Android asks 1.35 V, which isn't in the table, so it keeps the default).
  - MT6368 (SPMI 5): VANT18 en 0x1c23 / vsel 0x1e09; VCN33_1 en 0x1cc0 / vsel 0x1db1; VCN33_2 en 0x1cce / vsel 0x1db5.
  - Clock type: MT6685 (SPMI 9) DCXO 0x7f4 bit 0 = 52 MHz co-clock.
- **Bring-up stages:**
  - A: conninfra power-up to the CONN_INFRA IP version 0x02050100 and the MT6637 A-die id over the RF SPI.
  - B: rest of the conninfra POS (A-die PART2, AFE patch / WBG cal, PLL, low power). Then the MCU ROM EMI image (`soc7_0_ram_wmmcu_1b_1_hdr.bin`) into EMI and `wf_pwr_on_consys_mcu`.
  - C: ROM patch and RAM code (`WIFI_RAM_CODE_soc7_0_1b_1.bin`) over the WFDMA firmware-download ring.
  - D: commands/events (MAC address, scan).
  - E: association + WPA2 + data path, exposed to iOS as an Ethernet-like interface.

## 0275: Wi-Fi stage A + IOKit trace switch (2026-12-03, xnu run 47188621549)

- **`wifi 1` (on demand, kernel thread):**
  1. Logs SPM/bus-protection/GPIO/clock state and the five LDOs.
  2. VRFIO18 1.7 V on and VCN13 on (normal mode).
  3. GPIO 165-175 to function 1 with driving and pull-ups.
  4. Checkpoint, then the scpsys CONN power-on and bus-protection release; topckgen CLK_CFG_20 = 1 (ap2conn_host_sel, bit 0; update 0x00c bit 18).
  5. Checkpoint, then the IP version at 0x18011000.
  6. EMI remap (0x1804b354 = 0x8e50, peripherals 0x1000/0x1e00/0x1000, SCPSYS SRAM 0x1c60); sysram 0x18050000 cleared (20 KiB); EMI path 0x04000000-0x43ffffff; D-die efuse to sysram SW CR; RGU_ON 0x50/0x54/0x70/0x74; wt_slp table.
  7. A-die: GPIO 173 to GPIO mode (low = 26 MHz), top clock (0x18003120 bit 0, wait bit 1 = 0), reset released (0x18001010 bit 0), semaphore 12 (read 0x18072030, release 0x18072230), SPI TOP read of 0x2c (0x18042050 = 0xb02c, trigger 0x54, data 0x58, busy STA bit 5); GPIO 173 back to function 1.
  - Log lines start `SWEET WIFI:`; success = `stage A done`.
- **`iolog NAME[,NAME]`:** sets the IOKit trace names at run time with a fresh 400-line budget (`SWEET IOLOG:` line).
- **0275 boot fell back to Android (2026-12-03 22:10):** the A/B tries had run out, not a 0275 fault.
  - misc + 2048 (`bootloader_control`, magic BCAB, CRC OK): slot a priority 0, tries 0; slot b priority 15, tries 1, successful.
  - The log pulled from Android ends with the 0274 boot (RTC 20:08 UTC): 0275 never started.
  - The last `fastboot set_active a` was the Dec 2 06:00 USB recovery. After it, 7 iOS boots (0268-0274) each took a try, because iOS never marks a boot successful.
  - Fixed with `fastboot set_active a` (boot_a already held the verified 0275).
  - misc command field holds a stale "bootonce-bootloader" (left alone).
- **0275 result (log 0ad1a512, RTC 20:24 UTC): Wi-Fi stage A worked first time.**
  - Before: SPM key 0x1 (no 0x0b16, so it was written), CONN_PWR_CON 0x12, all bus-protection EN 0, GPIO mode20 0x1100 / mode21 0, CLK_CFG_20 0x1020101, DCXO 0x7f4 = 0x2 (bit 0 clear = 26 MHz).
  - LDOs before: VRFIO18 off/vsel 0xc (1.8 V), VCN13 off/4 (1.3 V), VANT18 off/0xc (1.8 V), VCN33_1/2 off/0xd (3.3 V). After: VRFIO18 on/0xb (1.7 V), VCN13 on/4.
  - CONN on at once (PWR_CON 0xc000000d). Bus protection: RDY c50 0xfbf81080 → 0xfbf80080 (bit 12 off); c9c bit 0 off. CONN2AP RDY bits (c4c bit 8, c9c bit 1) stay 1 (ignored, as scpsys does).
  - **CONN_INFRA IP version 0x02050100** (0 retries). EMI remap 0x8e50, D-die efuse 0x10000.
  - **A-die id 0x66378a01 = MT6637 E2** (26 MHz, SPI STA 0, semaphore taken).
- **mediaserverd IOKit trace (log 17d9c8bc, `iolog mediaserverd` + `kill -9` of pid 27), 19 lines:**
  - IOServiceFirstPublish **IOAudio2Device** (the audio device class: IOAudio2Family, closed source) and **AppleAOPAudioController**.
  - Paths **IODeviceTree:/product** and **/product/audio**: none (our ADT has no /product).
  - IONameMatch **vibrator**: none. IONameMatch bluetooth: none.
  - Also: AppleEFINVRAM / IODTNVRAM none; USB audio-class interface match; IOUserAudioDriverUserClient; AppleKeyStore open OK; IOPMPowerSource = SweetBattery; IOPMrootDomain open OK; ApplePPM none.
  - **So iOS audio needs an IOAudio2Device-compatible service:** its user-client methods and shared ring/timestamp layout, plus probably /product/audio properties. That means reverse-engineering IOAudio2Family (kernelcache) and the HAL side (dyld cache).

## 0276: A/B slot bookkeeping (2026-12-03, xnu run 47198393932)

- `sweet_slot_update(mode)` (sweet_ufs.c): GPT "misc" on LUN 2, block 0; `bootloader_control` at +2048. Nothing changes unless magic 0x42414342, version 1, nb_slot 2 and CRC-32 (bitwise, checked against the real dump) are right.
  - Mode 1, on close of /dev/sweetboot_a after a validated write: slot a priority 15, tries 7, not successful; b lowered to 14 if at 15 (= update_engine's unbootable + set_active).
  - Mode 2, 90 s after boot (tsleep thread): slot a successful, tries 7.
  - Mode 0 at boot and for `slot` in /dev/sweetctl: log only. `slot 1` / `slot 2` force.
  - Each write: read-modify-write of block 0 only, bounded to misc (`ufs_write_blocks_in`), SYNCHRONIZE CACHE, read back and compare.
  - Log: `SWEET SLOT: ... -> ... (written and read back)`.

## 0277: Wi-Fi stage B, `wifi 2` (2026-12-03, xnu run 47202224003)

- `wifi 2` = Android's whole first conninfra power-on for Wi-Fi (consys_hw_pwr_on with on_radio = WIFI), in its order. Stage A steps 1-7, then:
  - **A-die, inside the RF-SPI semaphore:**
    - PART1: SPI 0x64 = 0x7700, 0xbc = 0x21; 0x1804200c &= ~0x80ff; 0x18040018 = 0x50305a00.
    - Efuse: EFUSE_CTRL 0x108 trigger, wait bit 30, valid = bit 29; RDATA 0x130-0x13c to sysram 0x18053804-10; thermal trims from word 1 (0x34 [15:12] ← [6:3] if bit 7; 0x38 [25:23] ← [2:0] if bit 7; 0x38 [27:26] ← [14:13] if bit 15).
    - PART2: 21 SPI writes; the two VCONST_BG writes only for E2 (0x8a01).
  - **wt_slp sleep mode 1:** 0x18003004 [4:0] = 6, plus the BG ADDR/ON/OFF table.
  - **AFE patch:** 0x18041040/44/100/24-34.
  - **WBG calibration:** pads high-Z over SPI 0x70; RC cal (DIG_EN_01 bit 0, 60 us); TX cal (DIG_EN_03 BPLL/WPLL up, DIG_EN_01 bits 21/20/19 for 800 us); TX_03 values; SPI 0x70 = 5.
  - **26 MHz PLL:** AFE 0xf4, 0x4, 0xc.
  - **Radio status:** sysram 0x18053834 bit 3 under semaphore 23.
  - **Low power:**
    - A-die WF XO buffer on (SPI 0xb04 = 0xfe000000, 0xb08 = 0xe0000000, with the top clock on/off around it).
    - srclken-rc CENTRAL_CFG1 (0x1c00d004 bit 0) picks the RC or the legacy oscillator branch.
    - RGU on/off pacing, EMI_CTL_0, bus DCM, bus access protector, bus timeouts, debug ctrl, bus PLL dividers, RF-SPI clock, sleep counter, coex clocks, bus clock to HW.
    - Command batch: 509 words from the source, the rest 0, into sysram 0x18050000, fetch start 0x18050200.
    - PWRCTRL0 bits 6 and 0 (HW sleep control).
  - **PMIC:** VANT18, VCN33_1, VCN33_2 software-on at the voltages found (1.8/3.3/3.3 V). Not done: the RC hand-off and the RT6160 buck-boost raise (I2C 0x75, Android sets 3.65 V while on, 3.45 V off).
  - **Check:** WAKEPU_TOP 0x180601a0 = 1, IP version, PWRCTRL1 0x18001210 bit 16 (command batch restore done), radio status read while awake, release.
- `wifi 1` = stage A only. Either command once per boot (EALREADY after).
- **0276 result (log eeec3484, RTC 21:04 UTC): the slot fix works.**
  - At boot: `misc block 0x8: last booted "_b"; a: priority 7, tries 5; b: priority 6, tries 1, successful`. LK's fastboot set_active uses priorities 7/6, not AOSP's 15/14, and it doesn't update slot_suffix.
  - At 90 s: `good boot: ... -> a: priority 7, tries 7, successful ... (written and read back)`. The manual `slot` command shows the same.
  - A benign `SWEET UFS: command 0x00 failed ... status 0x2` (TEST UNIT READY, unit attention) appears at boot.

## 0278: Wi-Fi stage C, `wifi 3` (2026-12-03, xnu run 47206357378)

- Stage B, then gen4m soc7_0 `wf_pwr_on_consys_mcu` (masks from include/chips/coda/soc7_0):
  1. WAKEPU_WF 0x180601a4 = 1, IP version + PWRCTRL1 bit 16.
  2. PTA clocks 0x18012064 = 0x01010101, 0x18012074 = 0x101.
  3. WM CPU reset 0x18000120 bit 0 = 0; WF sleep protect 0x18001440 bit 0 = 0.
  4. wfsys_top_on 0x18000010 = 0x5746 << 16 | bit 7.
  5. Wait 0x18060a10 bit 30, 0x18001444 bits 31/29 = 0, 0x184c300c bits 23/21 = 0, WFSYS IP version 0x184b0010 = 0x02040100.
  6. Bus hang 0x184f0440 ([7:0] = 3, bits 31/28); remap 0x18400120 = 0x810f0000; debug_ctrl_ao 0x18500000 (cken, timeout clear pulse, thres 0x04f5, en bits 4/3/2), 0x1850000c bit 8.
  7. **MCU ROM EMI image** `soc7_0_ram_wmmcu_1b_1_hdr.bin` (482264 bytes, sha256 2e335cdf…, date 20240715113752a, ALPS, hw/sw 0x108a, patch addr 0xf0380000): read by the kernel from /var/mobile/wifi/ (vnode_open + vn_rdwr); 48-byte header; image to EMI + 0x380000 (EMI mapped 0x8e500000/0x7e0000, aligned 32-bit stores); date code to EMI + 0x4954e0.
  8. Monitor flag 0x18060b00 bit 0, 0x18060b04 [4:0] = 0xc; WM CPU released; wait up to 1 s for 0x18060b10 == 0x1d1e (ROM idle loop); ROM code index 0x184c1604 logged; WAKEPU_WF released.
- `conninfra.cfg` on vendor: `co_clock_flag=1` (26 MHz co-clock, consistent).
- Firmware staged for the user: `soc7_0_ram_wmmcu_1b_1_hdr.bin`. Later: `WIFI_RAM_CODE_soc7_0_1b_1.bin` (1296716 bytes, sha256 cbb95fa8…). mt6895 `kalSetEmiMpuProtection` is a no-op; `kalSetDrvEmiMpuProtection` (EMI MPU region 18 for the Wi-Fi DMA pool 0xbb000000) will matter for WFDMA.
- **0277 result (log bee6f799, RTC 21:32 UTC): Wi-Fi stage B worked end to end.**
  - Slot at boot: a priority 15, tries 6 (the install hook set 15/7, one boot used). The log was pulled at 85 s, before the 90 s good-boot mark.
  - CONN domain **already on** (0xc000000d) from 0275's `wifi 1`: warm reboots keep the SPM state. The LDOs had been reset to off.
  - IP version OK; A-die 0x66378a01; **efuse valid** (ctrl 0x2000003b): 0x9c000000 0x00ba00c4 0x0000d8f1 0x6e6e7b7b.
  - WBG calibration and low-power settings went through: **srclken-rc on, so the RC oscillator branch**; command batch 512 words (509 + 3 zero padding); RF-SPI errors 0.
  - VANT18 / VCN33_1 / VCN33_2 on (0xc / 0xd / 0xd).
  - **Wake-up check:** IP version OK, PWRCTRL1 0x10002 (bit 16 = command batch restore done), radio status 0x8 (Wi-Fi). `stage B done`.
- 0278 (stage C) built: run 47206357378.
- **0278 result (log 3be28c14, RTC 23:51 local): Wi-Fi stage C worked.**
  - wfsys on: PWR_STATES 0xfd09f6f0 (reset released), WF_SLP_STATUS protect off; WFDMA sleep protect 0x3a07 off; WFSYS IP version 0x2040100.
  - MCU ROM image copied to EMI + 0x380000: first word 0x23d047, reads back.
  - **WM MCU at the ROM idle loop (0x1d1e) after 74 ms.**

## 0279: Wi-Fi stage D, `wifi 4` (2026-12-04, xnu run 47215509489)

Research (gen4m soc7_0, AXI HIF, Makefile flags for soc7_0: HE160, CONNINFRA, DYN_MEMORY_MAP=1, POWER_ON_DOWNLOAD_EMI_ROM_PATCH=1, PRE_ON_PHY_ACTION=1, TRI_TX_RING=0):
- **RAM code** `WIFI_RAM_CODE_soc7_0_1b_1.bin` tailer (TAILER_COMMON_FORMAT_T, 36 bytes, last; 40-byte TAILER_REGION_FORMAT_T per region before it): chip 18, ECO 0, 6 regions, format 2 flag 1, built 20240715113841.
  - 0: 0x00904000, 4880 bytes, features 0 (remap window). 1: 0x02201c00, 192 bytes, 0. 2: 0x00404000, 31904 bytes, 0 (MCU sysram).
  - 3: 0xf04ad400, 781616 bytes, EMI. 4: 0xf05f2400, 193840 bytes, EMI. 5: addr 0, 283904 bytes, NOT_DL|EMI (skipped).
  - No RAM-entry flag, so the start command has override 0.
- **Download path (wlanConnacFormatDownload, DYN_MEMORY_MAP):** EMI regions copied to EMI + (addr & 0xffffff); the rest written through AP2WF remap 1 (0x18400120 = address, data at 0x18500000, bus2chip 0x7c500000) with no DMA; then INIT_CMD_ID_DYN_MEM_MAP_FW_FINISH (0x41) {override, address} and its INIT event.
  - The PDA FWDL ring and PDA_CONFG bit 31 are only used for encrypted regions.
  - downloadPatch NULL. Power-on download = MCU ROM EMI only.
- **wlanDownloadFW extras:** LOG_TIME_SYNC (chip-config init command, optional, skipped); phyAction = wlanPhyAction (calibration request + NVRAM ePA/eLNA + connfem TLVs, magic 0x556789AA; **skipped in the first try**); coexpccifon = 0x10001bf0 = BITS(16,18).
- **Driver own:** LPCTL 0x18060010: write BIT(1) (HOST_CLR_OWN), poll BIT(2) (OWNER_STATE_SYNC) = 0, ~2 s timeout. asicConnac2xCapInit (AXI): 0x18060018 = 1, MCU2HOST SW int mask 0x180241f4 = 0xffff.
- **WFDMA host DMA0** 0x18024000: INT_STA +0x200, GLO_CFG +0x208, RST_DTX +0x20c, INT_ENA_SET/CLR +0x228/+0x22c, RST_DRX +0x280, RX_PRI_SEL +0x298, TX ring n +0x300+0x10n, RX ring n +0x500+0x10n, TX ext +0x600+4n, RX ext +0x680+4n, PDA_CONFG +0x80c.
  - Rings: TX 0/1/2 (data), 15 (command), 16 (FWDL); RX 0 (band0 data), 1 (band1 data), 2 (events, sw ring 1), 3 (TX done).
  - Android sizes: TX 1024, RX0 1024, RX1 128, RX buffer 3840. We use TX 128, RX 32, RX buffer 3840 in 4 KiB slots.
  - Init order: control off (bits 0/2/15/21/27/28), wait idle, reset indexes, interrupt mask off; rings (base, CPU index 0 or size-1, count, ext 4); manual prefetch (chain off; ext = 4 + n*0x400000 over RX 0-7, TX 0-2, 15-16, 8-10, 14; RX_PRI_SEL |= 0xf0; reset indexes); control on (burst 3, bits 6/12/15/21/28/30); DMA on (bits 0/2/10/26).
  - Descriptors: W0 pointer, W1 SDLen1[13:0] LS1 14 burst 15 SDLen0[29:16] LS0 30 DMADONE 31, W2 pointer 1 (RX: high address bits), W3 (TX: ext addresses).
  - Commands are one segment (LS0, DMADONE 0), CPU index +1. Events: next entry DMADONE, length in SDLen0, then reset and CPU index = entry.
- **Packets:** TXD DW0 = length | 2 << 23 (command), DW1 = 1 << 16 (header format command), Q_IDX and PQ_ID 0.
  - INIT: bytes 32 u2TxByteCount = len - 32, 36 CID, 37 0xa0, 39 seq, payload at 64.
  - Firmware command (CONNAC2X_WIFI_CMD): 32 u2Length, 36 CID, 37 0xa0, 38 set/query, 39 seq, 41 ext CID, 42 S2D index, payload at 64.
  - Events: 24-byte RXD. INIT_WIFI_EVENT (EID at +4, seq +5) + {status, CID}. WIFI_EVENT (EID +4, seq +5, 12-byte header). RXD DW0 bits 31:16 & 0x380f = 0x3800 for events.
- **Ready:** 0x180600f0 bits 1:0 = 3 (WIFI_FUNC_NO_CR4_READY_BITS), 5 s in Android.
- **NIC capability:** CMD_ID_GET_NIC_CAPABILITY_V2 0x8a (query), event 0xec: u16 count, then {u32 tag, u32 length, body}. Tag 7 = MAC address, 6 = SW version (u16 version, u16 build, branch[4], date[16]), 5 = HW version, 0x14 = A-die.
- **DMA memory:** the Wi-Fi shared-dma-pool 0xbb000000 (first 2 MiB used), mapped uncached with ml_io_map; 32-bit accesses only. EMI MPU region 18 (AP + CONN only) is a restriction Android adds; it is not configured here.

Implementation: `wf_fw_on()` in sweet_keys.c after stages A-C (`wf_mcu_on(1)` keeps WAKEPU_WF set). Checkpoints (log flush + 400 ms) before driver own, WFDMA init, the RAM code writes, the start command, the ready wait and the NIC query. Diagnostics on failure: WFDMA registers (all RX indexes), MCU PC/LP samples (0x18023610/0x18023608), monitor, ready word, LPCTL. The remap window granularity is cross-checked through region 2, which is in MCU sysram, via the static map 0x18480000.
- **0279 first run (log 116624b0, boot 21:39 UTC 2026-12-03):** stages A-C fine again (WM MCU ROM idle after 76 ms; CONN power-on, A-die 0x66378a01, efuse valid, RF-SPI errors 0, wake-up OK). **Stage D stopped at the file read: error 2 (ENOENT) for /private/var/mobile/wifi/WIFI_RAM_CODE_soc7_0_1b_1.bin**, so the firmware file wasn't on the phone under that name; nothing past the file read ran (no driver own, WFDMA untouched). The good-boot slot mark at 90 s was written. Next: copy the file with an explicit destination name, reboot (a second `wifi N` in the same boot returns EALREADY), run `wifi 4` again. No new kernel needed.
- **0279 second run (log 956e779a):** everything through the firmware worked. Driver own 2 ms; WFDMA init OK (GLO_CFG 0x5430bc75, RX CPU indexes kept at 31 after the reset); all 5 regions written and read back (the static map shows the remap window honours the low address bits); DYN_MEM_MAP_FW_FINISH result status 0; **ready word 0x3 at once**. The NIC capability query was taken by the DMA, but the loop gave up after 16 events, all EVENT_ID_SLEEPY_INFO (0x07, payload 1, FW sequence 0..15).
## 0280: skip sleepy notifications (xnu run 47276883375)
- `wf_wait_event(eid, seq, ms)`: like wlanQueryNicCapabilityV2 it skips other events; sleepy ones are counted. 5 s for the NIC capability; at the end LPCTL HOST_SET_OWN (bit 0) gives the own back.
- **Result (log e6cffdee): stage D done.** Start result after 172 ms. NIC capability event (596 bytes, 24 tags) 3 ms after the query, behind 20 queued sleepy notifications. Own back: LPCTL 0x4 at once.
  - Tags: 0 TX resource; 4; 5 HW version (zeros); 6 SW version (zeros); **7 MAC address 00:00:00:00:00:00**; 8-0xe PHY/MAC/frame-buffer/beamform/location/MU-MIMO/buffer-mode; 0x10, 0x11, 0x12; 0x14 A-die 0x8a016637 (matches the stage B id); 0x15; 0x18 6G; 0x19 host status EMI offset 0x7077c000; 0x1a fast path; 0x1b PSE RX quota; 0x1c LLS EMI offset 0xf06330d0; 0x1d CASAN load type; 0x1e.
  - A zero MAC is normal on MTK phones: nicCfgChipCapMacAddr sets fgIsEmbbededMacAddrValid = FALSE and the driver uses the NVRAM MAC (WIFI_CFG_PARAM_STRUCT offset 4, file /mnt/vendor/nvdata/APCFG/APRDEB/WIFI).
- Next (stage E): the NVRAM file (MAC, efuse buffer mode / RF data), basic config, then a scan.

## 0281: Wi-Fi stage E, `wifi 5` (2026-12-04, xnu run 47281698898)
- **WIFI NVRAM** (Android /mnt/vendor/nvdata/APCFG/APRDEB/WIFI, 6146 bytes, put at /var/mobile/wifi/WIFI_NVRAM): version 0x7/0x12, **MAC 30:56:84:4f:b7:5a**, country 00 00, 5 GHz supported.
  - Tags from 0x100 ({id, u16 length}): 0 control (3 bytes), 1 2.4 GHz power (110), 2 5 GHz power (154), 0x10 (154), 3/4/0xc/0xe (225 each), 5/6/0xd/0xf (293 each), 0x11-0x14 (402 each), 7 2.4G common (50), 8 5G common (64), 9 system (88), 0xa (64), 0xb (30), 0x15 (64).
  - The tags end at 0x12af; bytes 0x1800-0x1801 = aa 24.
- **Android's order after the NIC capability:** wlanUpdateBasicConfig (CMD_ID_BASIC_CONFIG 0x02, 12 bytes, all zero: assert path WIFI 0, level ERROR 0, no checksum offload); wlanUpdateNetworkAddress (the NVRAM MAC when the embedded one is zero; no command); wlanOnPostFirmwareReady -> nicInitMGMT, then wlanLoadManufactureData:
  - rlmDomainSendCmd. Single-SKU build, so CMD_ID_SET_DOMAIN_INFO 0x0f in the V2 form: u32 country (alpha2, little-endian; WW = "00"), 2.4/5/6 GHz bandwidth modes (0 = 20/40), pad, then counts 2g/5g/6g + pad, then {u16 channel, pad, u32 ieee80211 channel flags: NO_IR 2, RADAR 8}. Followed by the power-limit command, skipped here.
  - NVRAM in fragments (is_support_nvram_fragment): CMD_ID_SET_NVRAM_SETTINGS 0x48 with a zero-padded 1500-byte CMD_NVRAM_FRAGMENT: first the header plus the first tag ([0, 262)), then one tag each, until a 0/0/0 tag header. 22 commands for this file.
- **Scan (AIS):** nicActivateNetwork = CMD_ID_BSS_ACTIVATE_CTRL 0x11 {BSS 0, active 1, network type AIS 0, own MAC index 0, MAC, BMC WTBL index 4 (secPrivacySeekForBcEntry: first free from 4), reserved}.
  - Then CMD_ID_SCAN_REQ_V2 0x03: 1188 bytes, natural alignment. Offsets: seq 0, BSS 1, type 2 (1 active), SSID type 3 (1 wildcard), SSID num 4, func mask 6 (2 = DBDC scan off), version 7 (= 1), SSIDs 8, probe delay 152, dwell 154, timeout 156, channel type 158 (0 full), channel num 159, list 160, IE len 224, IE 226, ext num 826/827, min dwell 828, ext list 830, ext SSIDs 896, BSSID 1112 (ff = any), random MAC 1118.
  - Result: EVENT_ID_SCAN_DONE 0x0d (seq @36, complete channel count @40, state @41, beacon count u32 @44).
- **RX frames (connac2 RXD, 24 bytes):** DW0 [15:0] bytes, [31:27] type (2 RX data, 7 SW: [31:16] & 0x380f = 0x3800 event, 0x3801 frame). DW1 [9:0] WLAN index, [15:11] groups (bit 0 group 1, 1 group 2, 2 group 3, 3 group 4, 4 group 5). DW2 [12:8] header length/2, 13 header translated, [15:14] header offset/2. DW3 [15:8] channel.
  - Groups follow in the order 4 (16 bytes), 1 (16), 2 (8), 3 (8, P-RXV), 5 (72, C-RXV).
  - RCPI0/1 = group 3 word 1 bits 7:0 / 15:8 (255 = none). dBm = min(RCPI, 220)/2 - 110.
- Implementation: `wf_scan()`. Stage D keeps driver own when E follows; `wf_send_cmd` uses a 2 KiB static buffer; `wf_ring_recv(ring, ...)` covers any RX ring; `wf_drain_events` is time-bounded (the firmware keeps sending sleepy notifications). Beacons and probe responses go into a 48-entry table (BSSID, SSID, channel from the DS IE, best RSSI, privacy, RSN), logged strongest first. Own back at the end.
- **0281 first boot:** the image built as "0281" held an older kernel (stale zip), so `wifi 5` got EINVAL with no log line; dash prints any refused write as "I/O error". Fixed by re-downloading.
- **0281 result (log 8f1bdcf4):** stages A-D as before (NIC capability again, MAC 0). Stage E: NVRAM read (MAC 30:56:84:4f:b7:5a); basic config (0x02, index 2) and domain V2 (0x0f, index 3) taken; NVRAM fragments 1-2 (indexes 4-5) taken; **fragment 3 (index 6, tag 0x02) NOT taken within 1 s**.
  - WFDMA at the stall: GLO_CFG 0x5430bc75 (TX not busy), INT_STA 0x8000004, TX15 cpu 7 / dma 6, RX2 cpu 21 / dma 24 (2 events unread).
  - Reading: the firmware stopped taking commands (its command buffers full: busy, or crashed on basic config, domain or NVRAM), not a malformed packet. Struct layouts re-checked against gen4m: basic config 12 bytes, domain V2 12 + 8n, NVRAM fragment 1500 (the FW WFDMA buffer is 1600), BSS activate 12.
## 0282: stage E diagnostics (xnu run 47295882337)
- Command DMA wait raised to 5 s, and the take time is logged when slow. Every stage E command goes through `wf_e_cmd`: events read for 200 ms after basic config, domain and activation, 20 ms after each NVRAM fragment, all dumped. On a stall: MCU PC/LP before and after, plus up to 16 pending events. MCU state and events are also logged before stage E.
- `wifi 6` skips the domain, `wifi 7` the NVRAM, `wifi 8` both (bisection by reboot, no rebuild).
- **0282 result (log 0e742132, `wifi 5`): the firmware crashed on the domain command.**
  - Before stage E: MCU PC 0x901416, LP 0x90140c (RAM-code idle loop), sleepy notifications flowing.
  - After basic config: still 2 sleepy notifications. After domain V2 (index 3): nothing more. NVRAM 1-2 went into firmware buffers; NVRAM 3 not taken in 5 s.
  - At the stall: **PC = LP = 0xf038181c** (EMI + 0x38181c, inside the MCU ROM EMI image), constant, so a crash loop. No assert event on the ring.
- **Cause:** Android picks the V2 domain only when the NIC capability carries TAG_CAP_SINGLE_SKU (3): nicCfgChipCapSingleSku -> rlmDomainExtractSingleSkuInfoFromFirmware sets g_mtk_regd_control.en. This firmware sends no tag 3, so Android sends V1: rlmDomainSendCmd = rlmDomainSendPassiveScanInfoCmd + rlmDomainSendDomainInfoCmd (+ rlmDomainSendPwrLimitCmd, skipped).
  - V1 CMD_SET_DOMAIN_INFO = u16 country, u16 IsSetPassiveScan, CMD_SUBBAND_INFO[MAX_SUBBAND_NUM = 7 with CFG_SUPPORT_WIFI_6G (soc7_0 sets CONFIG_MTK_WIFI_6G_SUPPORT=y)] {reg class, band (1 2.4G, 2 5G, 3 6G), span (1 = 5 MHz, 4 = 20 MHz), first, count, 3 reserved}, 2.4G bandwidth, 5G bandwidth (0 = 20/40; Sta2gBw default 40 MHz), 2 reserved = 64 bytes.
  - Country = NVRAM aucCountryCode (0), so the default entries: passive arSupportedRegDomains_Passive[1] = {81,2G4,5,1,0} {82,2G4,5,14,0} {115,5G,20,36,0} {118,5G,20,52,4} {121,5G,20,100,12} {125,5G,20,149,0} {131,6G,20,1,0}; domain = last arSupportedRegDomains entry = {81,2G4,5,1,13} {115,5G,20,36,4} {118,5G,20,52,4} {121,5G,20,100,12} {125,5G,20,149,5} {131,6G,20,1,59} {0}.
## 0283: V1 domain (xnu run 47322012132)
- Two 64-byte CMD_ID_SET_DOMAIN_INFO as above. Scan-done wait raised to 40 s (the default domain includes 59 6 GHz channels).
- **0282 `wifi 6` (domain skipped; log deecb24b): everything else works, but the radio hears nothing.**
  - Basic config, NVRAM (22 commands, tags end at 0x12af), BSS activation and SCAN_REQ_V2 were all taken.
  - EVENT_SCAN_DONE after 2523 ms: 56 channels, state 7, **0 beacons** (the firmware's own count). Host saw 0 frames (RX rings 0 0 3 0: only events).
  - So the radio receives nothing.
- **Missing step found: the pre-on PHY action.**
  - soc7_0 with conninfra builds CFG_SUPPORT_PRE_ON_PHY_ACTION=1. wlanDownloadFW calls fw_dl_ops->phyAction = wlanPhyAction after the time sync and before coexpccifon and the RAM download.
  - With no backup it sends wlanSendPhyAction(TAG_CAL, FORCE_CAL_REQ).
  - Android's boot pre-cal (conninfra callbacks) does wlanPreCalPwrOn: TAG_NVRAM, 3 TLVs. Then wlanPreCal: FORCE_CAL, 4 TLVs, and backs up the calibration from EMI. Later Wi-Fi ons send USE_BACKUP_REQ.
  - soc7_0 has downloadBufferBin = NULL (no efuse buffer-mode command) and no coantVFE28En.
- **PHY action format (chips/common/pre_cal.c, nic_init_cmd_event.h):**
  - INIT_CMD_ID_PHY_ACTION = 8. Header {u32 magic 0x556789AA, u8 tag count, u8 version 1, u16 length}. TLVs {u16 tag, u16 length}.
  - Tags: NVRAM 0, CAL 1, COM_FEM 2, LAA 3. CAL = {u8 cmd (1 force, 2 use backup), 3 reserved}.
  - NVRAM data (wlanGetEpaElnaFromNvram): TLVs 7..9 with headers, from tag 7 to tag 10, plus the tag 21 TLV, padded to 4, max 512. This NVRAM gives 211 + 67 = 278 → 280 bytes.
  - COM_FEM = {u32 fem id, connfem_epaelna_pin_info {u32 count, 32 × {antsel, fem, polarity}}} = 104 bytes.
  - LAA = {u32 chip_id, u32 count, 8 × {u16 gpio, u8 wf_mode, u8 md_mode}} = 40 bytes.
  - Response INIT_EVENT_ID_PHY_ACTION = 5: header, CAL TLV, {u8 event (0x81 force / 0x82 backup), u8 status (0 ok, 1 fail, 2 recal, 3 ePA/eLNA), 2 reserved, u32 EMI address, u32 length, u32 temperature}. 5 s timeout.
- **FEM:** the live DT connfem@18000000 has 13 part pairs (nofem, wlan7207h/c, wlan7205c, qm42195/qm45197) and **no hwid node**. Stock connfem.ko is loaded without epa_elna_hwid. So hwid 0 → parts nofem/nofem → FEM id 0, no pins. The NVRAM tags 7-9/21 are mostly zero (no ePA/eLNA).
  - Stock wlan_drv_gen4m_6895.ko has the same wlanSendPhyAction (LAA tag included).
- **EVENT_SCAN_DONE layout (wsys_cmd_handler_fw.h, 64-channel arrays):**
  - Header: seq 0, sparse 1-3, done count 4, state 5, version 6, beacons u32 8, PNO 12, listed 16.
  - Arrays: channel 20, idle u16 84, B&P 212, MDRDY 276.
  - Then: 2.4G beacons 340, 5G beacons 344, scan time u16 348.
## 0284: PHY action + scan-done details (xnu run 47324002006; 0283 built ok in 47322012132, but is superseded)
- wf_fw_on reads WIFI_NVRAM. After the WFDMA init, wf_phy_action sends INIT 8 (452-byte payload, 516-byte packet; wf_send_init_cmd buffer is now 2 KiB) and waits 8 s for INIT event 5. It logs the result, the EMI calibration address and the first words. The download continues either way.
- wf_scan_done_log prints the per-channel channel:idle/beacons/MDRDY/time.
- `wifi 9-12` = 5-8 without the PHY action (wf_var bit 2).
- **0284 `wifi 5` (log 614de18c): SCAN WORKS, 23 networks.**
  - PHY action event 5 after 2072 ms: event 0x81, status 0. Calibration at EMI 0xf03f5d48, 176128 bytes, temperature 0.
  - Firmware start result after 41 ms (was 172).
  - V1 domain: both 64-byte commands taken, no crash.
  - Scan done after 2356 ms: 53 channels (2.4 GHz 1-13, 5 GHz 36-165, 6 GHz reported as 182..238 = 181 + ch 1..57), 38 beacons, MDRDY 667.
  - Host parsed 40 beacons/probe responses → 23 BSS. Strongest: deco13 -53 dBm ch 2 (also ch 40), ElAl13, Samsung Microwave. RX ring 2 carries frames and events.
## 0285: stage F, join (`wifi 13` = wifi 5 + variant bit 3; xnu run 47330016447)
- Reads /var/mobile/wifi/wifi.conf: line 1 SSID, line 2 WPA2 password. The password is never logged, only its length. Picks the strongest BSS with that SSID; needs RSN with PSK + CCMP pairwise, group CCMP/TKIP, no MFPR.
- Sequence (gen4m AIS/SAA):
  1. CMD 0x0a RX filter {0x0b}.
  2. CMD 0x13 STA record (200 bytes): idx 0, type 0x41, BSSID, listen 10, PHY BG/A (legacy, no HT/QoS), rate bitmaps, RCPI, WTBL 5, BMC 0xff, RTS legacy 3, lowest basic rate code (1M 0x00 / 6M 0x4b), A-MPDU 1/1, BA 64/64, A-MSDU-in-A-MPDU 1/1, state 0.
  3. CMD 0x1c channel privilege (24 bytes): token 1, channel, band 1/2, type JOIN 0, DBDC auto 4, 4000 ms. Then EVENT 0x10 status 0.
  4. Auth seq 1 then assoc request (SSID, AP's rates, RSN v1 group/CCMP/PSK caps 0, cap ESS|privacy|short preamble/slot as the AP). Both are mgmt frames on TX15.
     - TXD: DW0 len | 16<<16 | PKT_FT 2<<23 | Q_IDX MCU_Q1 1<<25.
     - DW1 WTBL 5 | VTA | hdr 12 words <<11 | HF 2<<16 | long.
     - DW2 subtype | type<<4 | lifetime 30<<16 | fixed rate bit31.
     - DW3 30 tries <<11. DW5 PID | TXS_TO_MCU bit9. DW6 rate<<16. DW7 subtype<<16 | type<<20.
     - TX status comes as EVENT 0x0f.
  5. On success: CMD 0x12 BSS info (116 bytes: connected 0, infra 0, SSID, BSSID, rates, STA rec 0, rate code, non-HT basic PHY, auth 7 WPA2_PSK, enc 6 CCMP, PHY, BMC 4, RLM band/ch/short preamble/slot/basic@86/nss 1/1 @88-89, DBDC 4, nss 1).
  6. CMD 0x13 state 2 (STA_STATE_3) with AID, need-resp 1. Channel abort (action 1).
  7. Pump 5 s logging EAPOL (802.3-translated or 802.11 + LLC/SNAP), then deauth reason 3.
- Offsets come from /tmp/gstruct (extracted wsys_cmd_handler_fw.h structs, compiled with 11AX=1, 11BE=0): CMD_SET_BSS_INFO 116, RLM at 68; CMD_UPDATE_STA_RECORD 200; CMD_CH_PRIVILEGE 24; EVENT_CH_PRIVILEGE status at 2, grant ms at 12; EVENT_TX_DONE {PID, status, SN, WTBL, tries, rate}; CMD_802_11_KEY 64.
## 0286: WPA2-PSK handshake (xnu run 47332680453)
- PMK = PBKDF2-SHA1(password, SSID, 4096, 32), computed before the join; the password is zeroed after.
- Handshake: msg 1 → PTK (PRF-384, "Pairwise key expansion") → msg 2 (key info 0x010a, SNonce, the association's RSN element, MIC).
- Msg 3 checks: MIC, ANonce, info 0x1c8, encrypted key data unwrapped with the KEK, GTK KDE 00-0f-ac-01. Then msg 4 (0x030a).
- Keys via CMD 0x07 CMD_802_11_KEY (64 bytes): add 1, txkey/pairwise 1/1 or 0/0, peer = BSSID, alg 4 CCMP, key id, len, WTBL (PTK 5, GTK 4 = the BSS broadcast entry, as secPrivacySeekForBcEntry finds it), key material @16, RSC @48.
- EAPOL frames go on TX15 with the security-frame TXD (nic_txd_v2_compose_security_frame): DW0 len | etype offset 10<<16 | PKT_FT 2 | Q MCU1; DW1 WTBL 5 | Ethernet II bit15 | long; DW2 lifetime | fixed rate; DW6 BSS lowest basic rate.
- Crypto (SHA-1, HMAC, PBKDF2, PRF, AES-128 decrypt, RFC 3394 unwrap) and the handshake were tested in /tmp/p286 against RFC 2202, 802.11i H.3/H.4, FIPS-197 and RFC 3394 vectors, and against an independent Python authenticator (hashlib + cryptography aes_key_wrap): PTK, MICs, GTK and RSC all match; a tampered msg 3 gives a MIC failure.
- **0286 `wifi 13` (log 059759e4): CONNECTED to deco13 with WPA2.** 4-way handshake complete, PTK and GTK installed, 50 decrypted broadcast/multicast frames received in the 15 s watch, every TX acknowledged; then deauth (reason 3) as planned.
## Plan: iOS integration (reuse the Pixel's)
- The repo already has a full iOS Wi-Fi face from the Pixel 1 (README: the Settings Wi-Fi page lists networks, joins WPA2, DHCP, Safari): iokit/Kernel/arm/SailfishWLAN.cpp and bsd/dev/sailfish_wlan.c.
  - SailfishWLAN.cpp: IOEthernetController subclass named IO80211Controller, IO80211Interface (IO80211InterfaceRole Infrastructure, Wi-Fi subtype, 802.11 media); events via kev_post_msg class 6 subclass 1; start() gated by boot-arg sailfishwlan=1.
  - sailfish_wlan.c: sailfish_wlan_a80211 (SIOCGA80211/SIOCSA80211: SSID, BSSID, SCAN_REQ/RESULT 1164-byte records, ASSOCIATE with passphrase (cipher 10) or PMK (cipher 6), STATE, RSSI…); sailfish_wlan_output (mbuf queue); wl_if_input → sailfish_wlan_iokit_input; wl_4way, wl_rekey.
- For the WP210:
  - Factor the a80211 handler and the mbuf queue to call a chip backend; start SailfishWLAN on the WP210 without a boot-arg (args-fbbuf1 is full).
  - Data path: RX 802.3 (header-translated) → mbuf → inputPacket; TX at first through TX15 as 802.3 frames with the security-frame TXD (later TX ring 0 + TXP).
- **0285 `wifi 13` (log ab2803cc, 2026-12-06):** stages A-E as before; scan complete with 42 BSS (deco13 -56 dBm ch 2). Stage F was skipped: "no /private/var/mobile/wifi/wifi.conf" (wf_file_read failed, error code not printed; the file was most likely never created). Next: create the file and test 0286 (join + WPA2) directly.
## 0287: Wi-Fi for iOS, `wifi 21` (xnu run 47617186948; 47616778389 and 47617001522 were cancelled to add the address report and frame log)
- `wifi 21` = wifi 5 + variant bit 4 (stage limit raised to 36; 21-36 = 5-20 + iOS mode). After stage E the thread never returns and keeps driver own (no own back).
- SailfishWLAN.cpp: start() also runs with `wp210keys` (no boot-arg needed, args-fbbuf1 is full) and does not hold IOKit busy on the WP210 (it attaches late, by hand).
- sailfish_wlan.c: sailfish_wlan_output and sailfish_wlan_a80211 hand off to wp210_wlan_output / wp210_wlan_a80211 while `wp210_wlan_active`.
- sweet_keys.c, iOS section (port of wl_run / wl_requests / sailfish_wlan_a80211):
  - wf_ios: locks, attach with the NVRAM MAC, SCAN_DONE (stage E's table), auto-join wifi.conf, then a loop: TX queue (128 mbufs) → wf_send_data; RX rings 0-3 → wf_ios_rx (beacons/probe responses → BSS table + the AP's RSSI/beacon count; rest → wf_join_rx, which forwards data to iOS when up); EAPOL while up → wf_ios_eapol; AP deauth → link down, wf_leave, rejoin with backoff 1 s … 30 s; wifid requests; scans (TX and EAPOL still served during the scan); status line every 30 s; idle wait 1 ms.
  - Data TX: 802.3 on TX15, TXD as EAPOL but protected (DW3 bit 1), 15 tries, no fixed rate (firmware rate from the STA record), TX status for the first 8 frames (PID 100+).
  - Data RX: header-translated 802.3 as is; 802.11 + LLC/SNAP converted; frames with our own SA (AP echoes) dropped.
  - Group key renewal: MIC (KCK), replay counter newer than the last, AES unwrap (KEK), GTK KDE → msg 2 0x0302 protected → GTK on WTBL 4. Pairwise msg 1 while up → wf_handshake again (EAPOL protected). Tested in /tmp/p287/t against the Python AP (MIC, replay, GTK, RSC; stale/forged/badly wrapped rejected).
  - wf_join_ex(ssid, PMK, BSSID hint, keep): rescans once if the network is not in the table; result 1 / 21 (have PTK and MIC failure or no msg 3) / 2; failures clean up (deauth if authenticated, BSS info disconnected, CMD 0x14 remove STA record). wf_join = the `wifi 13` test.
  - Apple80211: as the Pixel's; CURRENT_NETWORK from a copy of the joined BSS; scan records carry the beacon's elements (whole elements, ≤1024 bytes); hidden networks left out; one request at a time (mutex). A join to the network already joined (same SSID + PMK) answers 1 without reconnecting.
- The interface as configd set it up is logged when it changes (checked every 2 s) and in every status line: "iOS interface: en0 up, IPv4 a.b.c.d" (SailfishWLAN::name + ifnet_find_by_name / ifnet_get_address_list_family). The phone has no ifconfig, so this is the DHCP check.
- The first 12 frames each way are logged ("to the AP: frame N" / "to iOS: frame N": length, Ethernet type, MACs; IPv4 addresses, protocol, TCP/UDP ports), so DHCP (UDP 68 -> 67 and back) shows in the log.
- Expected log lines: "iOS interface attached", "join from wifi.conf: CONNECTED", "link UP for iOS", then "Apple80211 get/set …" from wifid, "run N s: connected … to the AP X frames … to iOS Y frames".
- Open risks: configd may not configure a late en0; wifid may power-cycle or disassociate; scans pause nothing now but take the radio off-channel.
- **0287 `wifi 21` (log 461d83e3, 2026-12-06 08:37): radio fine, but iOS showed Wi-Fi off and the toggle did nothing.**
  - Kernel side worked: SailfishWLAN started at boot (wp210keys), en0 attached with MAC 30:56:84:4f:b7:5a, join from wifi.conf CONNECTED (deco13 ch 2, -55 dBm, WPA2, keys installed), link up; 509 beacons from the AP in 60 s (RSSI -61..-63), 90 frames to iOS (ARP, SSDP/WS-Discovery 3702, IPv6 multicast, a 1905.1 frame from the Deco).
  - But en0 stayed down with no IPv4 address, 0 frames to the AP, and **not one Apple80211 request**: only configd's SIOCSIFFLAGS once and SIOCGIFMEDIA, then `exec addNetworkInterface`.
  - **Cause: wifid never ran.** It is missing from the boot's exec list (~200 daemons, locationd and bluetoothuserd among them). mkadt.py: "launchd starts wifid only if the tree has a node named wlan", and that node was only made for --pixel1.
  - One firmware event 0x13 (EVENT_ID_BSS_BEACON_TIMEOUT) ~30 s after the join, reason 6 = BEACON_TIMEOUT_REASON_CONNECTION_FAIL. gen4m ignores it while RX continues (nicBeaconTimeoutFilterPolicy, "RX in the past duration"); here beacons and data kept coming, so ignored. Watch it once TX runs.
  - Firmware debug text events 0x27 ("PWR TINFO-8: …", "PWR RATIO-1: …") are harmless.
- **Fix, no kernel change: `notes/adt/wp210-bigfirst-wlan.adt`** (sha256 09487b77216ea797…, 10572 bytes) = wp210-bigfirst.adt + /arm-io/wlan {AAPL,phandle 23 (next free), device_type 'wlan', compatible 'wlan-pcie,sailfish'} (the Pixel's node; no kernel driver matches it). Made by kwt `tools/adt-add-wlan.py`; adt.py dumps differ only by that node. mkadt.py now adds the node for --wp210 too. Next image: kernel 0287 + this ADT (`wp210-boot-0287w.img`). Use it as `ADT=` from now on.
- **0287w (kernel 0287 + wp210-bigfirst-wlan.adt), log b4571cf4 (2026-12-06 08:50): wifid runs and drives the Wi-Fi; associated, but no IP; Settings' Configure IP crashes.**
  - `exec wifid` at boot, then WiFiCloudAssetsXPCService, wifianalyticsd, wifip2pd. wifid queries CAPS, POWER, HW_CHANNELS, CURRENT_NETWORK, STATE, PHY_MODE, OP_MODE, RSSI, NOISE, CHANNEL, SSID, BSSID; it scans every ~30 s (38-48 networks, ~5.6 s each). Unsupported, answered EOPNOTSUPP (102): 6, 8, 18, 25, 29, 51, 57, 96, 97, 106, 115, 207, 346, 353, 365, 383, 386, 390, 422.
  - Our wifi.conf join was undone by wifid (POWER off → leave, POWER on). The user then picked deco13 in Settings: DISASSOCIATE, then ASSOCIATE with the PMK (cipher 6, 32 bytes) → wf_join_ex on the 5 GHz BSS b4:b0:24:7f:44:03 ch 40 → result 1, link up, ASSOCIATE_RESULT 1.
  - Still connected at 151 s (-58..-62 dBm, 800 beacons, 547 frames to iOS: mDNS, IPv6, ARP, 1905.1), but **en0 down, no IPv4, 0 frames to the AP**. Settings showed deco13 with a spinner. `Preferences` crashed 5 times on Configure IP → Automatic: SIGABRT, same pc 0x1f296b198 (lr 0x201efa5f8), i.e. an assertion or uncaught exception.
  - **Cause (configd source, iOS 16 = configd-1241.140.6): no network service for en0 in preferences.plist.** configd only makes one when IOKit goes quiet at its start (PreferencesMonitor establishNewPreferences → SCNetworkSetEstablishDefaultConfiguration adds a DHCP service for every interface without one). InterfaceNamer configures later interfaces only on macOS basesystem/darwinOS; there is no ConfigureNewInterfaces control in 1241 (it appeared later). The Pixel held IOKit busy until its radio attached, so en0 existed then. The WP210's en0 appears at `wifi 21`, so iOS never got a Wi-Fi service: no IFF_UP, no DHCP, and Settings has no service to edit.
  - **One-time fix, no build: restart configd while en0 exists** (`kill -9` the /usr/libexec/configd PID; launchd restarts it). The new configd sees quiet with en0 present and adds and saves the Wi-Fi service; IPConfiguration then runs DHCP. The service stays in preferences.plist, so later boots only need `wifi 21`. Redo it after any Reset Network Settings. Long term: start Wi-Fi at boot and hold IOKit busy until attach (the Pixel way).
- **2026-12-06 18:20 (log 5a1f1a5b): WI-FI WORKS IN iOS.** Kernel 0287 + wp210-bigfirst-wlan.adt, `wifi 21`, then the one-time configd restart.
  - The new configd made en0's service: en0 up after 12 s, **DHCP 192.168.68.61** after 16 s. The user confirmed: Settings shows deco13 connected and **apple.com loads in Safari**.
  - wifid kept the wifi.conf join (deco13 is now a known network; no POWER cycle this time).
  - First frames to the AP: DHCP DISCOVER 0.0.0.0:68 → 255.255.255.255:67, IPv6 MLD/NS, ARP probes; ACKed first try at 54M (rate 0x4c; firmware RA picks 0x48-0x4d).
  - Counts: 60 s: 23,991 frames to the AP, 0 failed/dropped; 30,975 to iOS. Only 2 of ~24,000 frames NOT acknowledged (15 tries). -54..-57 dBm, 414 beacons/60 s.
  - The firmware sends a TX done event for every command-ring frame: after our PIDs 100-107 it uses its own (156, 157, … wrapping inside 100-255). That was 24,222 log lines.
  - Events 0x11 (EVENT_ID_BSS_ABSENCE_PRESENCE: absent during the scan's off-channel time, then present). No beacon-timeout event this run. Kernel prints "skip attaching fsw to en0 using legacy TX model" (skywalk, benign) and "connectx() - failed necp_set_socket_domain_attributes" (benign).
- **0288 (xnu run 47672940342):**
  - TX done counted while connected: printed only the first 16 per join and the first 20 failures. The status line shows acknowledged / average tries / NOT acknowledged and absence events.
  - **Wi-Fi at boot, opt-in:** if `/var/mobile/wifi/autostart` exists (`touch` it), a thread started from sweet_keys_init waits 10 s, then polls every 2 s (vfs_rootvnode first, then vnode_lookup; up to 10 min) until the data volume shows the file. It waits 30 s more (removing the file then cancels) and runs `wifi 21`. Without the file nothing changes.
  - With en0's service saved in preferences.plist, DHCP should follow at every boot without the configd step.
- Next for Wi-Fi (later): interrupts instead of 1 ms polling; the data ring (TX ring 0 + TXP) instead of the command ring; HT/VHT for more than 54M; firmware power save. Then sound.
- **args-fbbuf2.txt** = args-fbbuf1.txt without `wp210auto=90` (586 chars). The lag and input round (0257-0273) is finished, and the scripted input (Home, swipes, app launches 90 s after every boot) got in the way of real use. Use it from the 0288 image on; args-fbbuf1.txt brings the test back. Today's log (Wi-Fi active): touch→frame 14-25 ms typical (outliers 78-112), frame→panel ~8-11 ms, gestures 25-59 frames/s while moving. Same as 0270-0272, so no regression from Wi-Fi polling.
- **0288 result (log b4de65ff, 2026-12-06 18:50): autostart works; no connect at boot; joined from Settings but no IP.**
  - "autostart found" then "Wi-Fi started at boot ('wifi 21'): ok"; stage E 22 networks; attach.
  - **wifi.conf join failed:** our first authentication → the AP sent **DISASSOCIATED reason 8** (it still held the association from before the reboot). wf_js.deauth was set, so the association loop (which runs only while `deauth < 0`) never sent the request: "association not answered", then deauth and FAILED.
  - The TX status line works (counts only).
  - The user joined deco13 in Settings: ASSOCIATE with the PMK → joined (ID 3), keys in, link UP (`SAILFISH WLAN: link up`). But **0 frames from iOS** for the 55 s that followed (not even IPv6): en0 up, no IPv4. Settings showed the spinner.
  - en0 had been set up by configd at attach (3 SIOCSIFFLAGS; the en0 service from the configd restart exists now) while the link was down. **IPConfiguration never reacted to the later link-up.** Read through: IONetworkController::setLinkStatus → LinkUp event → IONetworkInterface::inputEvent → ifnet_event(KEV_DL_LINK_ON) → dlil_event_internal → kev_post_msg; configd eventmon KEV_DL_LINK_ON → link_update_status(SIOCGIFXMEDIA) → Link key; IPConfiguration link_key_changed → inet_attach_interface + config_method_media → dhcp_check_link_with_status (would even INIT-REBOOT with the saved deco13 lease). Every step looks right on paper.
  - **A configd restart (link up) gave an IP at once again (user, 19:00).** So the service is fine; only the late link-up is lost somewhere.
  - wifip2pd is relaunched every ~10 s (crash loop?), harmless so far.
- **0289 (xnu run 47676680915):**
  - Join: a deauthentication (reason 3) to the AP before authenticating. A deauth/disassoc that arrives before our authentication succeeds is ignored ("ended our previous session … ignored").
  - **wf_ios joins wifi.conf's network BEFORE attaching the interface** (one retry after 2 s), then attaches with the link already up (`sailfish_wlan_iokit_attach_link(mac, up)` → setLinkStatus(Valid|Active) before attachInterface), then the Apple80211 events. That is the order that worked. Joined or not, it attaches.
  - Traces (`SWEET NET:`, bounded):
    - en0 ioctls from any process (bsd/net/if.c ifioctl done:), all but frequent reads, plus configd's media reads;
    - en0 KEV_DL events as posted (dlil ifnet_event) with result;
    - en0 dlil_output: the first 20, then errors;
    - BPF binds/writes on en0 (bpf.c);
    - Apple80211 requests now name the caller (4 per type).
  - Test: boot with autostart (expect IP without any step); then Wi-Fi off/on in Settings (a link-up after link-down) to see in the traces whether configd reacts.

- **0289 result (log c695cc1e + video, 2026-12-06 19:25): boot auto-connect WORKS; Wi-Fi off/on does not reconnect and gets no IP.**
  - Boot: "join from wifi.conf: CONNECTED", attach with link up, BPF bound by configd, **IPv4 192.168.68.61 after 4 s**, no user step. 30 s: 9509 frames to the AP, 0 failed.
  - Off/on in Settings (video): after radio on, wifid scans and lists deco13 under MY NETWORKS but **does not join it**. A tap on deco13 → spinner, then **"Enter Password"**: wifid finds no password for its known network (probably the keychain does not work on the port), so iOS's auto-join can never work. Boot works only because the kernel joins wifi.conf.
  - After the password: DISASSOCIATE, 422 (EOPNOTSUPP), ASSOCIATE (PMK) → joined, KEV_DL_LINK_ON posted (result 0), link UP. Then **0 frames from iOS** (to the AP stayed 10350 up to 182 s; frames to iOS kept coming), en0 no IPv4; Settings: deco13 with a spinner, empty IP fields. Settings shows "Private Wi-Fi Address" on, Wi-Fi Address C6:23:29:65:C7:06 (not the hardware MAC 30:56:84:4f:b7:5a); whether wifid tried to set it on en0 is unknown (the trace was full). Watch for SIOCSIFLLADDR in 0290.
  - **configd misses the link events.** KernelEventMonitor (configd-1241.140.6 eventmon.c) answers KEV_DL_LINK_ON/OFF with link_update_status → SIOCGIFXMEDIA ('i' 72) before anything else. After the LINK_OFF at ~52 s (run time) there was **no** 'i' 72; IPConfiguration's link-down handling (SIOCGIFMEDIA, WiFiInfoCopy, PROTOATTACH EEXIST, SIOCDIFADDR, IPv6 link-local stop) came only at ~60 s, right after an 'i' 72. That matches KernelEventMonitor's **6 s poll** (check_for_new_interfaces → update_interfaces → link_update_status(only_if_different)), which runs only for the first 20 × 6 s = 2 min after configd starts. The LINK_ON at ~150 s came after that window: never read, so no DHCP. It also explains 0288 (late link-up) and why a configd restart always fixed it (prime() reads every link and restarts the 2 min of polling). At boot the IF_ATTACHED event was answered at once, so the event socket worked then; something stops it later (source cancelled after a recv error? events not woken? socket full?). Not known yet: 0290 traces it.
  - The en0 ioctl trace hit its 800-line bound at log line 6224, almost all wifid SIOCGA80211/SIOCSA80211.
  - The "glitch" (video): every time the Wi-Fi page opened, NETWORKS showed only a spinner for 4-6 s (our full scan) before the list appeared.
  - wifid requests unsupported (EOPNOTSUPP) seen this run: set 25 (val 2), 51, 383 (4104 bytes), 422; get 6, 8, 18, 29, 57, 346, 353, 386.
- **0290 (xnu run 47682324780):**
  - **Rejoin at radio-on:** POWER off while connected → remember the network (wf_cur: SSID + PMK); POWER on → the kernel joins it (else wifi.conf's), then link up + Apple80211 events as at boot. An iOS DISASSOCIATE (radio on) or an iOS join forgets it. During this join STATE answers INIT (not AUTH) so wifid does not treat it as its own. A failed rejoin of the remembered network falls back to the lost-connection backoff.
  - **configd link watch:** bsd/net/if.c counts configd's SIOCGIFXMEDIA on en0 (`sweet_en0_cfg_xmedia`) and keeps configd's pid. 7 s after a down→up link change (after the boot attach), if configd made no such read: log "configd did NOT read the link", a kevent report, then SIGKILL configd (launchd restarts it; prime reads the link → DHCP). At most once a minute, 30 per boot. `echo "wifi 40" > /dev/sweetctl` off, `wifi 41` on.
  - **kevent trace** (kern_event.c): for the first 24 en0 LINK_ON/OFF events, how many event sockets got them, which were full, and configd's sockets with their unread count; `sweet_kev_report()` (at a missed link-up) lists configd's event sockets (filter, unread events) and any socket with ≥32 unread, plus posted/full/no-memory totals.
  - **Scan copy:** iOS reads results from a copy taken after each iOS scan; a scan request within 10 s of the last scan is answered at once from the copy, every other time.
  - en0 ioctl trace: without SIOCGA80211/SIOCSA80211, with time since boot and, for configd's media reads, the link state returned; bound 2500.
  - **Reboot cause:** reboot_kernel logs howto, caller, its parent pid and the message, then flushes the persistent log synchronously; wp210_halt_restart flushes once more (if storage is free) before PSCI. If no "SWEET REBOOT" line appears before a restart, it was not a software restart.
  - **Process exits** (kern_exit.c proc_prepareexit): per name the first 3 and every 50th: status or signal, exit reason (namespace, code, text).
- **0290 result (log 8f0e6954 + video, prevlog d1df2328, 2026-12-06 20:32):**
  - Boot: wifi.conf join, attach link up, then wifid **POWER off**: iOS keeps the Wi-Fi switch across restarts (it was left off). Not a bug.
  - Radio on → "radio on: joining "deco13" again" → CONNECTED every time (4 times); no password asked.
  - configd: with timestamps, configd's SIOCGIFXMEDIA reads come every 6.3 s (74.5, 80.8, … 149.9 s) = KernelEventMonitor's check_for_new_interfaces poll, which stops 2 min after configd starts; none follows a LINK event. The poll at 149.9 s caught one link-up (IP after 83 s); the next link-up (203 s) went unread → **0290 restarted configd** at 210 s ("SWEET KEV: … configd[35]: 0 events unread … filter vendor 1 class 1 subclass 0" → configd had READ the event but did nothing); the new configd's poll window caught the next ones.
  - **Root cause found:** MakeInc.def builds the whole kernel with `-DXNU_KERN_EVENT_DATA_IS_VLA`, so kern_event_msg ends in a flexible array (24-byte header). The in-kernel IONetworkingFamily's IONetworkInterface::inputEvent builds the link event as `struct {kern_event_msg header; uint32_t unit; char if_name[16];}` + `header.event_data[0] = family`: the unit lands on the family word and the event is 44 bytes (build warning -Wgnu-variable-sized-type-not-at-end at IONetworkInterface.cpp:1003). KernelEventMonitor: `if (dataLen < sizeof(struct net_event_data)) handled = FALSE` (20 < 24) → every KEV_DL_LINK_ON/OFF ignored. (Kernel-posted DL events like IF_ATTACHED use net_event_data via kev_msg and were fine.) The 0290 kev trace never printed for the same reason (it required 48 bytes).
  - Video: deco13 shows ✓, then the current-network row vanishes after a few seconds while the toggle stays on; the list stays empty with a spinner during our 6 s scans. To recheck after the event fix.
  - **Spontaneous restart again (prevlog d1df2328):** power key → display off at ~365 s; the log (flushed every 10 s) ends at ~440-450 s with the system idle (TOP 6%, 0 swaps, lskdd exiting with -42660 every second, AegirPoster crashing). **No "SWEET REBOOT" line** → no reboot_kernel. First incident (f826c4a2): display off ~1290 s, log end ~1360 s. Both ~70-85 s after display off. Matches iOS idle **system sleep**: IOCPUSleepKernel → SweetCPU::haltCPU → panic("CPU halt/suspend is not implemented"); the panic text never reached storage (no panic flush). Note: with debug=0xc (DB_NMI) panicDebugging is on, so a panic should spin, not reset; what reset the phone is not known (hardware watchdog?).
- **0291 (xnu run 47687410909):**
  - `0291-ionetworking-link-event.sh` (runs after 0175's staging): IONetworkInterface's link event laid out by hand: uint32_t evbuf[12] = header (24) + family + unit + name (48 bytes).
  - `0291-wp210-no-sleep-panic-log.patch`: gSleepDisabledFlag = 1 on SWEET (checkSystemSleepAllowed refuses all system sleep; privateSleepSystem logs "SWEET PM: system sleep (reason N) refused", first 5 and every 100th); IOCPUSleepKernel logs + flushes first; wp210_halt_restart flushes the log at panic types 4/9/10 (sweet_log_flush_panic: no lock, polling, skipped if a UFS command was in flight — ufs_scsi now sets sweet_ufs_cmd_busy); scan requests while connected answered from the copy if < 30 s old.
- **0291 result (user report 21:12, prevlog e9e32f4c = 0291 boot #1): Wi-Fi works (link events reach configd, DHCP after radio on); Wi-Fi off at boot; spontaneous restart again.**
  - Boot: autostart join, iOS attach, then wifid POWER off at boot (saved switch off). The user turned Wi-Fi on/off/on (last "radio on" at ~170 s); the phone restarted at ~280-290 s; the next boot came up with Wi-Fi off again. **Cause: nothing in this port writes the HFS root's cached changes back except reboot(2)** (no periodic sync in XNU; HFS's syncer runs only for ejectable media; Apple devices use APFS, which commits on its own timer), so the switch saved ~110 s before the reset never reached storage.
  - Restart: display off (power key) at 215.6 s, log ends after "SWEET VS: 280 s" → reset at ~280-291 s (65-75 s after display off). The earlier incidents: d1df2328 display off 365.5 s → reset 440-450 s; f826c4a2 display off ~1285 s → reset ~1360-1370 s. **No SWEET PM line (no sleep request reached privateSleepSystem), no IOCPUSleepKernel, no SWEET REBOOT (no software restart, no PEHaltRestart of any type, no panic flush).** Sleep is ruled out: the ADT has no /defaults sleep-disabled, so gSleepDisabledFlag stays 1 and idle sleep (adjustPowerState → checkSystemSleepEnabled) is refused too. A panic calls PEHaltRestart(kPEPanicDiagnosticsDone) before panic_spin_shmcon, which 0291 logs: none. So the reset comes from below the kernel (hardware/firmware), or a total hang that something then resets.
  - After display off the system is idle (TOP 5-6%, AegirPoster crashing every ~5 s, wifip2pd relaunches); the SWEET BATTERY lines stop at display off (iOS stops polling). Charging from the PC throughout: IBUS 1.0-1.5 A at VIN 4.5-4.7 V, IBAT 0-85 mA at 92% (the system draws ~6 W: CPUs at max clock, DRAM fixed at 3200).
  - All incidents: USB connected and charging; Wi-Fi connected in two, not connected in d1df2328.
  - TOPRGU status is probably useless at kernel time: per coreboot, writing WDT_MODE clears WDT_STATUS (the preloader reads it then configures the mode; our loader writes the mode too). LK's boot reason (androidboot.bootreason, from the preloader's reading) is the reliable record.
- **0292 (xnu 920d84e, kwt cb3760b, run 47693208914):**
  - Display off (AppleCLCD::setPower → `sweet_display_dark`): persistent log flushed every 1 s instead of 10 s.
  - `SWEET HB:` every 2 s while dark (keys thread): TOPRGU mode/status/NONRST/NONRST2, SPM PC (0x194) and SW_FLAG_0 (0x600), PMIC TOPSTATUS, Wi-Fi power/up; `display on again after N s`. Once a second at any time: if WDT_MODE bit 0 is set, log "watchdog found ON" and write 0x22000000 | (mode & ~EN). `hb N` in /dev/sweetctl (0 off).
  - `SWEET RESET:` at keys-thread start: TOPRGU 0x00-0x48 (no write-only registers), status decoded (31 HW watchdog, 30 software reset, 1 SPM); MT6363 (SPMI 4) 0x00-0x3f. At 100 s (log flushed first): LK's FDT at 0x47c80000 (boot image v4 tags address): /chosen property names and sizes, `atag,boot` words, bootargs parameters whose names contain reason/wdt/panic/mrdump/reboot/rgu/aee/bootmode/boot_mode (+ androidboot.mode) in full, all other names only; then the bootconfig trailer at linux,initrd-end ("#BOOTCONFIG\n", size, checksum) the same way. Parser tested on a synthetic DTB/bootconfig (serial number names only).
  - `SWEET PM:` RootDomainUserClient calls (process, selector, in0, result): first 100, every 100th, first 300 while dark; IOPMrootDomain::setProperties keys/values: first 60, 100 more while dark.
  - `SWEET SYNC:` sync_internal() every 30 s and at display off (first 3 timed, and any over 2 s); `sync` / `sync N` in /dev/sweetctl.
  - Test asked meanwhile on 0291: USB unplugged, power key, 3 minutes (is USB/charging involved?).
- **0292 built:** run 47693208914, success (artifact xnu-kernel 63.8 MB); marker `SWEET RESET: TOPRGU`. Only warning in the new code: a harmless -Wshadow (`total`).
- **USB test on 0291 (prevlog aba4779f, 21:51):** that boot had run ~2235 s (37 min) with the display on and no restart. Then USB unplugged (TOPSTATUS 0x1e → 0x1a, bit 2 = USB power; then VIN 0, IBUS 0, external 0), power key → display off at ~2235 s; the user timed the restart **71.85 s** after the press; the log ends after "run 2220 s" (~2290 s). **USB and charging ruled out.** Same idle picture (TOP 8%, lskdd respawning every second, wifip2pd every 10 s).
  - No common user-space trigger across the five incidents (AegirPoster crash loop in two, activityawardsd/fitcored once, mediaanalysisd twice).
  - Wi-Fi radio state differs: d1df2328 had iOS Wi-Fi off from ~268 s (display on until 365 s, ~98 s without a restart), so neither Wi-Fi traffic nor Wi-Fi idleness alone triggers it; but our Wi-Fi loop and the connsys stay up whatever iOS's switch says ("the radio stays on; off only leaves and refuses").
  - Display on with ~0 swaps for 80 s (f826c4a2 1200-1280 s) did not restart: an idle DSI/DRAM is not the trigger either. The trigger is the display-off/locked state, + 65-85 s.
  - Next tests on 0292: (A) as usual, wait for the restart: prevlog with SWEET HB lines + the next boot's SWEET RESET lines (LK's reason at 100 s); also whether the Wi-Fi switch survives (sync). (B) /var/mobile/wifi/autostart renamed (no Wi-Fi driver, connsys off): screen off 3 min.
- **0292 results (22:11-22:16):**
  - **Test A** (Wi-Fi on, prevlog be58eabb + sweetlog cd201938): Wi-Fi came back on after the restart (the 30 s sync works). LK's device tree read at 100 s: 385019 bytes (= our fdt.dtb dump), **`androidboot.bootreason=PowerKey`** (bootconfig), atag,boot 00000010 41000802 00000000 00000002. TOPRGU at boot: mode 0, status 0, NONRST2 0x40002000, REQ_MODE 0x3d00e7, REQ_IRQ_EN 0x3900e7 (bit 18 = thermal in reset mode, the rest IRQ mode). MT6363 0x00-0x3f: PON/POFF status words 0 (cleared by the preloader). HB every 2 s while dark: watchdog mode 0 throughout, SPM pc 0x6b0 (parked), PMIC TOPSTATUS 0x1e. Display off 111 s; **log ends at 145.4 s (dark 34.3 s)** with nothing unusual; restart time not measured.
  - **Test B** (/var/mobile/wifi/autostart renamed, clean reboot; prevlog a28615ab, sweetlog c633e8a7): no SWEET WIFI line at all (driver never started), display off 102 s, **HB to 178.7 s (dark 76.7 s), user timed the restart 1:29 after the power key**: the system stops ~10 s before the power cycle. **Wi-Fi ruled out.**
  - powerd while dark: root domain call 0 (setAggressiveness) type 3 (kPMMinutesToSleep) in bursts of 4 every ~10 s (only twice with the display on): it keeps retrying idle sleep, which gSleepDisabledFlag refuses.
  - The next boot (c633e8a7) found `autostart` again and started Wi-Fi, while the user's later `mv` said "No such file": the rename did not survive the power cycle (journal replay "from 8271872 to 4295168", "Removed 33 orphaned / unlinked files and 118 directories"). The cold power cycles lose recent file system changes.
  - Stock DT (= LK's): `/chosen log_store = <0xdf1100 0x10000>` (SRAM header), `ram_console = <0xd01100 0x80000 0x2000000 0xc00e0000>`, reserved `mediatek,log_store` 0x7ffbf000+0x40000 (preloader/LK log buffer), `logstore { pmic_register = <0xa0d> }`, `mrdump,ddr_rsv = "yes"`, pstore 0x48090000. LVTS at 0x10315000/0x10316000 (soc_max critical 116.5 C).
- **0293 (xnu 8d6ceb3, run 47697801782):** at 100 s, after LK's DT, the log_store buffer's preloader and LK text (`SWEET PL:` / `SWEET LK:`, serial/IMEI lines dropped), the SRAM header and ram_console words; MT6363 0xa08-0xa0f at boot; `/dev/sweetctl` "idle N" (CPU mask kept out of WFI, osfmk/arm64/cpu.c) and "blmin N" (minimum panel level, AppleARMBacklight::apply).
- **0293 result:** froze at 100 s = **panic** in ml_io_unmap (pmap_remove_options, unaligned VA: 0x7ffbf000 is not 16 KiB aligned), saved by the panic flush ("SWEET REBOOT: panic (10)"); the panicked kernel spun, **no power cycle** (user waited): a panic/freeze does not trigger the standby power cycle. LK after a clean `reboot`: `androidboot.bootreason=reboot` (standby restarts: PowerKey). log_store buffer: first 32 bytes zero, then the preloader text: `[RGU] rst from: lk`, `[RGU] STA from reg: 0x40000000` (software reset), MODE 0x4, NONRST2 0x28002000, REQ_MODE 0x3D00E3, `parse g_rgu_status: 2`, preloader sets WDT mode 0x7D (enabled; LK/loader turn it off later), `RAM_CONSOLE wdt status 0x2`, PMIF ULPOSC calibration, **"[PMIF] Latest cmd lists before reboot"** (our TOPSTATUS polls, slave 4 addr 0x1E). The user recovered by flashing 0292 within the 90 s window.
- **0294 (xnu baab2a7, run 47700224601, built):** aligned mapping; the whole 256 KiB printed as text (`SWEET PL:`, binary runs skipped); SRAM header/ram_console reads removed; name lists split before the ~490-character console cut. Marker `log_store: %u lines`.
- **0294 Test A (sweetlog 35cb8f16, prevlog de1347b2):** `androidboot.bootreason=reboot_longkey`. Preloader: `[RGU] STA 0x0`, MT6363 PONSTS 0x5, **POFFSTS 0x40**, STRUP_CON4 0x6, `[pmic_check_rst] Long press shutdown`, `just_rst = 1`, `[pwrkey_dbg_status] powerkey:1 count=768(ms)`, `[PLFM] pmic: long power key press reboot!`; the MT6363 command record ends with reads of 0x1E = 0x1C (power key down) between VSRAM DVS writes (0x1B44/0x1B45); MT6319 TOP_RST_MISC 0x0 and MT6368 regs reset (full power cycle). The kernel logged TOPSTATUS 0x1e → 0x1c at ~190 s and no release. Reference after a clean `reboot`: `bootreason=reboot`, RGU STA 0x40000000, **POFFSTS 0x400**, `[pmic_check_rst] AP Watchdog`, MT6319 TOP_RST_MISC kept 0x4.
- **Tests C (`idle 1`) and D (`blmin 1`) on 0294:** both restarted; logs end at ~76 s dark with TOPSTATUS 0x1e and nothing unusual (D with USB charging). Their sweetlogs were taken before 100 s: no preloader record.
- **0295 (xnu 7e2e8db, run 47703295622):** TOPSTATUS changes timestamped and flushed at once; "power key still pressed after N s" each second while down; log flushed every 1 s for 60 s after display on.
- **0295 standby test (installed 23:37:54, prevlog 1dff2e02; same boot's sweetlog at 360 s = e1966940):** display off at 39.3 s, log to 115.5 s (dark ~76 s), no key change at all. Next preloader (RTC 21:39:53, i.e. 1-3 s after the last saved line, the user's "1:25" timer was off): `bootreason=PowerKey` (LK's fallback), RGU STA 0x0, PONSTS 0x0, **POFFSTS 0x10** (bit 4; with the MT6359-style layout UVLO/PGFAIL/PSOC/THRDN/**WRST**/CRST/PKEYLP/NORMOFF/BWDT/DDLO/WDT this is a warm reset, unconfirmed for MT6363), `just_rst = 0`, no pmic_check_rst line, powerkey:0, command record = 16 reads of 0x1E = 0x1E (key up), MT6319 TOP_RST_MISC kept 0x4 (not a full power cycle). **Two kinds of standby restart:** a power-key long press (Test A, once) and a PMIC warm reset ~76 s after the display goes off (C, D, 0295; the regular one). LASTPC in the preloader log is a constant garbage value. Note: a sweetlog must be taken after 100 s to contain the record, and the prevlog only survives if the new boot has written less than the old one.
- **0296 (xnu commit "standby watch", run 47706686284):** from 50 to 150 s of darkness (`watch A B` in /dev/sweetctl): log flushed 10x/s, HB 4x/s with UTC time of day and SPM 0x100-0x114, power key read every 200 ms (so the MT6363 record shows other masters' commands); every wp210_pmic_wr while dark logged (`SWEET PMICW:`).
- **0296 result (prevlog e85df1be, sweetlog 297563f5, 2026-12-07 07:16):** display off 42.3 s, log to 119.1 s = dark **76.7 s**, last HB 05:16:46.985 UTC; next preloader RTC **05:16:48** → reset within ~1 s, no freeze. Same kind: POFFSTS 0x10, PONSTS 0, RGU 0, just_rst 0, powerkey 0, bootreason PowerKey; latched VBUCK/VSRAM/MT6319 voltages identical to the clean-reboot reference. MT6363 record (key read only every 200 ms now): 15 writes 0x1B45 (= VSRAM_CPUM VOSEL, 0x54/0x55 = 925/931 mV, DVFS) + 1 read 0x1E=0x1E; the reset was not an SPMI command. MT6368 record: last commands our boot buzz. No SWEET PMICW. HB stayed 1/s (the 1 s gate at the top of wp210_standby_tick). Five tests (B, C, D, 0295, 0296) end at 76.2-77.0 s of darkness at very different uptimes: a fixed timer from display off. Nothing before it in the log (AegirPoster loop every 10 s, powerd setAggressiveness type 3 bursts, PROF every 10 s, USB state every 10 s).
- **0297 (run 47756087270):** during the watch, every IOUserClient external method call (is_io_connect_method / async: process, class, selector, first scalar, result; ≤40/s) as `SWEET UC:`; driver setPowerState while dark (first 150 + 150 in the watch) as `SWEET PWR:`; HB really 4/s in the watch.
- **0297 result (prevlog 4d2f0931, 07:40):** display off 39.3 s, HB 4/s to dark 76.4 s (05:40:59.656 UTC). In the watch only powerd RootDomainUserClient sel 0 (setAggressiveness type 3), AegirPoster IOSurfaceRootUserClient sel 13/40/0 + its crash (75.5/75.8 s dark), SpringBoard AppleKeyStoreUserClient sel 17 at 65 s; **no SWEET PWR line at all** after the log start (~45 s): no driver power change while dark. Nothing from user space or IOKit precedes the reset.
- **0298 (run 47758402474):** sweetctl `press` (keys thread sends iOS KEY_POWER down, up after 100 ms; the PMIC sees nothing) and `pwrfwd 0/1` (real power key logged but not passed to iOS). Tests: E = `press` only (display off without a key press); F = `pwrfwd 0` + one real press (key press without display off).
- **0298 Test E (sweetlog 99d1f2d1, 08:11):** `press` at ~58 s → "made-up power key press for iOS", display off; HB through dark 144 s, **no reset** (user: "phone won't restart"). The display going off is not the trigger; the real press (seen by the MT6363) is. Test F (pwrfwd 0 + real press, display stays on) asked.
- **0299 (run 47762216304):** MT6363 PSC interrupt registers (upstream mfd mtk-spmi-pmic, 2026 v12 series: PSC group irqs 48-57, CON0 0x90f / 0x912 (stride 3), STATUS0 0x91b / 0x91c (written back to clear), RCS_IRQ_DONE 0x41b written 1 after every interrupt "even if the IRQ was not handled"; MISC 0x37/0x43, TOP_INT_STATUS1 0x4e) logged at boot, at each key change and in the HB; sweetctl `keyack 1` (write back pending PSC status + RCS done, after key changes and every second) and `keyirq 0/1` (PSC enable bits 0-3 off / restored).
- **0298 Test F (08:15):** `pwrfwd 0` + one real press, display stayed on → **reset again** (~77 s): the real press alone triggers it. In the next boot the prevlog `dd` **panicked** (photo): "Kernel data abort" pc 0xfffffe0007bbf718 (bcopy), lr 0xfffffe0007514c28, far 0x101808200 = dd's buffer, esr 0x9600004f (write, permission fault L3), x12/x13 = "SWEETLOG", version 1 / size 0x400000 (the log header block), x2 0xfe0 of 0x1000. Cause: sweet_ufs_strategy memcpy'd into buf_map's vaddr, which for physio is the user address; XNU's handle_kernel_abort uses the kernel map for a fault without a recovery handler, so a user page still mapped read-only panics (usually it was writable, so dd mostly worked).
- **0300 (run 47762783481, includes 0299; the 0299-only run 47762216304 cancelled):** copyout/copyin in sweet_ufs_strategy for user addresses.
- **0300 Test G (sweetlog c13a54ba, 08:40): `keyack 1`, one press, display off → no reset through dark 160 s.** PSC at boot: enable 0x9 0x3, status 0 0x3, rcs 1. Press → 0x91b = 0x1 (PWRKEY), release → 0x91b = 0x8 (PWRKEY_R); writing them back clears them. 0x91c bit 1 stays set (level source; write-back does not clear it). RCS 0x41b reads 1, 0 right after writing 1. **Root cause of the standby restarts: the MT6363 PWRKEY/PWRKEY_R interrupt left pending (nobody answers the PMIC's interrupts in this port) → PMIC warm reset (POFFSTS 0x10) ~77 s after the press.** Test H (keyirq 0) not needed.
- **0301 (run 47765809900):** keyack on by default: after each TOPSTATUS change and once a second if 0x91b is non-zero, 0x91b written back + RCS_IRQ_DONE; 0x91c untouched; first 20 logged. Includes 0300's physio copyout fix.
- **0302 (run 47774225685; xnu branch clean-0302 on ea57db8 = 0291; the full 0292-0301 line kept as local branch diag-0292-0301):** at the user's request, a clean kernel: 0291 + only the MT6363 key interrupt acknowledgement (0x91b write-back + RCS_IRQ_DONE after each key change and once a second; one log line the first time), 0292's periodic sync (30 s + display off; `sync [N]`), and 0300's physio copyout fix. kwt: 0292-0301 moved to xnu/patches-retired/ (README), xnu/patches/0302-wp210-standby-restart-fix.patch applies after 0291. All 0292-0301 diagnostics and switches dropped.
- **0302 confirmed by the user (2026-12-08):** no standby restart; Wi-Fi autostart restored.
- **Charging (2026-12-08):** user: on a wall charger for a long time, it did not charge. Our kernel never configures the MT6375 charger (reads ADC only); SweetBattery reports "charging" whenever external power is present. **MT6375 charger fields** decoded from stock mt6375-charger.ko (`mt6375_chg_fields`, 40-byte entries {name, range, reg_field}; `mt6375_chg_ranges` {min, max, u16 step, u8 sel offset}): 0x106 b0 SHIP_RST_DIS; 0x117 BATINT/BATPROTECT_EN; **0x120** b0 CHG_EN, b1 BUCK_EN, b3 HZ, b5 BATFET_DISDLY, b6 BATFET_DIS, b7 PP_PG_FLAG; 0x121 b1:0 VBUS_OV (5.8/6.5/11/14.5 V); **0x122** b7 ILIM_EN, b6:0 AICR = 100 + (n-2)*25 mA (max 3225); 0x123 MIVR = 3900 + n*100 mV; 0x125 b6:0 CV = 3900 + n*10 mV, b7 VREC; **0x126** b5:0 ICHG = 300 + (n-6)*50 mA (max 3150); 0x127 b5:4 CHG_TMR (5-20 h), b7 TMR_EN; 0x128 b0 EOC_RST, b1 TE, b7:4 IEOC = 100 + (n-1)*50; 0x129 b7 BLEED_DIS_EN; **0x12a** b1:0 WDT (8/40/80/160 s), b2 WDT_RST, b3 WDT_EN; 0x12b PE; 0x12c/0x12d AICC; 0x130 OTG_LBP; 0x132 OTG_CC; 0x133 IRCMP; **0x134** b3:0 IC_STAT; 0x13b b6 FORCE_VBUS_SINK; **0x150** b7 BC12_EN, b5:4 DCDT_SEL; **0x151** b3:0 PORT_STAT (0 none, 8 Apple 10W, 9 Samsung, 10 Apple 5W, 11 Apple 12W, 12 unknown TA, 13 SDP, 14 CDP, 15 DCP); 0x153 DPDM manual; 0x154 DP_LDO; 0x156 DP pull; 0x1a4 b5 VBAT_MON_EN; 0x1e0 b0 ST_PWR_RDY; 0x1e1 b7 ST_MIVR. PMU irqs (dt-bindings mt6375.h): 0 PWR_RDY 1 DETACH 2 RECHG 3 CHG_DONE 4 BK_CHG 5 IEOC 6 CHG_RDY 7 VBUS_GD 8 VBUS_OV 9 BATOV 10 SYSOV 11 TOUT 12 BUSUV 13 THREG 14 AICR 15 MIVR 16 SYS_SHORT 17 SYS_MIN 18 AICC_DONE 19 PE_DONE 21 PP_PGB 22 DIG_THR 23 WDT 24-27 OTG/BATPRO 29 DCD_DONE 30 BC12_HVDCP 31 BC12_DN (status 0x1e0+, events 0x1d0+ assumed). Stock DT: wdt 40 s.
- **0303 (run 48045017429, on clean-0302):** `SWEET CHG:` two lines (decoded + raw, with TCPC 0x1a-0x1f and VBUS/IBUS/VBAT) at external power on/off, every 60 s while external, and on `chg` in /dev/sweetctl. Read only.
- **0303 test (sweetlog a8645ed1, 2026-12-08 13:29): charging works on both.** Boot on PC: port CDP, IC state 4 (fast charge), CHG_EN 1, BUCK 1, HZ 0, AICR 2000 mA, ICHG 2000 mA, CV 4350 mV, MIVR 4500 mV, WDT off (40 s); VBUS 4506 mV, IBUS ~1527 mA (status bit 15 = MIVR: the PC port sags), IBAT ~1.1 A; TCPC cc 0x14 (CC2 Rp default). Wall charger (5 min): port still "CDP" (BC1.2 not rerun on attach; LK's result kept), same settings, VBUS 4850 mV, IBUS ~1875 mA (status bit 14 = AICR), IBAT ~1.4 A (0.3 A when busy); TCPC cc 0x13 (CC1 Rp 3.0 A). Unplug: events DETACH, BUSUV. All charger settings are LK's (our kernel writes nothing); nothing changes them at runtime. The earlier "did not charge" is not reproduced; the RTC read 2010-01-01 since 2026-12-08 (the phone lost power completely at some point; the kernel leaves an implausible RTC alone and nothing writes it back).
- **0304 (run 48051876432, on clean-0302 + 0303): honest charging state + RTC write-back.**
  - SweetBattery (WP210): `IsCharging` only while IBAT (MT6375 ADC ch6, reads 0 when no current goes in) is >= 50 mA in one of the last 3 samples (15 s); on external power otherwise "Not Charging", or `FullyCharged` when the voltage percent is 100. Logged on change: `SWEET BATTERY: wp210 <old> -> <new> (IBAT .. mA, ..%, .. mV)`, states on battery / charging / not charging / charged.
  - RTC write-back: `setthetime()` (bsd/kern/kern_time.c, i.e. settimeofday) calls `sweet_rtc_time_set()`; `rtc` in /dev/sweetctl does the same. The keys thread writes the kernel's time at most once every 10 s, with the steps of the stock rtc-mt6685.ko `mtk_rtc_set_time` (decoded 2026-12-08; `mt6685_rtc_data` = WRTGR offset 0x42), all on SPMI slave 9: 0x3a8 = 0x15, 0x3a9 = 0x63 (key), 0x516 = 0x10 (RTC clock on), 1 ms; TC 0x592..0x59e low bytes sec, min, hour, day, day of week 0 (stock writes 0), month 1-12, year - 1968, high bytes 0; WRTGR 0x5c2 = 1; poll BBPU 0x588 bit 6 (CBUSY) until clear (stock: 1 s); key again, 0x515 = 0x10 (RTC clock off), 1 ms. Read back and logged: `SWEET RTC: YYYY-MM-DD hh:mm:ss UTC written to the MT6685 RTC: ok|READBACK DIFFERS|SPMI ERRORS (busy clear after N polls, BBPU .., reads back ..)`. Years outside 2024-2095 are not written. Stock `mtk_rtc_read_time` also powers the RTC clock and does a BBPU reload (BBPU |= key/reload, WRTGR) before reading; our boot read still does not (BBPU untouched on purpose).
- **Power off check (2026-12-08, asked by the user):** iOS Shut Down → launchd → reboot(RB_HALT) → `wp210_halt_restart(kPEHaltCPU)` → PSCI SYSTEM_OFF (smc); never tested before. The stock ATF (tee.img) has the MTK system-off path over SPMI (strings `pmic_shutdown_cfg_init`, `MTK System Off: operation not handled.` = its panic if the PMIC did not cut power). Test (unplugged, since charger insertion powers an MTK phone into charge mode): Settings → General → Shut Down, note screen behaviour, wait 2 min, normal power key press; then prevlog (should end `SWEET REBOOT: PSCI SYSTEM_OFF`, no `returned`) and sweetlog after 100 s (preloader PONSTS/POFFSTS/bootreason; compare with POFFSTS 0x40 long press, 0x10 warm reset, 0x400 after `reboot`). Combined with the 0304 RTC test: the boot `SWEET RTC: wp210 MT6685` line should show the right date after the power-off.
- **0304 first boot (sweetlog eabebeca, 2026-12-08 14:00): Apple logo forever, but the kernel and ssh run.** Both 0304 features worked: `wp210 start -> not charging (IBAT 0 mA)`, then `-> charging (IBAT 1092 mA)`; `SWEET RTC: 2026-12-08 11:57:17 UTC written to the MT6685 RTC: ok (busy clear after 1 polls, BBPU 0x1; reads back 11 39 b 8 0 c 3a)`. **Cause of the stuck UI: the iOS volume is full.** hfs `freeblks` (4 KiB) per boot: 210363 (12-06 22:16) → 135999 → 113605 → 95675 → 75297 → 54751 → 35536 → 50988 → **29663**: ~80 MB per install, because every `wp210-flash --install` leaves a 64 MiB `/var/mobile/boot_a-backup-*.img` and the scp'd image stays in /var/mobile. HFS keeps ~1% (~52k blocks) for root, so mobile-uid daemons get ENOSPC first: at 35536 (42509bbc) ScreenTimeAgent, assetsd, chronod, cloudd, homed, CacheDeleteExtension already crashed; at 29663 calaccessd (53x), cloudd (24x), ScreenTimeAgent (23x), chronod (22x) crash-loop and backboardd never draws (9 SURF/PIX lines vs ~200-330). Fix: copy the backups to the PC, delete them and old images on the phone. Later: wp210-flash should keep only the newest backup. **Done 14:05:** 35 backups (19691231-182112 … 20261208-035536, 64 MiB each, 2.2 GiB) copied to the PC (wp210-shim\phone-backups) and deleted; old wp210-boot-02xx/0300-0302 images deleted; `df -k /var/mobile`: 2617472 KiB available (85% used of 16 GiB).
- **0304 after the cleanup (sweetlog b9c564a2, 2026-12-08 14:11): all good.** Boot read `SWEET RTC: wp210 MT6685 2026-12-08 12:09:34 UTC` → `kernel calendar set to 1796731774` (the 11:57:17 write of the previous boot, which settimeofday triggered, survived a restart). `rtc` in sweetctl at 100.3 s: written ok, busy clear after 1 poll. Battery: `start -> not charging (IBAT 0 mA)` at 23.4 s, `-> charging (IBAT 1055 mA)` at 28.4 s (the first IBAT sample reads 0 in both 0304 boots: ~5 s of "Not Charging" at boot). No VeryLowDisk line, **no crashes at all** (AegirPoster's 30-55 per boot are gone too: they were storage as well), 152 SURF/PIX lines. Wi-Fi: autostart file seen at 28.4 s, the 30 s autostart delay, stage B at 58 s, scan 68-71 s, CONNECTED + link up for iOS at 73 s; no iOS POWER request in the log (the user's "took time after pressing on" = the 30 s delay + ~15 s bring-up).
- **Power-off test (prevlog 94e4b2e2 + sweetlog 4011c802, 2026-12-08 14:16): iOS Shut Down really powers the phone off.** Old boot (b9c564a2's, unplugged at the end: `external 0`, VBAT 3765 mV = "30%"): launchd shutdown at 12:12:34 UTC, `reboot(2) with flags: 0x8`, `SWEET REBOOT: reboot_kernel(howto 0x8 halt)`, sync, vfs_unmountall, `hfs: unmount initiated on iOSRoot`, `CPU halted`, `SWEET REBOOT: PSCI SYSTEM_OFF`, then zeros (no "PSCI call returned"). The phone stayed off until USB was plugged in; then LK showed its low-battery picture (user, no key pressed; guess: LK's idea of the charge, perhaps the SOC MTK keeps in RTC spare registers, wiped when the battery ran flat) and booted boot_a, i.e. iOS (MTK power-on by charger insertion; our loader ignores the charger mode) - same as a real iPhone, which turns on when plugged in. Next boot's RTC read 12:15:04 UTC = right (kept through power-off). No preloader PONSTS/POFFSTS record any more (that dump was in the retired 0292-0301). Battery on the PC port during boot: IBAT 0 for 23-33 s with IBUS 1530 mA (boot load takes all the PC port gives), then 230 → 972 mA by 48 s: the boot-time "Not Charging" is real, not a bad first sample.
- **iOS volume growth (2026-12-08 14:20).** Read-only checks: volume header (offset 1024 of /dev/rufsroot0) `HX` v5 (HFSX), attributes 0x80002000 (journaled), lastMountedVersion HFSJ, blockSize 4096, **totalBlocks 0x400000 (16 GiB)**, freeBlocks 0x9de4d (2.47 GiB), 197789 files, 151334 folders. Region = 5243128 blocks (20 GiB), log = last 1025 blocks (from 5242103). **The gap 4194304..5242102 (1047799 blocks, 4 GiB) is all zero.** /private/var/db: diagnostics 868 MB + uuidtext 282 MB (unified logs). Found in hfs-627.100.6 (staged by 0026): with FS < device, HFS keeps two alternate VHs, one 1 KiB before the device end = inside the log's last block (hfs_vfsutils.c ~342, hfs_flushvolumeheader altflush). HFSIOC_RESIZE_VOLUME = _IOW('h', 2, u_int64_t) = 0x80086802 (hfs_readwrite.c 1988: root or owner, root vnode, read-write) → hfs_extendfs (hfs_resize.c 54: journaled HFS+, newsize ≤ DKIOCGETBLOCKCOUNT × block size, multiple of the physical block size; bitmap grown by ExtendFileC or from the new space; AVH moved; one transaction).
- **0305 (run 48059368809, on 0304):** DKIOCGETBLOCKCOUNT and psize report the partition **without the log** (`sweet_ufs_fs_blocks()` = nblocks - SWEET_LOG_BLOCKS = 5242103); strategy still allows the whole partition (prevlog dd unchanged). `growfs` in sweetctl: `SWEET GROWFS:` report (fstype, size, free, room up to the log); `growfs 1`: log flush, VNOP_IOCTL(root, HFSIOC_RESIZE_VOLUME, 5242103 × 4096 = 21471653888), sync kick. Expected gain 1047799 blocks (4093 MiB). Wi-Fi autostart: 5 s (checked every 1 s) instead of 30 s. **Backup done 14:32 (Android, slot b):** `/data/local/tmp/ios-area-20261208.img`, 21475852288 bytes (446 MB/s), sha256 `00e519568d3ef7c7e041f426355e53b0ff569222c7425853f6c11f930601a220` = the device range. Expected report: `can grow by 4092 MiB`. Plan: full backup of the 20 GiB region from Android first (`dd if=/dev/block/sdc bs=4096 skip=119713536 count=5243128` to /data/local/tmp/ios-area-20261208.img + sha256 compare), then 0305, `growfs` report, `growfs 1`, df, reboot, df.
- **0305 result (2026-12-08 14:42): iOS volume grown 16 → 20 GiB.** Installed (boot image 7557120 bytes, sha256 9847d4c5…; backup boot_a-backup-20261208-044114.img). `growfs`: `/ is hfs, 17179869184 bytes (4194304 blocks of 4096, 626841 free) ... can grow by 4092 MiB`. `growfs 1`: `hfs_extendfs: will extend "iOSRoot" by 1047799 blocks`, `extended "iOSRoot" to 5242103 blocks (was 4194304 blocks)`, `-> 0`. `df -k /`: 20968412 KiB total, 14271436 used, **6696976 available** (69%). After a restart (14:45): `df -k /` 20968412 total, 6680668 available: the new size persists. Note: the phone's toybox grep has no `\|` in basic regex: use `-e A -e B`.
- **Fuel gauge decode (2026-12-08, stock vendor_ramdisk mt6375-battery.ko = the whole MTK battery stack + "mt6375-gauge"; device tree /home/claude/fdt/fdt.dts `mtk_gauge` under mt6375@34):** battery 8800 mAh (spec); the profile tables battery0_profile_t0..t4 (T 50/25/10/0/-7 °C) have 100 rows of {0.1 mAh, 0.1 mV OCV, 0.1 mOhm R} ending at 8319.7 mAh / ~3.38 V. DT: CURR_MEASURE_20A 1, UNIT_MULTIPLE 2, R_FG_VALUE 1, CAR_TUNE_VALUE 101, FG_METER_RESISTANCE 70, ACTIVE_TABLE 6, KEEP_100_PERCENT 1. Probe: units unit_fg_current 610352, unit_charge 85, unit_fg_iavg 305176, unit_fgcar_zcv 85; r_fg = {50,20,10,5}[0x263 & 3]; with 20A: r_fg 10 and units x UNIT_MULTIPLE (1220704 / 170 / 610352 / 170). Probe also writes 0x328 = 0 under the 0x107 key 69 96 63 75 and reads 0x579 (not copied). Latch (pre/post_gauge_update): 0x270 |= 1, poll 0x26f bit 7 = 1; read; 0x270 bits 3:0 = 1000b, poll bit 7 = 0; 0x270 bit 3 = 0. coulomb_get: 0x278 32-bit LE, sign bit 31 (neg magnitude 0x7fffffff - low31), 0.1 mAh = ((m*unit_charge/1000)/10 + 5)/10, r_fg scaling if the board value differs, x car_tune/1000. instant_current: 0x2e7 16-bit LE, bit 15 sign (neg magnitude raw ^ 0xffff), 0.1 mA = m*unit_fg_current/100000, x car_tune/1000; positive = charging.
- **0306 (run 48064018519, on 0305):** `SWEET FG:` current, CAR, change since the first report and over the interval with the average current, ADC IBAT, sense setting, latch status; BM 0x260-0x2ff dumped once. With the charger report (external on/off, every 60 s) and every 60 s on battery; `fg` (or `chg`) in sweetctl. Only the latch bits of 0x270 are written. Percentage unchanged.
- **0306 result (sweetlog 4b24b130, 2026-12-08 15:19): the gauge works and its units are right.** BM dump at boot; latch 0 every time; sense setting 0. On the PC cable: instant current 935.7 / 721.2 / 414.2 / 909.8 / 844.4 mA vs ADC IBAT 877 / 692 / 790 / 902 / 472 (different instants); CAR +14.9 and +15.2 mAh per 60 s = 889 / 907 mA average. At boot (PC, heavy load) -426.5 mA: discharging although plugged in. Unplugged 5.5 min (screen on, normal use): CAR -27.1 / -25.3 / -24.2 / -23.1 / -24.8 mAh per 60 s = **-1.38 to -1.62 A average** (instant -0.88 to -2.27 A); ADC IBAT 0 all along. 136 mAh used (1.6%) while the voltage percentage went 54% -> 30%. CAR at boot 301.9 mAh (raw 0x1ad5cf), end 211.0. Effective R from window means: 3925 mV at +0.889 A, 3797 mV at -1.510 A -> **52 mOhm**; OCV ~3876 mV -> t1 profile 49.4% -> 53% shown (pseudo100 93). Profile R column (0.1 mOhm, t1) 72-95; 25 C OCV: 4350 91.7%, 4000 61.5%, 3900 52.8%, 3800 32.2%, 3700 12.3%, 3600 3.6%.
- **0307 (run 48069468298, on 0306):** percentage from the gauge: start from OCV = VBAT - I x 52 mOhm (t1 profile table in the kernel), then the coulomb counter; every 60 s window (restarted when the cable changes): on battery or < 100 mA charging, pull toward the window OCV (mean VBAT, CAR mean current) by 50% (first correction), 20% (|I| < 300 mA), 5%; charging > 100 mA: counter only; full on the cable at >= 4300 mV with -50..150 mA. UI 100% = 93% of 8319.7 mAh (7737 mAh); 99% max while charging > 150 mA. Read failures: last value for 12 samples, then the voltage table. Lines `SWEET FG: start`, `SWEET FG: soc`. Host simulation with 0306's numbers: 55% at boot, 54% after 5 min at -1.5 A, 53% at rest. Not yet: keeping the charge across restarts (next boot shows whether the CAR keeps counting through a restart), temperature, empty/critical.
- **0307 result (sweetlog fe5e5cc3, 2026-12-08 16:01): works.** User: 59% at boot, 60% at unplug, 56% after 10 min unplugged. Log: start VBAT 3908 at -449.9 mA -> OCV 3931 -> 4598 mAh (59%); charging windows counter only; on battery -1.12 to -1.62 A per window, -210 mAh in 10 min (2.7%), the OCV pull added ~55 mAh more (the OCV estimate kept 100-145 mAh below the counter). Fit (counter from the boot anchor as truth): discharge R 52 in the first minute then 61-68 mOhm (polarization); charging R 25-29 mOhm. **CAR continues through restarts:** 0306 ended at 211.0 mAh, 0307 started at 629.0 after ~35 min on the PC cable (+418 mAh, ~0.7 A), and the boot OCV estimate (4598) matched 0306's end estimate + 418 (~4518) within 1%.
- **0308 (run 48077142191, on 0307):** charge kept across restarts: struct sweet_fg_keep {"FG01", rem 0.1 mAh, CAR 0.1 mAh, calendar secs, check = 0x5eedf00d ^ words} at offset 64 of the log header block, updated every sample (generation counter), written with each header flush; read in sweet_log_start before the first flush (`SWEET LOG: battery charge from the previous boot: kept|none`). Boot: kept + (CAR now - CAR kept), used if 0..100% and within 1000 mAh of the OCV estimate (`SWEET FG: kept: ...`), then no 50% first correction. R 63 mOhm discharging, 27 charging.
- **0308 result (sweetlog f8c6ccf1, 2026-12-08 16:22): works.** Second boot: `SWEET LOG: battery charge from the previous boot: kept`; `start: VBAT 3903 mV, current -362.3 mA -> OCV 3925.8 -> 4569 mAh`; `kept: 4694 mAh at counter 683.6 mAh, 0 min ago; counter now 688.9 -> 4699 mAh (61%), voltage says 4569: kept charge used` -> 61% before and after the restart (the voltage alone would have said 59%). RTC written again at 49 s by settimeofday (iOS).
- **Wi-Fi bars (user, 2026-12-08 16:08): iOS shows 1 bar** while the link is -51..-54 dBm (`SWEET WIFI: run` lines, 0 failed TX). The driver answers A80211_RSSI (16), CURRENT_NETWORK (103, rssi at +0x16) and puts rssi in LINK_CHANGED; but wifid never asked 16 or 17 in the 0307 boot (each id logged 4 times): it asked 1, 2, 4, 5, 8 (rate: 102), 9, 12, 13, 14, 15, 18 (102), 19, 27, 51 (102), 55 (102), 57 (102), 87 (102), 103, 106 (102), 115 (102), 207 (102), 254, 353 (102), 387 (102); set 10, 25 (102), 51 (102), 365 (102), 383 (102). No link-quality/RSSI-changed events are sent. Next: find what feeds the bars (log every Apple80211 call for a few minutes; implement RATE (8) and a periodic RSSI/link-quality event). Names from OpenIntelWireless/itlwm include/Airport/apple80211_ioctl.h: 8 RATE, 12 CARD_CAPABILITIES, 16 RSSI, 17 NOISE, 18 INT_MIT, 25 HOST_AP_MODE, 51 COUNTRY_CODE, 55 GUARD_INTERVAL, 57 MCS, 87 BTCOEX_MODE, 106 RSSI_BOUNDS, 115 POWER_DEBUG_INFO, 207 CHANNELS_INFO, 353 NSS (365/383/387 not listed); events (apple80211_var.h): 17 LINK_QUALITY, 39 RSSI_CHANGED (payloads not given); AirportItlwm posts no RSSI events (macOS polls ioctl 16), rssi_unit 0 = dBm. Asked the user for /usr/sbin/wifid to see what it uses. **wifid (iOS 16, 2606496 bytes, upload 973b96aa) analysis:** event monitor list with numbers (mov w1 before Apple80211StartMonitoringEvent): ASSOC_DONE 9, SCAN_DONE 10, POWER 1, SSID 2, BSSID 3, ROAMED 32, ROAM_STATUS 80, SUPPLICANT_EVENT 76, ROAM_SCAN_START/END/PREP 137/138/139, LINK_CHANGED 4, MIC 5/6, INT_MIT 7, MODE 8, DECRYPTION_FAILURE 14, BGSCAN_NET_DISCOVERED 31, WIFI_DIRECT_GROUP_STARTED 30, STA_ARRIVE/LEAVE 12/13, BLACKLIST 35, RESUME_SCAN 36, BGSCAN_SUSPENDED/RESUMED 37/38, **RSSI_CHANGED 39**, LQM_TX_STATS 169, HOMECHAN_QUAL_CHANGED 60, WEIGHT_AVG_LQM_UPDATE 145, DRIVER_AVAILABLE 55, COUNTRY_CODE 11, ... (no LINK_QUALITY 17). Event callback 0x10004f0f8 (jump tables at 0x10018bedc etc.); event data arrives as a CFDictionary (the Apple80211 framework converts the kev payload). RSSI_CHANGED handler 0x10005cd14 reads "RSSI" (int), computes SCALED_RSSI = x/(2*sqrt(x^2+450)) + 0.5 with x = rssi + 77.5 (0x10003f65c; -52 dBm -> 0.88, -60 -> 0.82, -75 -> 0.56, -127 -> 0.04), stores both, and reads CCA, CCA_STATS{CCA_SELF/OTHER/INTERFERENCE_TOTAL}, SNR, NOISE, PER_CORE_RSSI, TXFRAMES, TXFAIL, RXBEACONFRMS/SCHED, TXFW*, LQM tx stats. The LINK_CHANGED handler 0x10005bc38 reads LINK_CHANGED_IS_LINKDOWN, RSSI, LINKDOWN_* and on link up calls the RSSI handler with the link dict ("Initializing lqm value: rawRssi %d, scaledRssi %f, noise %ld, snr %ld"). If "RSSI" is missing the handler returns early: likely what happens (1 bar = scaled ~0), i.e. the framework does not get RSSI out of our 32-byte LINK_CHANGED payload (itlwm layout: isLinkDown@0, rssi@4, snr@8, nf@10, cca@12, voluntary@16, reason@20). RSSI bounds ioctl 106 only feeds "Device RSSI bounds (%ld, %ld) with treshold (%ld)" (roaming), not the bars. Next: read the Apple80211 framework's event parser from the phone's dyld shared cache (header first, then only that image). **dyld shared cache (2026-12-08):** /System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64 (393216 bytes, = the cryptex path), 42 subcaches (.01-.42, .27/.41 dylddata, .28/.42 dyldlinkedit) + .symbols; header: sharedRegionStart 0x180000000, subCacheArrayOffset@0x188 = 0x2a6b0 (42 x 56-byte entries: uuid, cacheVMOffset, suffix), imagesTextOffset@0x88 = 0x15490 (2705 x {uuid, loadAddress, textSize, pathOffset}). The Apple80211 API lives in /System/Library/PrivateFrameworks/IO80211.framework/IO80211 (0x1d3eb5000, text 0x54000): subcache .25 (vmoff 0x50938000) file offset 0x357d000 = 4 KiB block 13693, 84 blocks. MobileWiFi 0x1b3015000 (text 0x33000): .15 (vmoff 0x2fb9c000) offset 0x3479000 = block 13433, 51 blocks.
- **IO80211 event parsers (2026-12-08, io80211.bin + .27 dylddata io80211-dc.bin, sc27-head.bin):** .27 mappings: 0x1d5904000/0x5c000@0, 0x1d5960000/0x53b0000@0x5c000, 0x1dcd10000/0x5df0000@0x540c000, 0x1e4b00000/0x18000@0xb1fc000. IO80211 __cfstring at 0x1daba95f8 (fileoff 0x52a55f8 in .27), 32-byte entries, string pointer = low 36 bits + 0x180000000 (high bits 0x40... are chained-fixup tags), pointing into IO80211 __cstring. Names: #11 RSSI, #12 NOISE, #13 CHANNEL, #16 SSID, #17 SSID_STR, #18 BSSID, #87 SNR, #90 AGE, #181 PER_CORE_RSSI, #182 CCA, #183 TXFAIL, #184 TXRETRANS, #185 TXFRAMES, #186 TXRATE, #187 TXFBRATE, #188-190 TXFWFAIL/TXFWRETRANS/TXFWFRAMES, #191 RXFRAMES, #192 RXRETRYFRMS, #193 RXRATE, #194 RXBEACONFRMS, #195 RXBEACONSCHED, #196-198 QBSS_STA_COUNT/CHAN_UTIL/AAC, #199 DIRECTED_NETWORK, #200 INTERNET_ACCESS, #201 ROAM_STATE, #202 CCA_STATS, #220 TIMESTAMP, #221-224 WEIGHT_AVG_RSSI/SNR/TX_RATE/RX_RATE, #247 LINK_CHANGED_IS_LINKDOWN, #248 LINKDOWN_IS_INVOL, #249 LINKDOWN_REASON_CODE, #250 LINKDOWN_SUBREASON_CODE. **RSSI_CHANGED (39) payload** (parser 0x1d3ed50f0, needs >= 0xb4 = 180 bytes; CFNumber types 1 SInt8, 2 SInt16, 3 SInt32, 9 int): flag@0 + RSSI int32@4; flag@8 + per-core int8 @9/@10 (0x80 = none); flag@0xb + SNR int16@0xc; flag@0xe + NOISE int16@0x10; flag@0x12 + CCA int8@0x13; always TXFAIL@0x14, TXRETRANS@0x18, TXFRAMES@0x1c, TXRATE@0x40, TXFBRATE@0x44, RXFRAMES@0x24, RXRETRYFRMS@0x20, RXRATE@0x48; flag@0x31 + TXFW* @0x34/@0x38/@0x3c; flag@0x30 + RXBEACONFRMS@0x28, RXBEACONSCHED@0x2c; flag@0x50 + QBSS @0x52/@0x54/@0x58; bits@0x5c (bit0/1 DIRECTED_NETWORK present/value, bit2/3 INTERNET_ACCESS); flag@0x62 + ROAM_STATE@0x60; flag@0xa0 + CCA_STATS. LINK_CHANGED parser 0x1d3ed6808 (>= 32 bytes): byte@0 IS_LINKDOWN, int32@4 RSSI, link up: uint16@8 SNR; link down: @0x10/@0x14/@0x18. WEIGHT_AVG_LQM_UPDATE (145) 0x1d3ed5d64 (>= 16): int32 @0/@4/@8/@0xc = WEIGHT_AVG_RSSI/SNR/TX_RATE/RX_RATE. The wifid RSSI handler builds SCALED_RSSI (CFNumber float) from RSSI alone (0x10003f65c), so RSSI is all the bars need.
- **0309 (2026-12-08): RSSI_CHANGED events.** `wf_rssi_event()` posts event 39 (180 bytes, layout above) 1 s after each link up and then every 5 s while connected: RSSI = wf_cur.rssi (beacon average), SNR = rssi + 95, NOISE -95, TXFAIL/TXRETRANS/TXFRAMES/RXFRAMES/RXBEACONFRMS as deltas since the last event (wf_txs_fail + wf_tx_fail, tries - ok, wf_tx_n, wf_rx_n, wf_cur_bcn), RXBEACONSCHED = elapsed / (bint x 1024 us), TXRATE/RXRATE 54 (the interface's nominal speed), per-core, CCA, TXFW*, QBSS flags 0. Logs the first 3 ("SWEET WIFI: RSSI event N for wifid: ...") and the count in the 30-s "run" line ("N RSSI events"). Apple80211 calls are now logged 8 times per id (was 4). Run 48084577024.
- **GPS investigation (2026-12-08, started in parallel with 0309).** Hardware: device tree `gps@18c00000` compatible "mediatek,mt6895-gps" (reg conn_infra_base, conn_gps_base, status_dummy_cr, tia2_gps_*), pinctrl L1/L5 LNA states (disable / dsp_ctrl / enable), reserved memory `mblock-43-consys_gps_emi` ("mediatek,consys_gps_emi"), srclken-rc `gps-ctl = "XO_RFCK1B"`. Android stack (vendor image /home/claude/fw/super-vendor_a.img via debugfs; copies in /home/claude/gps/v): kernel modules gps_drv_dl_v050.ko (507 KB, the data link: /dev/gpsdl0 = L1, /dev/gpsdl1 = L5, MCUB mailbox, DMA, DSP state machine, ROM start), gps_pwr.ko, gps_scp.ko (loaded on vendor.connsys.driver.ready); daemon /vendor/bin/mnld (399 KB; opens /dev/gpsdl0, /dev/gpsdl1, /dev/gps_emi, /dev/gps_pwr; files under /data/vendor/gps: EPO/QEPO assistance, mtkgps.dat, gps.conf); engine /vendor/lib64/mt6895/libmnl.so (7.1 MB, MNL_VER_24102301ALPS05_7.00_00): MediaTek's **host-based** design (as MT3332): the chip's DSP correlates/tracks, the position engine (ephemeris/almanac, Kalman filter, PMTK/NMEA) runs on the AP inside libmnl. No separate GPS firmware file: the DSP starts from ROM, libmnl checks/loads the DSP side ("MT3332 DSPver CK"). **libmnl is portable:** NEEDED libc/libm/libdl/libc++ only, 138 imports, all plain libc (stdio, pthread mutex/cond, sockets, epoll, timer_create, termios, math, *_chk fortify, property_get, __errno), no raw syscalls (correction 2026-12-09: 888 `mrs Xn, TPIDR_EL0` stack-protector reads at +0x28, which XNU breaks: it keeps the CPU number in TPIDR_EL0; sweetgps rewrites them), no /dev paths (all device I/O is in mnld through registered callbacks: mtk_gps_sys_function_register, mtk_gps_mnl_run/stop, mtk_gps_sys_nmea_output). 290 exported functions. Kernel driver source (GPL): xiaomi-mediatek-devs/android_kernel_xiaomi_mt6895 drivers/misc/mediatek/connectivity/gps/data_link with **plat/v050** (= the phone's module), ~20.6k lines; sparse clone at /home/claude/gps/k. Our kernel allows foreign code: cs_enforcement_disable=1, ad-hoc signatures pass AMFI, MAP_JIT allowed, 0220 sweetjit.
  - **Plan (proposed):** (1) kernel: port gps_dl v050 power-on (conninfra is already up for Wi-Fi), MCUB, DMA/EMI, and a /dev/gpsdl0-like node in XNU; first milestone = DSP ROM ready + bytes flowing. (2) userspace: a small iOS daemon with an ELF loader for libmnl.so + a bionic shim (Linux-ABI variadics for printf/sscanf via an asm trampoline, bionic pthread/stat/dirent/sockaddr layouts, epoll→kqueue, timer_create via a thread), replacing mnld's callbacks; first milestone = NMEA with satellites. (3) iOS: feed fixes to locationd (CLSimulationManager-style injection), so Maps shows them. Cheap test meanwhile: does iOS's Wi-Fi-based location work at all (Location Services on, Maps)?
- **0309 result (sweetlog 8516acfe, 2026-12-08 17:13):** `RSSI event 1/2/3 for wifid`: -55/-59/-56 dBm at 49/54/59 s; under load 697 frames to the AP with 247 retries, 15-32 of 49 beacons heard. No AegirPoster or lskdd lines in the first minute (AegirPoster gone since the storage fix); wifip2pd still exits (status 1).
- **0310 (run 48092143928): GPS stage 1 by hand.** `echo "gps N" > /dev/sweetctl`, handled by the Wi-Fi thread (needs Wi-Fi running = conninfra on): `gps 1` read-only dump of the conninfra registers GPS uses + TIA; `gps 2` gps_dl_hw_gps_common_on (v050): GPS wake-up 0x180601ac, conninfra version 0x18011000 = 0x2050100, restore done 0x18001210 b16, peri remap 0x1804b36c = 0x1c00, EMI remap 0x1804b360 = 0x7b90 (GPS EMI 0x7b900000, 1 MiB), BGF enable 0x18000028 (key 0x4254, b7), L1 infra request 0x18011120 b5, BGF on-top acks 0x18000414 b24/b25, GPS function 0x1800120c b0, BGF off-top acks 0x18000424 b24 / [1:0] == 1, sleep protection off (0x18001470/0x18001480 b4/b0, status 0x18001474/0x18001484 b22/b23), first GPS-side reads: BGF IP version 0x18c21010 (source expects 0x2060000), config 0x18c21014, GPS top-off state 0x18c0102c == 2, A-die top clock 5 0x18003134 b0 (busy b1), GPS_HW_MODE_EN 0x18003200 b0, MT6637 A-die TOP 0xB18 b1 (RF-SPI, sema 12), GPS_DIGCK_DIV_EN 0x18c21104 b4, TIA2 rc_sel 0x1c805030 &= ~0x33333; `gps 3` + L1 DSP: 0x18c73108 PWR_STAT 0 / OSC 0 / DIS_HW_RST_CNT 1, 0x18c00014 L1_ON b0 + SOFT_RST_B b5, power ack 0x18c01020 == 4, USRT 0x18c73004 (RX b0, TX b1, BYTEN b3 = 0), 0x18c73008 (TXIEN, NODAIEN), A2D1 0x18c73034 = 0x4e, A2DF3 0x18c73020 b3 -> **D2AF3 0x18c73024 b3 = "DSP ROM okay"** (waited up to 200 ms, time logged); `gps 0` L1 off (USRT off, DSP memories PDN, reset, off) + common off (A-die clock off, sleep protection on, L1 request off, function off, BGF off). Lines `SWEET GPS:`. Register map from the v050 headers by /home/claude/gps/work/regs.py (GPS bus 0x8000xxxx = 0x18C0xxxx). Not yet: LNA pins (GPIO16 L1 / GPIO17 L5, mode 6 = DSP control), interrupts (SPI 528-534), DMA rings in the GPS EMI, the /dev/gpsdl0 data path.
- **0310 result (sweetlog 29dd7a2f, 2026-12-08 23:15): GPS L1 DSP ROM OKAY.** `gps 1` (70.8 s): 0x18001210 = 0x10002 (restore done), 0x18001474/84 = 0x408000/0x808000, remaps 0x4000/0x1000 (Android LK leftovers), TIA gps_on 0x75, rc_sel 0. `gps 3` (87 s): every step ok: BGF on-top ack 0x3000001, off-top 0x1000001, sleep-protection status 0x8000, **BGF IP version 0x2060000** (= the source), GPS top-off 0x422 (ACTIVE), top clock 5 on, L1 power ack 0x44, **"L1 DSP ROM OKAY (D2AF3 set) after 40 us"**; after: 0x18c00014 = 0xf33, USRT 0x18c73004 = 0x24010133, 0x18c7300c = 0x22100030, D2AF = 0x8. `gps 0`: off fine; sleep protection 0x18001470/80 = 0xfd11 after (was 0xfd00 at boot). Wi-Fi unaffected (run 30 s line, 6 RSSI events). **Gap: A-die 0xB18 read 0 before and after writing bit 1.** conninfra (xagaforge conninfra/platform/mt6895/mt6895_pos_gen.c connsys_adie_clock_buffer_setting_mt6895_gen, run by conninfra_pwr_on for GPS before the GPS driver): A-die top_ck_en_0 on (wt_slp 0x18003120 b0, = wf_adie_top_ck), RF-SPI sema, 0xB18 (RG_TOP_XO_07, GPS/BT/FM XO_BUF) = 0x7 on / 0x0 when BT+GPS+FM all off, release, top_ck_en_0 off. Our write was without top_ck_en_0: fix in 0311. Data path still to port (~4k lines: hal/gps_dl_dma.c, gps_dl_mcub.c, gps_dl_isr.c, link/*, gps_each_link.c, lib/gps_dl_dma_buf.c, linux reserved-mem layout: icap buf, tx/rx dma buf per link + 4 KiB padding, met buf 32 KiB).
- **0311 (run 48168175777): /dev/gpsdl0, the L1 data link (polled).** Created by the Wi-Fi thread once (conninfra on); open = 0310 'gps 3' steps (refused while open: manual 'gps N'), D2AF bit 3 must be set, L1 LNA GPIO16 mode 6 (pinctrl gps_l1_lna dsp_ctrl; close: mode 0, output low), GPS wake-up 0x180601ac held, link thread (msleep 1 ms on gp_lock): MCUB D2AF read+clear first (bit3 RESET_DONE: TURNED_ON/WORKING -> RESET_DONE = ready to write; bit0 RAMCODE_READY -> WORKING unless d1 0xdead/0xbeef; 0xdeadfeed), RX: USRT STA 0x18c7300c bit3 (TX_IND, the DSP has data) -> D2A DMA2 (0x18c10200: CON 0x14 = 0x7801a, PGMADDR 0x2c, WPTO 0x0c, WPPT 0x08, COUNT 0x10 in words, START 0x18 b15, INTSTA 0x1c b15, ACKINT 0x20 b15, RLCT 0x24 words left) into EMI 0x7b956000 (8 KiB); end on INTSTA (full) or NODAINTB (bit1, cleared by writing 1); TX: A2D DMA1 (0x18c10100, CON 0x128016) from EMI 0x7b950000, whole words only, only from RESET_DONE on; GPS bus = 0x78000000 + (pa - 0x7b900000); EMI request 0x1801111c b0 while a DMA runs (release 1 then 0); host rings 64 KiB; read/write max 2048 bytes (GPS_DATA_PATH_BUF_MAX), blocking (IO_NDELAY -> EWOULDBLOCK); ioctl GPSDL_XIOC = _IOWR('G', 1, {u32 cmd, u32 pad, u64 arg, s64 ret}): 13/18/19 -> 0, 12 logged -> 0, else -EFAULT (as Android). Stats line every 10 s. A-die 0xB18 now as conninfra: top_ck_en_0 (0x18003120) on around it, = 0x7 at GPS on (before the remaps), GPS bit 1 later, 0 at GPS off. First build failed: thread_terminate is not visible to BSD code; a kernel thread just returns (Call_continuation -> thread_terminate).
- **libmnl host feasibility (2026-12-09):** mnld registers 18 callbacks with mtk_gps_sys_function_register (table at mnld 0x5fbb8: #0 0x3c954 gps controller/send_active_notify, #1 0x54b3c NMEA filter (GGA/RMC), #2 0x54ce8 mtk_gps_sys_nmea_output_to_mnld, #3-5 frame sync PMTK, #6 agps dispatcher, #7-11/#13 offload "not supported", #12 debug log pingpong, #14 mnld_main_socket, #15 do_hw_suspend_resume, #16 suspend_extention_set, #17 md_status_get (ioctl)), then mtk_gps_mnl_run(&cfg 0xa16f0, &cfg2 0xa1764) at mnld 0x43228; mnld copies "/dev/gpsdl0" into a char[32] config field and **libmnl opens it itself (__open_2)** and uses read/write/ioctl 7/8/9/12/13; Android's device has no poll (blocking reads). libmnl: relocations RELATIVE (1407 + .relr.dyn) and JUMP_SLOT (301) only, no TLS, 4 LOAD segments (4 KiB aligned: map as one RWX region). Imports also need: Linux errno numbers, bionic pthread/stat/dirent/sockaddr layouts, Linux-ABI variadics (printf family, sscanf, fcntl, ioctl, vsnprintf with a Linux va_list), epoll_create/ctl/pwait, timer_create, sigaction/__libc_current_sigrtmin, termios. iOS userspace builds: macOS runner + xcrun -sdk iphoneos (as tools/sweetgl/build-sw.sh, branch llvmpipe-test).
- **0311 result (sweetlog e188e284, 2026-12-09 00:05): /dev/gpsdl0 works.** `crw------- root wheel 20,0 /dev/gpsdl0`. `timeout 15 cat /dev/gpsdl0` (open 74.8 s, close 89.8 s): power-on ok, DSP ROM OKAY after 32 us, LNA GPIO16 mode 6, link thread: `d2a flag 0x8: DSP turned on -> reset done`; 10-s line (glued onto a backboardd line in the log: grep the raw bytes for "link: DSP") `DSP reset done; 0 bytes either way; 1 mailbox flags`; close: LNA mode 0, L1 off, common off, conninfra registers as after 0310's off. Wi-Fi unaffected. **Still open: A-die 0xB18 reads 0 before and after writing 0x7, also with top_ck_en_0 on** (the A-die chip id read at 0x2c works; check whether 0xB04/0xB08, written by the Wi-Fi bring-up, read back, i.e. whether XO registers are readable at all). The DSP sends nothing by itself in the ROM state: it waits for the RAM code from libmnl. Next: the iOS host for libmnl (ELF loader + bionic shim + mnld's config/callbacks), then feeding fixes to locationd.
- **0312 + sweetgps (2026-12-09): the libmnl host.**
  - Kernel 0312 (run 48175847088): ioctl 11 (clock flag) -> 0x21 (26 MHz co-TMS: DCXO 0x7f4 bit 0 = 0), 20 -> -EINVAL; writes padded with zeros to 4 bytes (gps_dl's 4-byte DMA mode, gdl_dma_buf_buf_to_entry); d_select for select/poll/kqueue.
  - tools/sweetgps (branch wp210-a55-step, workflow sweetgps, macOS runner, ad-hoc signed arm64 with dynamic-codesigning): elfload.c (one MAP_JIT RWX region; Android RELR + JMPREL; 888 `mrs TPIDR_EL0` -> `adrp` to a guard page holding the canary at +0x28), bionic.c (138 imports: errno/flags/signal/stat/dirent/sockaddr/clock-id translation, bionic mutex 40 B/cond 48 B -> pointer to a Darwin object + magic, timer_create SIGEV_THREAD -> thread, epoll -> kqueue, path map /data/vendor/gps -> /var/mobile/gps, /vendor/etc -> /var/mobile/gps/etc, /data/vendor/log/gps -> /var/mobile/gps/log), lvarargs.S (Linux variadic entry -> Linux va_list; lva_slots() rebuilds a Darwin va_list from the format), main.c (mnld-lite).
  - **mnld's setup (read from mnld 11_1.01):** main: chip id property persist.vendor.connsys.chipid ("0x6895"), A-die vendor.connsys.adie.chipid ("0x6637" -> mnl_config 3 -> chip version | 0xc0000000); `mtk_gps_get_chipset_capability({in,out})` (libmnl table of 13 chips at 0x6c1500; 0x6895/0x6637 = entry 6: +0 0x7ff, +8 GNSS mode 10, +0xe L5 1, +0x14 key 0xffff6895, +0x18 version 0x2d0); `mtk_gps_sys_function_register` (20 slots; required 0,1,3-9: 0 event, 1 app output, 2 NMEA (with "UseCallback"), 3/4/5 frame-sync PMTK738/736, 6 AGPS dispatcher, 7 ret, 8/9 log codec (ror 2 ^ 0x63 / ^0x63 rol 2), 10/11/13 offload, 12 debug log, 14 main socket, 15 hw suspend, 16 clock extension). linux_gps_init: open /dev/gpsdl0 (and /dev/gpsdl1 if L5), fd into driver_cfg+0x280/+0x284; ioctls 11 (clock), 10, 16 (LNA pin), 21 (MD status); `mtk_gps_delete_nv_data(bits)`; `mtk_gps_mnl_run(init 0x74, driver 0x434)` -> 18 = ok (libmnl's own threads read/write the fd).
  - init_cfg: +0 if_type 1, +8 datum 0, +0xc dgps 2, +0x14 pps_duty 100, +0x17 clock type 0xfe (co-clock), +0x18 drift 2000, +0x1c 26 MHz, +0x20 115200, +0x24 fix interval 1000, +0x2c chip version, +0x30 L5 version, +0x34 key, +0x3c L5 key, +0x44 GNSS mode, +0x48..0x57 C0/C1/initU/lastU (MD NVRAM CALIBRAT/ML4A_000, 16 bytes @160 for 0x6895; @64 only for 0x6893/0x6855/0x6789), +0x58 1, +0x60 LNA pin, +0x66 1, +0x70 MD status.
  - driver_cfg: +4 DebugType 0x10, +5 nv file, +0x23 ofl nv, +0x41 debug log path (128), +0xc1 dsp port, +0xdf dsp2 port, +0xfd "UseCallback", +0x11b nmea-in port, +0x139 data dir, +0x157.. EPO/QEPO files (48 each), +0x27c CRTU, +0x280/+0x284 fds, +0x28c/+0x290 log sizes, +0x298 HAL version, +0x2b6 mnld version, +0x2d4.. MTKNAV/QEPO_GA, +0x394 ext header {0x396, 0x9e, 0xaa55, 0x102}, +0x39c ADC EMI address, +0x3a4/5/6 suspend, +0x3ec "/vendor/etc/", +0x40a data dir, +0x428 RF path loss.
  - First run: L5 patched out of the chipset table (only gpsdl0 exists), options in /var/mobile/gps/gpshost.conf (`run`, `l5`, `delete`, `prop K V`, `init OFF VAL[:size]`, `drv`, `drvstr`, `trace`). libmnl.so and MNL_Config.xml go to the user directly (proprietary, not in git): /var/mobile/gps/libmnl.so, /var/mobile/gps/etc/MNL_Config.xml.
- **sweetgps runs 1-3 (2026-12-09).**
  - Run 1: stack protector fired in libmnl 0x53e1a8 (tty speed setter on the DSP fd): b_tcgetattr zeroed 60 bytes into bionic's 36-byte termios. Fixed (36).
  - Run 2/3 (sweetgps 48233192850/48235012587): libmnl loads (1708 relocations, 0 imports missing), configs validated (driver_cfg ext 0xaa55/0x0102), DSP RAM code download (12 x 0xfe0c, each acked 0xfe32), DSP WORKING, NMEA every second, $PMTKAGC non-zero, clean stop. But event 10 (MNL restart) every ~20.07 s after each MNL start, DSP re-downloaded each time (kernel: working -> reset done), NACQ 0 / no GSV / no fix.
  - DSP link framing: `aa f0 LEN8 SEQ/FLAGS TYPE16 ... aa 0f` (byte 3 is a sequence nibble in DSP->host frames, so a u16 length is wrong); DSP->host payloads are scrambled (0xca fill). Host->DSP per second: fe03 x2, fe05 x2, fe00/fe10/fe11/fe01/fe1c; DSP->host per second: fe42, fe62, fe43, fe61, fe2c, fe30/fe29, fe41.
  - **Cause of the 20 s restarts (debug log, run 3): no co-clock calibration.** With C0/C1/initU/lastU = 0 libmnl's TSX model (`$INT1,idx,U,ppm,C0,-0.25,0,0.000099,..,30.5` = cubic around 30.5 C; thermistor U ~0.323, ~41.4 C) does not know the crystal's offset and sweeps C0 = +36, -36, 0, +12, -12, +24, -24 ppm (index 5, 6, 0, 1, 2, 3 seen; the index survives in mtkgps.dat), one hypothesis per 20 s, ending each with mtk_gps_set_param(MTK_PARAM_CMD_RESTART = 5) -> event 10 (libmnl 0x52ebd4) -> DSP reset. Search window per hypothesis = hw_Clock_Drift (2000 ppb: `PMTKIDB,..,ClkDriftDev,0.000002,2000`), so 12 ppm steps leave gaps. No hypothesis found a satellite in 140 s (phone probably indoors too).
  - mnld (linux_gps_init 0x41f00): reads 16 bytes from /mnt/vendor/nvdata/md/NVRAM/CALIBRAT/ML4A_000 at 160 (chip 0x6895) into init_cfg+0x48; AP NVRAM GPS record (libnvram, 52 bytes: dsp_dev[20], u32 tcxo_hz @0x18, u32 tcxo_ppb @0x1c (u16), u8 tcxo_type @0x20, u8 lna_mode @0x21, C0..lastU @0x24 used only for 0x6570/0x6580) -> init_cfg +0x1c hz, +0x18 ppb (0 -> 2000), +0x28 LNA, +0x17 type (then overridden by gps_dl's clock flag).
  - sweetgps f388e67 (run 48236969827): reads SG_ROOT/ML4A_000 (@160) and SG_ROOT/GPS_NVRAM (52-byte record) when present, logs `cal:` lines; `cal 0` in gpshost.conf disables. Next: pull ML4A_000, APRDEB/GPS and /data/vendor/gps (Android's learned mtkgps.dat) from Android, plus mnld's logcat line `init_cfg.C0 = ...`, then a run near a window/outdoors.
  - **Android files (2026-12-09 07:42):** ML4A_000 is 216 bytes (header "LID" "000", LID 0x4c6, record size 0x10 at +0x10; 32-byte digest at 96 and 184). The record at 160 = four floats: **0.75394, -0.25392, 0, 9.85e-05** = the TSX cubic c0..c3 (libmnl's defaults are c1 -0.25, c2 0, c3 0.000099; only c0 was unknown). At 41.4 C that predicts about -1.9 ppm, inside the sweep's "0" hypothesis (-2.5 +-2 ppm), so run 3 also had no sky view (or an RF problem). APRDEB/GPS is 54 bytes: "/dev/stpgps", +0x14 1, tcxo 26000000 Hz, ppb 0 (-> 2000), type 0xff, LNA 0, C0..lastU 0, checksum aa 59: the same as sweetgps's defaults. Android's /data/vendor/gps: mtkgps.dat/cache.dat (95784 B, version string 24102301 = same libmnl), EPOHAL.DAT, QEPO.DAT, QEPO_BD/GA, MTKNAV.DAT/.MD5 (assistance downloaded by Android), MNL_Config.xml identical to ours. mnld's `init_cfg.C0` logcat line not present (user build).
- **sweetgps run 4 (2026-12-09 07:49, sweetgps f388e67, Android's ML4A_000/GPS_NVRAM + /data/vendor/gps copied in, 300 s; where the phone was not yet confirmed):** `cal:` lines (C0 0x3f410204 = 0.7539, C1 -0.2539, lastU field = 9.85e-5), libmnl `$1TSTC0C1,0,0.753937,-0.253896,...`, `$INT3,0.989891,-0.253896,0,0.000099` (C0 refined from Android's mtkgps.dat), `$PMTKIDB,IDBss,D,-0.948,Age,459,ClkDriftDev,0.1` (Android's stored drift, 459 s old), drift -0.85 ppm, **no restarts** (event 10 gone), last position + MTKNAV/QEPO loaded: GSV lists 13 GPS SVs with elevation/azimuth, **but no SNR on any, NACQ 0 for 300 s, no fix**. Host->DSP per second: ~33 fe02 search commands (plain: SV id, system 0x01 GPS / 0x10 / 0x20, Doppler/code words), fe03/fe05/fe10/fe11/fe1c/fe00/fe01; DSP->host: fe42/fe62/fe43/fe28/fe29 (x2-6)/fe30/fe37/fe4e/fe61/fe2c, payloads XOR 0xca. Link framing corrected: length is 12 bits (byte2 | (byte3 & 0xf) << 8), byte3 >> 4 a sequence (tools: /home/claude/gps/tools/capdecode2.py). TACC stays 9999000 (time source 0). PMTKAGC 2100-2650 / 5500-6000, gain 115.
  - Clock/power chain compared with Android source: conninfra RC osc control (0x18001340/48/50/54), wt_slp GPS_CK 0xafc0a0c / RFBUF 0xfc / L5 0xf8, VANT18 on, LNA GPIO16 mode 6 (= pinctrl gps_l1_lna dsp_ctrl, Android uses the same), A2D1 0x4e, TIA rc_sel 0: all as Android. Android's eLNA-pin ioctl 16 is compiled out (#if 0), so init_cfg+0x60 = 0 there too. Still unverified: A-die 0xB18 (reads 0 after writing 0x7), MT6685 XO_RFCK1B (srclken-rc gps-ctl/bt-ctl = XO_RFCK1B; wifi-ctl = XO_BBCK2): DCXO_EXTBUF7_CW0 0x7a0 (mode [1:0] 0 SW/1 HW1/2 HW2/3 co-buf, EN_M bit 2), voters XO_BUF_CTL6 0x558/0x559, status via auxout sel 15 (RGMON_CW1 0x7c3) -> RGMON_CW2_H 0x7b5 bit 1; srclken-rc M06 (gps) cfg 0x1c00d038, req status 0x1c00d12c.
- **0313 (xnu run 48241761971): GPS RF dump + experiments.** `SWEET GPS: RF before|L1 on|running:` lines (open before power-on, after L1 on, 20 s in): MT6685 0x7a0/0x558/0x559/0x79b/0x54e/0x54f + auxout(15) RFCK1B/BBCK2 status, srclken-rc cfg 0x00-0x5c and sta 0x100-0x14c, A-die 0x2c 0xa00 0xa0c 0xafc 0xfc 0xf8 0xb00 0xb04 0xb08 0xb18 0x3c 0x90 0x94 0xa0 0x160 0xc8 0xa10, wt_slp. `gpsx N` in /dev/sweetctl (next open): bit 0 XO_RFCK1B forced on in SW mode (0x7a0 mode 0 + EN_M, restored at close), bit 1 L1 LNA forced on (GPIO16 mode 0, DOUT high). Test: notes/scripts/gps5.sh (three 120-s runs, gpsx 0/1/3, results in /var/mobile/gps/run5).
- **0313 first image built with the wrong ADT (2026-12-09 08:39, log 5ea7fa4a):** my build steps said `wp210.adt` (the stale "Boot images" section). Result: no /arm-io/wlan node, so launchd never started wifid (Settings: Wi-Fi off, switch dead; the kernel link itself was up, 192.168.68.63), and CPUs in DT order (cpu1 mpidr 0x100, A55s, instead of 0x400). Every earlier boot today had `exec wifid`. Rebuilt as `wp210-boot-0313w.img` with notes/adt/wp210-bigfirst-wlan.adt (sha256 09487b77…). The Boot images section now names that ADT.
- **0313w run 5 (2026-12-09 ~08:55, log c6471b67, gps5.sh, 3 x 120 s: gpsx 0, 1, 3):** wifid back (`exec wifid`, cpu1 mpidr 0x400) = the ADT fix confirmed. GPS: all three runs 13 SVs predicted, **no SNR, NACQ 0**; AGC averages 2736/2757/5784/5793 (gpsx 0), 2382/2379/5869/5870 (1), 2408/2390/6022/6026 (3).
  - MT6685: 0x7a0 = 1 (XO_RFCK1B mode HW1, EN_M 0), voters 0x558/0x559 = c0/03, BBCK2 0x79b = b9, auxout(15) = 0x87 0xf2: **RFCK1B ON** (and BBCK2) before GPS is even opened; forcing SW-on (0x7a0 -> 4) changed nothing.
  - srclken-rc: cfg 0x110 104014e5 1010 0 190 1900190 8 400f, M00..M13 cfg 1c029c92 1c015c92 1c015c92 1c080c92 1c015c92 1c029c92 1c029c82 (M06 gps) 1c029c82 (bt) 1c029c82 1c029c82 c84 1c029c82 1c029c92 1c029c92; sta 0x104 ab3f -> ab7f and 0x108 2b3f0100 -> 2b7f0040 when L1 is on (bit 6 = a request appears), REQ_STA words c0208963 / c0201120.
  - A-die: 2c 66378a01, **b00 fc000000, b04 fe000000, b08 e0000000 read back (the Wi-Fi XO buffers), but b18 = 0 before and right after writing 0x7**; a00/a0c/afc/fc/f8/3c/94/c8 = 0, 90 = 0x27, a0 = 0x26, 160 = 0x3f, a10 = 0x800000c5. wt_slp: 0x10-0x24 BG addrs a03c a03c ab00 ab00 ab00 a0c8, BG_ON3-5 c0000000 f8000000 fc000000, BG_OFF1/2 57400000, OFF5 c4000000, 0x70-0x98 as programmed, CK_STA 0xa8 = 0x203, TOP_CK_5 0x134 = 1 with L1 on, 0x200 = 1.
  - LNA forced high (GPIO16 mode 0, DOUT 1) changed nothing either (AGC the same).
  - Found one Android difference: conninfra_pwr_on(GPS) sets bit 2 of the sysram radio status 0x18053834 (consys_subsys_status_update; BT 0, FM 1, GPS 2, Wi-Fi 3; semaphore 23). We only had Wi-Fi's 0x8.
- **0314 (xnu run 48248798775):** GPS bit 2 set in the sysram radio status before the A-die XO write (cleared after GPS off), logged `sysram radio status X -> Y`; A-die dump widened (0xb0c-0xb20, WF/BT wt_slp targets 0xa04/0xaf4/0xa08/0x9c/0x8c/0xf0/0xf4), two lines.
- **Android reference (2026-12-09 18:24, GPSTest):** at the window: 3D fix, 5 m, 49 in view / 21 used, C/N0 up to 40; at the PC: nothing (indoors). So the spot is fine and iOS hears nothing where Android gets a fix. Android dmesg (grep gps…, only the last ~15 s survived): `GDL-0` (L1) **and `GDL-1` (L5) both active**: L1 reads ~8 x 512 B in bursts per second, L5 likewise; L1 writes per second 168/98/~995/249 B, L5 248/178/98/~620 B. We run L1 only (capability L5 patched 1 -> 0, no /dev/gpsdl1). mnld decides L1-only from MNL_Config.xml `<feature>L1Only` (config/setting 0 on this phone), from mnl.prop, or from the A-die type (log "L1 ONLY set be true/false adie(... 3:6637)"); also `vendor.debug.gps.support.l5`, and an "open L5 LNA" ioctl. Test sent: MNL_Config-L1only.xml (L1Only config 1 / setting 1) into Android's /data/vendor/gps/MNL_Config.xml, mnld restarted, GPSTest at the window: does L1-only get a fix on this hardware?
- **Android L1-only result (2026-12-09):** with MNL_Config.xml L1Only = 1 and mnld restarted, GPSTest at the window: 3D fix, 2 m, 47 in view / 18 used; dmesg then shows only `GDL-0` (11 lines, no GDL-1). **L5 is not needed for a fix on this hardware.** (Backup of Android's file: /data/local/tmp/MNL_Config.xml.bak, to be copied back.)
- **0314 run 6 (2026-12-09, log f967f48a, gps6.sh: one 180-s run, gpsx 0, at the window):** wifid ok, cpu1 0x400. `SWEET GPS: sysram radio status 0x8 -> 0xc (GPS on)`, back to 0x8 at off. Still **no satellites**: host.log at 176 s `fix 0, 0 used, 12 in view`, no GSV entry with an SNR. RF dumps identical before / L1 on / running: MT6685 0x7a0 = 1, RFCK1B on; A-die b00 fc000000, b04 fe000000, b08 e0000000, b0c fc000000, b10 41065aaa, b14 d1ffa499 read back; b18/b1c/b20 and the wt_slp targets a04/af4/a08/9c/8c/f0/f4 read 0 (most likely write-only or not readable through this path, so a 0 there proves nothing); a10 = 0x800000c5. wt_slp 0x134 = 1 with L1 on. gps_dl source (gps_dl_hw_gps_adie_force_off): A-die 0xA10 is a status register ("bit3 for 0xA0C", "bit4 for 0xAFC") and 0xFC[1:0] are GPS force-off bits; our 0xa10 has bit 3 = 0 and bit 4 = 0. v050 common_on (B18[1], GPS_DIGCK_DIV_EN, BPLL no-op) matches our port. Ruled out so far: PMIC RF clock, LNA pin, radio status bit, calibration/time/ephemeris/position, L5.
- **Next: Android's libmnl debug log for a line-by-line comparison** (RF/AGC lines, the DSP config exchange at start, search results). mnld 11_1.01 has MTK's DebugLogger interface on the abstract AF_UNIX datagram socket `mtk_mtklogger2mnld` (handler 0x4f0cc, answers to `mtk_mnld2mtklogger`): `set_storage_path,DIR/` sets the base to `DIR` + `debuglogger/connsyslog/gpshost/` (528fc; the base is not created, only the per-session dir), `deep_start` (10-byte prefix compare) sets gps_debuglog_state 0x5fcec |= 0x11 (default 0x10), vendor.gpsdbglog.enable=1, makes `CSLog_YYYY_MMDD_hhmmss/` and the file prefix `GPS_HOST`, and calls mtk_gps_set_debug_type(state) if GPS is running; linux_gps_init copies the state into the libmnl config at start (0x43180), so sending it before GPS starts logs from the beginning. `deep_stop` ends it. 0xa3118 bit 0 (set nowhere we found, cleared by set_storage_path) selects the HIDL/logd path instead of the file. Tool: /home/claude/gps/mnllog/mnllog.c (static arm64, no libc, 3 KiB; `mnllog MSG` sends MSG with its NUL, prints the answer). mnl.prop `debug.dbg2file` (config 0xa1018 + 0x178) is another switch; not traced.
- **Android debug log, attempt 1 (2026-12-09 19:03-19:07):** `set_storage_path` + `deep_start` accepted (vendor.gpsdbglog.enable 1, path .../CSLog_2026_1209_190327/), GPS ran ~19:05-19:07, libmnl's debug log flowed (~81 KB every 3 s, logcat `mnld2logd_write_gpslog_subpackage: send total N bytes`), but **no file**: with 0xa3118 bit 0 clear mnld is in "logger" mode and sends everything through LbsLogInterface_writeLog (AF_UNIX dgram client to abstract `mtk_lbs_log_v2s`, served by lbs_hidl_service, which relays to MTK's DebugLoggerUI over HIDL; no app here, so it is dropped). mnld's answer to `mtk_mnld2mtklogger` failed to connect (likely SELinux mnld -> magisk). pingpang_write: FILE* NULL -> logd, else fwrite.
- **mnld "silent log mode" (writes the file itself):** at every GPS start (mnld_gps_start_impl 0x41cc0) mnld re-reads mnl.prop (/data/vendor/gps/mnl.prop, then /sbin/mnl.prop; key=value lines, '#' comments) into config 0x5f998, and if config+0x214 != 0 or **/data/vendor/gps/silentGnssLogging exists**: "go to silent log mode": file base /data/vendor/gps/gpsdebug.log, both log dirs /data/vendor/gps/, 0xa3118 |= 1 (file mode); then state |= `debug.dbg2file` (config+0x178, 0x5fb10; 0 clears bit 0 instead). The debug-log thread is created at GPS start (0x43174 -> 0x515f0) and opens `gpsdebug.log_YYYY_MMDD_hhmmss` (".enc" only if ro.vendor.mtk_log_hide_gps = 2 or config 0x5fb80 = 2). Recipe: `echo debug.dbg2file=1 > /data/vendor/gps/mnl.prop`, `touch /data/vendor/gps/silentGnssLogging` (gps:system 660), restart mnld; remove both afterwards. (persist.vendor.radio.mnl.prop chars 2/3/4 also set dbg2file/debug_nmea/+0x1a8.)
- **Android libmnl debug log captured (2026-12-09 19:16-19:19, silent mode, L1-only, at the window, fix):** /data/vendor/gps/gpsdebug.log_2026_1209_191643.nma, 4.5 MB plain text (same format as our mnl-dbg.bin after dbgdecode); kept locally only (contains the position). Silent mode also leaves an MPE sensor log se_ut_<time>.txt in /data/vendor/gps. Compared with run 6 (dbg6.txt): start-up identical (XML config, InitCfg 1,115200,115200,26000000,254,0,0,0.753937,-0.253896,23,63, `BotUrV2,L1,RFG,7,0,3F,0,10,0,0,2,95,68`, BootDSP, ClkType 254, CAIC defaults), **AGC the same** (Android PMTKAGC 2442-2839 / 5819-6522 gain 116-118, ours 2191-3018 / 5427-6212 gain 116-120): the RF front end delivers the same signal level on iOS. **Differences:** (1) UInitCf x = init_cfg+0x2c: **Android 0x800002d0, ours 0xc00002d0**. mnld 0x42b9c: chip version | table 0x1b1e4 {0x80000000, 0x40000000, 0xc0000000}[ACC_SNR - 1], where ACC_SNR is mnl.prop's key (config 0x5f998 + 0x1d4 = 0x5fb6c, default 1); my "A-die 3 -> 0xc0000000" was wrong. Only our log prints `$ACCSNR` (libmnl 0x675810, gated by a debug flag bit 4), `$TSXMDFQ`, `$SUNM[0]`. (2) MNLop sv_type_agps_set 255 (Android) vs 0. (3) `$PMTK764,0,0,0,4,0,917648,4,128,3,8388741,5,128,1` vs `$PMTK764,0,0,0,0,0`. (4) Android logs `MSG,lpmode,3,3,1,3` (mnld_gps_lp_mode_sync), `enable full tracking,0,GLP,1`. (5) Ours: RTC invalid (LHRTC 850149516, "RTC compensate fail"), system time used. Android: SUNM 24-33, GBGSV/GAGSV/GLGSV with SNR.
- **Test 7 (notes/scripts/gps7.sh):** run 6 again with `init 0x2c 0x800002d0` in gpshost.conf (restored after), results in /var/mobile/gps/run7.
- **Test 7 result (2026-12-09 19:29-19:32, run7.zip + sweetlog7): FIRST GPS FIX ON iOS.** With init_cfg+0x2c = 0x800002d0 (UInitCf x -2147482928, as Android; `$ACCSNR` lines gone): first C/N0 values ~74 s after start (GPS PRN 26 up to 37.8 dB-Hz, 31 27.4, 28 23.9, 16 19.4, 18 18.3), **fix at t+166 s, 6 then 5 satellites used, HDOP 5.0-6.7**, GSA 2D. Only GPS satellites heard (no GLONASS/Galileo/BeiDou C/N0; Android hears all four). Fix about 570 m from Android's fix at the same spot and altitude about -300 m (Android about +31 m): a weak first solution (few satellites, poor geometry) that was still drifting when the run ended. "In view" dropped from 12 to 1-3 between t+81 and t+161 (libmnl reset its visibility list?). AGC 3039/3068/6119/6216, gain 123. SUNM up to 8. Link stats normal. **So the ACC_SNR bits (mode 3) were the cause of runs 1-6 hearing nothing.** sweetgps default fixed: 721de69 (ver | 0x80000000), workflow run 48363743457. Next: longer runs (does it converge, do other constellations appear?), compare acquisition speed with Android (Android: fix within seconds, warm), then feed fixes to locationd.
- **Rule (user, 2026-12-09): C:\Users\artzi123\Downloads\wp210-shim is the working folder for everything** (downloads, scripts, results): every command (adb push/pull, scp, ssh output files, zip) uses paths relative to it, never %USERPROFILE%\Downloads.
- **Test 8 (2026-12-09 19:40-19:50, run8.zip + sweetlog8, 600 s, init 0x2c 0x800002d0 confirmed in UInitCf): no satellite heard at all.** Cause: the clock. libmnl's `$est_clk_drift ... HL_ClkDrift` (ppm): run 7 searched around +0.54..+0.60 (TSX model) with a wide window (stored drift 42435 s old) and found the satellites at **-2.65 ppm**, i.e. ~3.2 ppm below its model; the fix then stored -2.587 (`$start_CFOA ... ClkDrift -2.587`). Run 8 started with that drift only 545 s old (ClkDriftDev 0.1, narrow window) but its search centre followed the TSX model again (-0.04 rising to +0.68 as the phone warmed), never near -2.6 -> nothing in 10 min. Android at the window: HL_ClkDrift +1.7..+2.25 ppm at a thermistor temperature ~28.7 C (iOS 31.5-32 C, U 0.418-0.425 vs Android 0.426-0.456), C0 learned 1.1985 (INT4). So the iOS crystal runs ~3.5-4 ppm lower than on Android at a similar temperature. Suspect the DCXO trim: MT6685 RG_XO_CDAC_FPM ("CAPID") = DCXO_CDAC_CW1 0x7c0 (8 bits), DCXO_AAC_CW1 0x7c2 (MediaTek gps_meta_capid_util chip/mt6685_pmic_chip.c, Samsung a05m vendor modules). The phone's preloader loads it ("MT6685 load DCXO CAPID done! CAPID=0x%x", "md_capid: 0x%x, md_aac: 0x%x"); the modem image has "set_capid="; Android's clkbuf.ko shows it in /sys/kernel/clk_buf/clk_buf_capid ("dcxo capid: 0x%x", writable). Plan: read Android's value, read iOS's (0315), set iOS to Android's.
- **0315 (xnu run 48368012677):** RF dump "before" adds the whole MT6685 DCXO block 0x780-0x7cf (two lines), and 0x7c0/0x7c2 in every RF line; sweetctl `capid N` (decimal 1-255 writes 0x7c0, 0 logs; `SWEET GPS: DCXO CAPID (0x7c0) old -> new`). sweetgps 721de69 built (run 48363743457).
- **CAPID found (2026-12-09 20:01, Android):** `/sys/kernel/clk_buf/clk_buf_capid` = **dcxo capid: 0x92** on Android. The preloader log (/proc/pl_lk, searched for CAPID/DCXO/AAC): `[platform_read_cali_data] Get ccci_rpc sign: , sign_1:` / `md_capid: 0x0, md_aac: 0x0` -> `MT6685 read DCXO CAPID=0x88`, `AAC=0xF`, `load DCXO CAPID done! CAPID=0x88`: the preloader cannot read the modem's calibration and loads the default 0x88; the modem later sets the calibrated 0x92 on Android. iOS has no modem, so its crystal runs untrimmed at 0x88 (to be confirmed by 0315's dump) = the ~3.5-4 ppm offset. clk_buf_ctrl on Android: RFCK1B SW ctl 1, en 0, voter 0x3c0; BBCK2 voter 0x3c0; DCXO_CONN_ADDR0/1 0x149c/0x149b WDATA 0x10; pmif0 mode_ctrl 0x225d. Test 9 (notes/scripts/gps9.sh): `capid 146` + Android's fresh /data/vendor/gps files, 300 s. If it works: make sweetgps (or boot) set CAPID 0x92 every time (value per device, from the modem's NVRAM calibration; this phone 0x92).
- **Test 9 result (2026-12-09 20:32-20:37, kernel 0315, run9.zip + sweetlog9; no Android state files copied): GPS WORKS.** `SWEET GPS: DCXO CAPID (0x7c0) 0x88 -> 0x92 (asked 0x92), AAC (0x7c2) 0x2f`; DCXO block at open: 0x780 18 20 10 10 00 6d 00 08 00 07 a2 01 ... 0x79a b9 b9 b9 b9 b8 08 01 10 01 00 10 10 10 00 / 0x7b5 2c ... 0x7bc 5b 1d bf 20 92 ff 2f 4f ... 0x7c3 4a 29 a5 24 49. HL_ClkDrift now -0.38 -> +0.42 ppm (tracks libmnl's TSX model; no more ~3.5 ppm gap). Satellites heard from t+16 s (1, rising to 6 by t+76), **first fix t+106 s** (5 sats, HDOP 6.9), lost 136-196 s, back at 211 s with 6-7 sats HDOP 3.6-3.8 to the end; position converging: 183 m from Android's fix at the start -> 52 m at the end (altitude -58 -> +19 m, Android +31). Heard: GPS only, 7 SVs, C/N0 16 34.8, 27 29.1, 26 26.1, 15 18.7, 23 18.2, 10 16.5, 31 14.6. GLONASS listed in GLGSV (positions) but no C/N0; no Galileo/BeiDou in GSV. EPO all invalid (`$NV_GPS_EPO,00000000`, QEPO_Request NoEPH), so no assistance: Android downloads EPO/QEPO (incl. BD/GA) over the network. Wi-Fi fine after the CAPID change (-55..-59 dBm, 0 failed). **Cause chain closed: (1) ACC_SNR bits 0xc0000000 -> 0x80000000, (2) crystal trim 0x88 -> 0x92 (no modem on iOS).**
- **sweetgps 6th commit (run 48376736839):** `capid N` conf option, default 146: at start writes "capid 146" to /dev/sweetctl (needs kernel 0315+; "capid 0" skips). Next: (a) assistance data: EPO/QEPO download over Wi-Fi (Android's mtk_agpsd/mnld EPO downloader: URLs and file format to find) or copy from Android, for GLONASS/Galileo/BeiDou and faster fixes; (b) feed fixes to locationd; (c) set the CAPID at boot in the kernel (Wi-Fi gets the calibrated clock too), ideally read from the modem NVRAM calibration rather than hard-coded.
- **Assistance data (2026-12-09 21:00):** mnld downloads with libcurl from https://sgepodownload.mediatek.com/ (sfepodownload after 2 tries), URL = server + file + "?retryCount=N", no credentials, SSL checks off (getEpoUrl/getQepoUrl/getMtkNavUrl at mnld 0x485f0/0x4c8xx/0x4d6xx; curl options 10002 URL, 64/81 = 0, 99 NOSIGNAL, 13 TIMEOUT 60, 20011/10001 write, 10102 encoding). Files: EPO_GR_3_1.DAT (GPS+GLONASS 3 days, 48384 B; EPO_GR_3_2..10 / EPO_GPS_3_x later days, merged into EPOHAL.DAT), QG_R.DAT -> QEPOHAL.DAT, QBD2.DAT -> QEPOTMP_BD.DAT, QGA.DAT -> QEPOTMP_GA.DAT, MTKNAV.DAT (+ .MD5) -> MTKNAVHAL.DAT; then libmnl's no-argument agent functions (mtk_agps_agent_epo_file_update, _qepo_, _qepo_bd_, _qepo_ga_, _mtknav_file_update; -1 = fail) read the files named in driver_cfg; mnld unlinks the HAL file on success (linux_gps_init 0x4328c/0x43510 right after mtk_gps_mnl_run). The user's PC fetched EPO_GR_3_1.DAT (48384 bytes) with plain curl: no key needed. sweetgps agps.c (CFNetwork, thread, wait <= 25 s, stamps agps-FILE.stamp, refetch EPO after 24 h, others after 1 h; inject after mnl_run), options `agps 0|1`, `agps_wait N`. Build 48383483480 (macOS runner capacity: two macos-15(-intel) runs were never picked up and got cancelled; macos-14 is no longer supported). Test 10: notes/scripts/gps10.sh.
- **Test 10 result (2026-12-09 21:17-21:22, run10.zip + sweetlog10): assistance download works.** `capid: 146 -> /dev/sweetctl: ok`; QG_R/QBD2/QGA/MTKNAV fetched over Wi-Fi in < 1 s each (HTTP 200, 4032/2736/1728/25768 B); an old EPOHAL.DAT (808 min, from the morning's Android copy) was used instead of downloading EPO (the HAL-age rule; fixed by removing it: libmnl took it and it was unlinked); all five agent updates -> 0 (`[AGT],updonUpdates EPO/QEPO/QEPO BD/QEPO GA/XEPO file done`). **First fix t+36 s** (3 sats, was 106 s), 4-7 GPS sats used, HDOP 2.2-3.5 after 2 min, 14-57 m from Android's position, altitude 45-54 m. Still only GPS heard (PRN 16 33.1, 27 33.0, 10 20.4, 26 18.2, 23 14.1); GLGSV listed without C/N0; no GAGSV/GBGSV at all, although the DSP gets fe02 searches for systems 0x01, 0x10, 0x20 (and 0x02). Android logs `XEPO inject` and `AidBDEP SV ...` (BeiDou EPO aiding), we don't. **Cause found: libmnl's MNLop `sv_type_agps_set` = init_cfg+0x64 (u16; mtk_gps_init ldrh [x24,#0x64]); mnld 0x42d14 copies its 0xa1004 there (set by agps_settings_sync, CMD_SWITCH_CONSTELLATION = mtk_gps_set_param 58 while running); Android 255, ours 0.** Other init_cfg stores in mnld (0xa16f0..): +0x58 1, +0x5c PDN, +0x60 LNA pin, +0x66 1 if [0x5f5f4] != 1, +0x67 0 when [0xa13a4] & 5 (else see 0x43368). sweetgps c-commit sets 0x64 = 0xff by default; test 11 (notes/scripts/gps11.sh) uses `init 0x64 255:2` with the installed build.
- **Test 11 result (2026-12-09 21:34-21:40, run11.zip + sweetlog11): ALL FOUR SYSTEMS.** MNLop now `sv_type_agps_set,255`; fresh downloads (EPO_GR_3_1 48384, QG_R, QBD2, QGA, MTKNAV, all HTTP 200 < 0.1 s), all agent updates -> 0. **First fix t+16 s**, 6 sats at 21 s, 9-10 used from ~60 s, HDOP 1.7-2.2, altitude 35.5 m (Android 30.6), position 27-47 m from Android's average at the window (phone placement differs). Heard (libmnl debug GSV, best C/N0): GPS 8 (38.9), GLONASS 3 (35.3), BeiDou 7 (32.5), Galileo 1 (36.5); Android at the same spot: 9/4/8/4 (41.1/38.3/38.3/37.1). GNGSA uses GPS 27/16/08, GLONASS 88/78/79, Galileo 16, BeiDou 34/24/31. Note: sweetgps's nmea.txt has empty `$GLGSV` lines and no GA/GB GSV (the libmnl debug log has them): an NMEA-callback output quirk to fix. **GPS on iOS works like Android's now.** The phone's gpshost.conf keeps `init 0x2c 0x800002d0` and `init 0x64 255:2` (the next sweetgps build has both as defaults). Next: feed fixes to locationd so Maps uses them; fix the GSV output; L5 later.
- **L5 port (2026-12-09 21:50, user: "lets do the l5 first"):** gps_dl v050 L5 = L1's blocks at fixed offsets: USRT APB 0x18c83000 (L1 0x18c73000), RGU 0x18c00214 (bit 0 ON, bit 5 SOFT_RST_B), power state 0x18c01024 (CS == 4), RGU_GPS_L5_MEM_PDN_DELAY_DUMMY_NUM 0x18c00360[19:16] = 0xc after the ack, DSP memories 0x18c00248 PRAM PDN (0x3ff) / 24c SLP / 250 XRAM PDN (0xf) / 254 / 258 YRAM PDN (0x3ff) / 25c (off: PDN all set, SLP 0), DMA3 A2D CON 0x328016 / DMA4 D2A CON 0x27801a (0x18c10300/0x18c10400), EMI tx_dma_buf[1] 0x53000 / rx_dma_buf[1] 0x59000 (12 KiB slots), LNA GPIO 17 mode 6 (pinctrl gps_l5_lna@1 pinmux 0x1106), USRT A2D1 0x4e + A2DF3 -> D2AF3 ROM okay as L1. AON power state 0x18c73108 shared. L5 RF on the A-die is switched by the wt_slp sequencer (target 0xf8), nothing in gps_dl.
  - **0316 (xnu run 48390758568):** struct gp_link gp_lk[2] (L1, L5) for all the data-link code; /dev/gpsdl1 = minor 1; GPS common on with the first open link, off after the last close (gp_dsp_on_steps/gp_dsp_off_steps per link, gp_common_off_steps); one polling thread for both; EMI request bits per link (1/2 L1, 4/8 L5); `gps 4` = common + L5 DSP by hand. Logs now say `L1 ...`/`L5 ...` (`SWEET GPS: link L1: DSP working ...`, `L5 DSP ROM OKAY`).
  - **sweetgps (run 48390922533):** conf `l5 1` opens /dev/gpsdl1 after gpsdl0 (falls back to L1 if it fails), fd at driver_cfg+0x284, chipset table L5 = 1, init_cfg +0x30/+0x3c L5 version/key; bionic: both fds get the ioctl translation, capture byte 5 = link (0 L1, 1 L5); NMEA buffer 512 -> 8192 (the four systems' GSVs were cut: the empty $GLGSV lines). Test 12: notes/scripts/gps12.sh (15-s L5-alone bring-up with cat, then 300 s with l5 1).
- **Test 12 result (2026-12-09 22:09-22:17, run12.zip + sweetlog12, kernel 0316): L5 WORKS.** `/dev/gpsdl0 (L1) and /dev/gpsdl1 (L5) ready`; L5 alone (`cat /dev/gpsdl1`): common on, `ok: L5 DSP power ack (state 4) (0x18c01024 = 0x44)`, **`L5 DSP ROM OKAY (D2AF3 set) after 31 us`** (18c00214 = f33, 18c00360 = 807c0037, USRT 18c83004 = 24010133, 18c83034 = 4e), LNA GPIO 17 mode 6, clean close + common off. sweetgps with `l5 1`: `/dev/gpsdl1 open: fd 8`, MNLop `_u1RFConfiguration,39` (L1-only 23), `_u1GNSSUsed,10`; L5 RAM code download (fe0c to the L5 DSP, fe31/fe32 answers), **both DSPs WORKING** for the whole run (L5 ~580 KB from / 440 KB to the DSP in 300 s; L1 1.29 MB / 591 KB); clean close of both, then GPS common off. **Fix at t+6 s** (hot: state from run 11), 8-10 sats used, HDOP 1.6-2.7. Heard (GSV signal IDs): GPS L1 C/A 7 (39.8), **GPS L5 (sig 8) 2 (26.6)**, GLONASS 4 (32.2), Galileo E1 (7) 4 (35.9), **Galileo E5a (1) 2 (29.4)**, BeiDou B1I (1) 6 (32.6), B1C (3) 3 (35.3), **BeiDou B2a (5) 1 (21.5)**. Position: last 2 min within 9.5 m of its mean, 65 m from Android's run-at-the-window mean, altitude 49-63 m (Android 31; run 11 L1-only: 35.5 m, 27-47 m) - the window spot and multipath differ per run, no clear L5 gain here (L5 matters in cities). Note: sweetgps's "in view" counts only the last GSV system parsed (cosmetic).
- **Fixes to iOS (2026-12-09 22:25, user: yes to Maps):** no GPS-chip path into locationd on this phone, so sweetgps uses Xcode's location-simulation path: CoreLocation's private CLSimulationManager (XPC to locationd, entitlement com.apple.locationd.simulation, as udevs' locsim / Procursus locsim.xml: platform-application, no-container, skip-library-validation, locationd.simulation). loc.m: per new GGA time, CLLocation(lat, lon, alt, hAcc/vAcc/speedAcc/courseAcc from MediaTek's `$GNACCURACY,h,course,speed,v`, speed/course from RMC, timestamp from RMC date+time) -> stopLocationSimulation, clearSimulatedLocations, appendSimulatedLocation:, flush, startLocationSimulation; loc_stop() at exit. Conf `loc 0` turns it off. Build 48397087559 (entitlement present). Test 13: notes/scripts/gps13.sh while the user opens Maps.
- **No Location Services row (user photos, 2026-12-09 22:27):** Settings > Privacy & Security starts with Tracking; the Location Services row is missing, so the switch cannot be turned on by hand. Likely cause: Settings hides rows whose MobileGestalt capability is false (location-services / gps). **sweetgps 8th commit (run 48399038135):** at start, and alone with `sweetgps loc`, loc.m logs MGCopyAnswer for location-services, gps, wifi, magnetometer, ProductType, HardwareModel, ..., Location Services on/off and Maps' permission (+authorizationStatusForBundleIdentifier:), and if off calls +[CLLocationManager setLocationServicesEnabled:YES]; entitlements locationd.authorizeapplications/.status/.effective_bundle added. gps13.sh now also saves PrivacySettingsUI (ls, *.plist, text from cache .23 block 19329 x 87) for the row's check. If MG says no: override it (MobileGestalt cache CacheExtra) so the row appears.
- **`sweetgps loc` result (user, 2026-12-09 22:36):** MobileGestalt location-services **true**, gps **false**, wifi true, magnetometer true, ProductType iPhone10,1, DeviceSupportsNavigation false (LocationServicesCapability / GPSCapability / HardwareModel: no answer). Location Services **off**; setLocationServicesEnabled:YES -> **still off** after 3 s (entitlement or a different path); Maps permission 0. locationd runs (exec'd at boot, pid ~63 in sweetlog12). So the missing Settings row is not the location-services capability. **Test 13 on hold.** Next: `locinfo.sh` (notes/scripts) saves PrivacySettingsUI (.23 block 19329 x 87), CoreLocation (.05 block 16806 x 245), /usr/libexec/locationd, Preferences.app and PrivacySettingsUI plists, ps (user of locationd) and com.apple.locationd*.plist from root/mobile/db prefs -> find the row's condition, the XPC message + entitlement for the switch, and where the on/off value is stored.
- **locinfo results (2026-12-09 22:39):**
  - **Master switch:** locationd 20H392 reads it at 0x1001b33c8 as CFPreferencesCopyValue("LocationServicesEnabledIn8.0", "com.apple.locationd", user "mobile", kCFPreferencesAnyHost) == kCFBooleanTrue (CFNumber != 0 also accepted). /var/mobile/Library/Preferences/com.apple.locationd.plist has no such key (Setup Assistant normally sets it), so it is off. locationd runs as root (pid 63).
  - **SPI:** -[CLInternalService setLocationServicesEnabled:replyBlock:] (0x1012d42a4) needs entitlement com.apple.locationd.authorizeapplications (NSXPCConnection valueForEntitlement:, NSNumber true). The call from sweetgps with that entitlement did not change the setting: the root plist was untouched since 12:09 and has no key. Reason unknown.
  - **Settings row:** PrivacySettingsUI's Privacy.plist LOCATION row (detail PUILocationServicesListController, get locationServicesEnabled:) has no requiredCapabilities. -[PUIPrivacyController refreshLocationServicesAvailable] (0x1ce6cb26c) does CoreTelephonyClient getSubscriptionInfoWithError:, then copyCarrierBundleValueWithDefault:key:"LocationServicesAvailable" bundleType:[CTBundle initWithBundleType:1] error: per subscription into _cachedLocationServicesAvailableValue. On error it logs and returns without setting it. **CommCenter is not running** (only CommCenterMobileHelper), so the call fails, the value stays nil and the row is most likely hidden. Fix later: CommCenter, or a Preferences.app injection that sets _cachedLocationServicesAvailableValue = @YES.
  - **sweetgps 9th commit (run 48401070380):** if Location Services is still off after the SPI, loc.m sets LocationServicesEnabledIn8.0 = kCFBooleanTrue for mobile/any host and calls CFPreferencesSynchronize, then posts notify com.apple.locationd/Prefs. If it is still off after that, it SIGTERMs /usr/libexec/locationd (proc_listallpids/proc_pidpath) and checks again after 2 s.
- **Re-running iOS setup (user asked, 2026-12-09 22:46):** setup is skipped by tools/sweet-root-tweaks.py (com.apple.purplebuddy SetupDone/SetupFinishedAllSteps true, SetupVersion 11; it was skipped because Setup blocked on CommCenter's CoreTelephony XPC; CommCenter is now removed from launchd.plist; activation = Activated through mobileactivationd's Hactivation branch). **sweetgps 10th commit (run 48401804345):** `sweetgps pref DOMAIN USER KEY [true|false|N|-|STRING]` reads/changes one preference through cfprefsd (any host); `sweetgps locstatus` only logs (MobileGestalt, LocationServicesEnabledIn8.0 for mobile, on/off, Maps permission). Plan given: backup purplebuddy plist to /var/mobile/gps/purplebuddy-backup.plist, `locstatus`, SetupDone/SetupFinishedAllSteps false, reboot, go through setup (no passcode, no Touch ID, no Apple ID, no transfer, Location Services on), then `locstatus`. Undo: both true + reboot.
- **Location Services ON (2026-12-09 22:52):** the user pasted the locstatus command twice on one line, so sweetgps ran in normal mode (argv[1] "locstatusssh" = run 0 s, argv[2] "root@192.168.7.2" as the libmnl path: load failed after the AGPS downloads, harmless). On the way loc_prepare ran: the SPI left it off; **writing LocationServicesEnabledIn8.0 = true for mobile (sync ok) plus notify com.apple.locationd/Prefs turned it on within 1 s**, with no locationd restart (no "restarting" line). Maps permission is still 0. The phone's gpshost.conf has `l5 1`, so L5 is on in the next runs.
- **Test 13, first look (2026-12-09 22:56, partial run13.zip + sweetlog13):** collected only 36 s into the GPS run (no `done`): Location Services on, Maps permission 0 at start, L1+L5 DSPs working, AGPS agent updates 0, **no fix yet at t+36 s** (0 used), so nothing was handed to locationd yet; Maps' location arrow kept spinning (waiting for a position). Next: let run13 finish, then **gps14.sh** (= 13 with 600 s, results run14), phone at the window from the start.
- **Test 14 status (gpsstat, 2026-12-09 23:06):** fixes go to locationd every second through CLSimulationManager (fix 1 at t+39 s, accuracy 12.6 m, then 4.6-4.9 m by fix 60-120), **but Maps' location arrow keeps spinning**. Maps permission was 0 at the start. The setLocationServicesEnabled SPI with the authorizeapplications entitlement also did nothing, so suspect locationd cannot see sweetgps's entitlements (CS_VALID? XML vs DER?). The kernel (sweet_amfi.c) answers CS_OPS_DER_ENTITLEMENTS_BLOB only from the signature's own DER slot (transmuted: false), and both need CS_VALID. The binary has slots 0, 2, 5 (XML), 7 (DER), 0x10000. **sweetgps 11th/12th commits (run 48405871051):** `loc_cs_log` (csops status flags, XML/DER blob via csops 7/16, SecTaskCopyValueForEntitlement simulation) in locstatus and at the first fix; `sweetgps locwatch N` = plain CLLocationManager client for N s (logs accuracy/age/isSimulatedBySoftware, authorization, errors; no positions); entitlement com.apple.locationd.preauthorized added; codesign --generate-entitlement-der; build prints the blob types.
- **Test 14 result (run14.zip + sweetlog14, 2026-12-09 23:14):** 152 fixes handed to CLSimulationManager (first fix t+39 s; 7-8 sats used, HDOP 2.3; fix lost from ~t+200 s when the phone left the window), **Maps spinning throughout**. The user says Maps asked for permission and they allowed it, yet sweetgps's `authorizationStatusForBundleIdentifier:@"com.apple.Maps"` still answers 0 at the end. That SPI answer also points to locationd ignoring sweetgps's entitlements. No code-signing messages in sweetlog14. locationd strings: simulation goes through CLLocationController::setSimulationEnabled ("Setting simulation to %d for all location providers") and CLSimulatedLocationProvider; harvesting is off for simulation unless EnableHarvestingForLocationSimulation is set.
- **Cause found (2026-12-09 23:27, `sweetgps locwatch 20` from the new build): sweetgps runs with code-signing flags 0** (not CS_VALID, not even CS_SIGNED). csops XML/DER entitlement blob -> EINVAL, SecTask sees no com.apple.locationd.simulation. locwatch: authorization 0, then kCLErrorDomain 1 (denied). So locationd ignores every entitled call from sweetgps (simulation, setLocationServicesEnabled, authorizationStatusForBundleIdentifier). **Why: every install was `scp` over the existing file**, which keeps the same vnode. ubc_cs_blob_add (ubc_subr.c ~4900) rejects a different signature over the cached old blob with EALREADY, and with enforcement off exec runs on without a valid signature. **Fix: `rm` the old binary before copying** (new inode/vnode), or copy to a new name and `mv`. The same applies to every signed tool replaced on the phone.
- **The same second test-14 run had no GPS output:** by t+196 s, nmea 0, events 0, host writes only 37/1484 B (a healthy run writes ~130 KB of DSP patch in the first second). Cause unknown. Asked for that run's files (run14b).
- **run14b (2nd test-14 run, uptime 4474, no fix):** start-up normal (loader, chipset table, both gpsdl nodes open, mnl_run ok, AGPS files reused), but **the L5 DSP never answered**: host->L5 116-byte init (08 fe) and 05 fe x3, repeated every ~1-1.5 s, no "L5 DSP->host" at all. So the patch download never started (writes 37/1484 B in 3 min), nmea 0, events 0. The L1 link meanwhile streamed 29 fe/30 fe/40 fe frames from the first second, with no host->L1 command logged. The first test-14 run closed cleanly (sweetlog14: both DSPs reset done -> off, A-die/sysram off, "GPS common off"). This run's kernel log was not collected. Next GPS run: collect sweetlog too.
- **Fixed (2026-12-09 23:32): after `rm` + scp, sweetgps has CS flags 0x26000001** (valid, signed, platform; /var/mobile is on the root FS). XML blob 715 B (fade7171), DER 388 B (fade7172), and SecTask sees simulation = true. **Maps permission now reads 4 (while using)**: locationd answers entitled SPI calls from sweetgps.
- **Why runs 14b and 15 had no GPS (sweetlog15 + run14b/ps.txt): two GPS runs overlapped.** A gps14.sh started at ~uptime 4009 (its sweetgps opened both links at 4069, sweetlog15 line 23817: power on, both DSPs working). A second gps14.sh started at 4474: it deleted run14/ under the first one and started its own sweetgps (pid 5038) on links that were still open. No power-on was logged for it, and the L5 TX DMA stalled ("L5 TX DMA of 176 bytes not done yet", L5 host TX ring filled to 65536). ps.txt at 23:27 shows both scripts (pids 4525 and 4964). After 20036 (the end of test 14 #1) the kernel logged **no close and no GPS common off at all**, so the links have stayed open/dirty since 4069. The third run (5102) found them the same way: writes 0, nmea 0. locwatch as a client: authorization 0 + kCLErrorDomain 1 (a command-line tool is not an authorized client; it does not test Maps).
  - **Fixes:** gps14.sh refuses to start while a `sweetgps N` runs (busy14.txt); gpsstat.sh shows running sweetgps/gps14.sh. Recovery: reboot, then one run. Later (kernel): gpsdl open should return EBUSY to a second process, and the close path should be checked so it always powers off.
- **Maps and Weather on this port (user photos, 2026-12-09 23:49/23:51):** Maps shows a white map with the location button spinning, most likely because VectorKit needs Metal (no GPU here), so neither the map nor the dot can be drawn. Weather shows "--" with a My Location page dot. Both photos were taken at the PC with no fix. After the reboot one GPS run works again: fix 1 to locationd at t+117 s, then the fix was lost away from the window.
- **sweetgps 14th/15th commits (run 48414273080):** every GPS run now starts a CoreLocation listener for its own bundle /var/mobile/gps/SweetGPS.bundle (Info.plist written at start). It is authorized with +setAuthorizationStatus:forBundlePath: YES, with setAuthorizationStatusByType:3 as fallback, and uses -initWithEffectiveBundlePath:delegate:onQueue:. It logs `locwatch: delivered N: accuracy, age, simulated, distance to the last fix sweetgps gave` (first 3, then every 60th), never the position. `sweetgps locwatch N` = the listener alone. (Commit 14 had accidentally cut loc_sim/loc_mg_log/loc_app_status out of loc.m; commit 15 rebuilt it from the previous version.) gpsstat.sh shows the locwatch lines and reports a run as running only while a `sweetgps N` process exists.
- **Run at uptime 898 (2026-12-10 00:00):** both entitlement paths are fine at the first fix (CS valid/platform, XML/DER blobs, simulation true). Fixes reach locationd from t+20 s (120+ fixes, 6 m). The listener did not work: authorizationStatusForBundlePath: for /var/mobile/gps/SweetGPS.bundle went 0 -> 3, but the listener's own authorization was 0 and it got kCLErrorDomain 1 (denied) 2 s later. Suspect: CoreLocation keys the bundle by its real path (/private/var/...). **sweetgps 16th commit (run 48415606954):** authorizes both paths, the listener uses /private/var/mobile/gps/SweetGPS.bundle, and on denied it makes a new client after 10 s (up to 4 clients).
- **Run at uptime 1595 (2026-12-10 00:15, build 48415606954):** both bundle paths report authorization 3, yet all 4 listener clients got authorization 0 + kCLErrorDomain 1 (denied). The effective-bundle-path client is probably refused for bundles that are not system services (locationd: CLBundleKeyValueCache::isSystemService(bundlePath), /System/Library/LocationBundles). 300+ fixes to locationd at 4.4 m. Other ways to check: CLInternalService getLocationForBundleID:orBundlePath:... (SPI, client wrapper not found yet), an effective bundle ID with Always, or a bundle under /System/Library/LocationBundles. **Next test chosen: Safari geolocation page (browserleaks.com/geo) at the window during a run** (Safari works on the port: apple.com loads). The user reports only whether a position appears and its accuracy.
- **Safari test (2026-12-10 00:23-00:25):** Safari asked for location permission twice (the app, then the site) and browserleaks.com/geo showed "Watch Position is Active" but no position, both at the PC and, per the user, at the window while the run had fixes (fix 1 at t+7 s, 120+ fixes at 4.8-5 m). So locationd does not pass the simulated fixes on to apps with the default CLSimulationManager behaviours. locsim's help: locationDeliveryBehavior 0 = pass through, 1 = consider other factors; locationRepeatBehavior 0 = unavailable, 1 = last location, 2 = loop. **sweetgps 17th commit (run 48420206123):** delivery 0, repeat 1, CLLocation timestamp = now (conf locdelivery/locrepeat/locnow), logged on the CLSimulationManager line.
- **Morning test (video 2026-12-10 08:17 + gpsstat 08:20):** the run with build 48420206123 (delivery 0, repeat 1, timestamps now) fed 240+ fixes at about 5 m from t+81 s, while at the window **Maps showed "Current Location Not Available" and Safari's page POSITION_UNAVAILABLE**. So locationd answers apps with "no location" while the simulation is running, and the behaviours did not change that. locationd strings: the SimulationController sends through CLGnssProvider when there is one, otherwise "No location provider found. Defaulting to SimulatedLocationProvider". It logs start/stop/append, "unentitled client attempting to simulate location", "Sending appropriate location unavailable notification" and "Dealing with no more locations".
  - **sweetgps 18th/19th commits (run 48486582986):** `sweetgps oslog MINUTES [PROCESS|all] [TEXT]` reads logd's store through +[OSLogStore localStoreAndReturnError:] (entitlement com.apple.logging.local-store, framework OSLog). It masks numbers with 5+ decimals, because locationd logs some coordinates as public %f. Conf `locmode 1` = keep the simulation running and only append+flush later fixes (default 0 = restart per fix, as locsim does).
- **oslog, first try (08:24):** "OSLogStore has no localStoreAndReturnError:" (iOS's OSLog leaves it out). **20th commit (run 48487177322):** oslog falls back to +storeWithScope:error: with scope 0 (system); `sweetgps objc [CLASS...]` dlopens LoggingSupport and OSLog and lists +/- methods with type encodings (by default OSLogStore, OSLogEventStore/LocalStore/Source/Stream/LiveStore/LiveSource/LiveStream/Proxy ...), so the private LoggingSupport reader can be written against the phone's real selectors. Entitlements com.apple.private.logging.admin/.diagnostic/.stream added.
- **oslog, second try (08:28):** +storeWithScope:system fails too. `sweetgps objc` listed LoggingSupport: +[OSLogEventStore localStore] (OSLogEventLocalStore), -prepareWithCompletionHandler:, OSLogEventSource, -[OSLogEventStream initWithSource:], OSLogEventStreamBase setEventHandler:/setInvalidationHandler:/setQueue:/setFlags:/setFilterPredicate:, -activateStreamFromDate:toDate:, OSLogEventLiveStore +liveLocalStore / OSLogEventLiveStream -initWithLiveSource: -activate. OSLogEventProxy has process, processIdentifier, subsystem, category, logType, date, composedMessage, _setIncludeSensitive:. **21st commit (run 48487711145):** oslog reads through OSLogEventStore localStore -> OSLogEventStream, filters process/text itself and masks coordinate-like numbers.
- **oslog works (LoggingSupport, 08:30): root cause found.** locationd's log 07:50-08:30 (24k lines, read through `sweetgps oslog 40 locationd`):
  - **Simulation reaches locationd.** "received daemon-side request to start location simulation", "Setting simulation to 1 for all location providers", "@ClxSimulated, Fix" every second, RepeatLastLocation.
  - **But every fix ends in "No location provider found. Defaulting to SimulatedLocationProvider".** Maps (08:15:16, "authorized for location; starting now", Best) and Safari (08:15:56, subIdentity browserleaks.com) were registered and authorized, yet got nothing.
  - **Disassembly of locationd 20H392:**
    - SimulationController (0x1008515xx) looks up the provider service by name through the intersilo vendor. With delivery 0 that is CLSimulatedLocationProvider; with 1 it goes by location type to CLGnssProvider / CLNmeaProvider / CLCellLocationProvider / CLAccessoryLocationProvider / CLWifiLocationProvider. If the lookup fails it falls back to CLSimulatedLocationProvider, and if that fails too the fix goes to nil.
    - +[CLSimulatedLocationProviderAdapter isSupported] (0x100665438) needs bit 0x2000 of CLPlatformInfo::getProviders() (0x1003af6a4). getProviders() is a table indexed by hardware type (1..0xde), and an unknown type gives mask 0 ("unknown hardware type").
    - The hardware type comes from CLPlatformInfo::queryEmbeddedSystemHardware() via MobileGestalt **"HWModelStr"** (log: "unknown HW model ...; file radar to CoreMotion Factory"), unless IsSimulator.
    - **On this port, MobileGestalt HardwareModel has no answer**, although the ADT root has compatible 'D20AP|iPhone10,1|...', target-type D20 and target-sub-type D20AP. So there are no providers at all: no GNSS, Wi-Fi or simulated provider.
  - locationd also has a **CLNmeaProvider** and a proto.gpsd protobuf client (InjectAssistancePosition, SetNmeaHandler, SetConfigSimulatorMode ...). That is the possible long-term path (a gpsd stand-in that feeds real fixes).
  - MobileGestalt cache key = base64(md5("MGCopyAnswer" + name)) without "=" (checked: ProductType = h9jDsbgj7xIVeIQ8S3/X3Q). HWModelStr = /YYygAofPDbhrwToVsXdeA, HardwareModel = 2/Q5f5zB6Zyq5NLRO8IZzA, gps = ZiSlYxYSkyaYImU3lrSXWw.
  - **22nd commit (run 48488710146):** `sweetgps mg KEY...` (answer + cache key + CacheExtra entry), `sweetgps mgset KEY VALUE` (CacheExtra override; the first call saves /var/mobile/gps/MobileGestalt-original.plist; "-" removes) and `sweetgps ioroot [PROP...]` (IODeviceTree:/ properties as user space sees them).
- **mg/ioroot (08:38) and locationd restart (08:42):**
  - **MobileGestalt answers:** HWModelStr "D20AP" (comes from CacheExtra /YYygAofPDbhrwToVsXdeA), ProductType iPhone10,1 (CacheExtra), DeviceClass iPhone; HardwareModel and HardwarePlatform no answer; gps 0, location-services 1. The cache holds 33 CacheExtra entries.
  - **IODeviceTree:/ as user space sees it:** compatible 'D20AP|iPhone10,1|xiaomi,sweet|oukitel,wp210|mediatek,mt6895|AppleARM', model iPhone10,1, target-type D20, target-sub-type D20AP. There is no product-name, and the ADT has **no /product node**: mkadt.py takes /product from research/ipsw-8/d20ap.adt, which was missing when the ADT was built.
  - **New locationd pid 35440 at start-up:** "unknown HW model <private>; file radar to CoreMotion Factory", "Unsupported HW type", "unknown hardware type" (F). So the hardware type is 0 and the provider mask is 0.
  - **Why:** queryEmbeddedSystemHardware (0x1003abe5c) decides with **MGIsDeviceOfType** (GOT 0x101B3D3E0; called with a pointer to 20 bytes = 16-byte constant from 0x10140bad0.. plus a u32 hash, or with 0) for each model. It reads HWModelStr only to log the unknown model. CLPlatformInfo hardware type: IsSimulator -> 24.
  - **23rd commit (run 48489813618):** `sweetgps mgsym` prints the slid and unslid addresses of MGIsDeviceOfType / MGIsDeviceOneOfType / MGCopyAnswer etc. libMobileGestalt is in cache .09 at 4 KiB block 3581, 113 blocks (0x19c551000, 0x71000).
- **Plan for a local iOS mirror (user asked 08:45 to dump all the hardware-level code):**
  - Copy the whole dyld shared cache (/System/Library/Caches/com.apple.dyld: .01-.42 + .symbols, roughly 4 GB) and /usr/libexec and /usr/sbin from the phone to wp210-shim\iosfs\ on the PC, once.
  - Use blacktop's `ipsw` (Linux release, run in WSL) to extract single dylibs with local symbols (`ipsw dyld extract ... --objc --stubs`). The user uploads only the extracted files.
  - Apple binaries stay off GitHub, like the vendor blobs. The workspace has only ~5 GB free, so the full mirror lives on the PC.
- **libMobileGestalt (dd from .09 + mgsym, 08:48): the device type is IODeviceTree:/product "product-id".**
  - MGIsDeviceOfType (0x19c553328) compares a 20-byte value: the current device's value comes from 0x19c552fd0 (dispatch_once) -> 0x19c553254, which reads **IODeviceTree:/product "product-id"** and needs exactly 20 bytes (0x14). Otherwise it logs device_map.c:58 "invalid product id" and the device type stays NULL, so every MGIsDeviceOfType is false.
  - MGIsDeviceOneOfType (0x19c55301c) = a NULL-terminated list of those.
  - **The booted ADT has no /product node**: mkadt.py would copy /product from research/ipsw-8/d20ap.adt, which was missing at build time. So locationd's queryEmbeddedSystemHardware finds no model, the hardware type is 0 and there are no providers. Other MobileGestalt answers also read /product (product-name, product-description, ArtworkDeviceProductDescription, thinning-product-type, /product/audio|camera|facetime|maps|haptics).
  - **Fix:** take /product (at least product-id) from the real D20AP DeviceTree (iPhone10,1 IPSW, Firmware/all_flash/DeviceTree.d20ap.im4p) and add it to wp210-bigfirst-wlan.adt. That needs a new ADT, so build-boot.sh's accepted ADT/hash must be updated with the user's OK, then a new boot image (--check, then --install). The workspace cannot reach Apple's CDN or api.ipsw.me (proxy 403), so the user fetches the DeviceTree in WSL with remotezip.py and adt.py unwrap (needs lzfse).
- **Extracted libMobileGestalt.dylib (ipsw 3.1.761 `dyld extract` without --objc/--stubs; with them ipsw ran out of memory parsing ObjC header info; 2026-12-10). Kept off GitHub (Apple binary).**
  - **Product table:** libMobileGestalt has a table of **372 (0x174) entries of 32 bytes** at 0x19c5a5428: 20-byte product-id, a 1-byte flag (+0x14), and a 32-bit product-type hash (+0x18, returned by MGGetProductType). 0x19c5547f4 finds the index by matching /product product-id against the table and stores it at 0x1e1d784fc. The library has no model names (no "iPhone10,1" or "D20" strings), so the D20 entry can't be identified from the library alone.
  - **locationd queryEmbeddedSystemHardware:** builds each 20-byte constant on the stack (16 bytes from __TEXT const + 4-byte immediate) and calls MGIsDeviceOfType. There are 168 real checks, and **all 168 constants are entries of the libMG table**. Devices not in the iOS 16 build are compiled as MGIsDeviceOfType(NULL).
  - **getProviders (0x1003af6e4):** a jump table over hardware type 1..0xdf. **Every hardware type has bit 0x2000 (simulated provider)**, and phone types such as 20/21/22/27/28/33-36 = 0x7dad1f/0xfdad1f, which includes GPS bit 0x8. So any valid product-id gives a simulated provider. Use the real D20AP product-id anyway, because other daemons use MGIsDeviceOfType too.
  - **"GpsFakeHardwareType"** (locationd 0x100467c80) is only a GPS-chip override inside the GNSS provider setup and is gated by getProviders bit 0x8. It is not a way around the missing hardware type.
  - **Next:** verify that the product-id from d20ap.adt is in the 372-entry table and see which locationd hardware type it maps to. Then add /product to the ADT.
- **d20ap.adt from the iPhone 8 IPSW (iOS 16.7.16 20H392, user, 09:26; kept off GitHub).** /product product-id = a9b014bc70d7a991a4db2d1a541562864426b318 = **libMobileGestalt table entry 32** (product type hash 0x89cccc92). locationd maps it to **hardware type 101** (the check at 0x1003ace28), and getProviders(101) = 0x27dad1f: simulated provider (0x2000) and GPS (0x8). The full D20AP /product has 58 non-placeholder properties and child nodes camera/facetime/maps/haptics/audio.
- **New device tree (user OK'd "ID only", 09:3x): wp210-bigfirst-wlan-product.adt, sha256 f54e75896a1740cd1372d3c4e1771fb252f635e71e73e20f7dbc303902c52305, 10816 bytes.** It is wp210-bigfirst-wlan.adt plus a root child /product (phandle 24) with only product-id, product-name and product-description ('iPhone 8'), made by tools/adt-add-product.py (`--all` would copy the whole node, with placeholders dropped and the gamut set to sRGB). Every byte of the old tree is unchanged apart from the root child count. build-boot.sh now requires this file and checks that the payload contains the product-id. It stays off GitHub because of the Apple-derived bytes; the user has it in wp210-shim.
- **prod1 installed (2026-12-10 18:35 Israel time):** wp210-boot-prod1.img (sha256 e283a10b…, built with wp210-bigfirst-wlan-product.adt), CHECK PASSED, INSTALL VERIFIED, backup /var/mobile/boot_a-backup-20261210-083517.img. `sweetgps oslog 5 locationd unknown` covers both boots. The old boot (locationd start 18:32:22) logged "unknown HW model" and "unknown hardware type". **After the prod1 boot (locationd start 18:35:56) neither line appears.** New in locationd's log: Wi-Fi positioning runs ("@WifiFlow alsrequest … aps 15", "AlsWifi … seriesComplete, known 113"), and motion silos register (MotionOdometer / CLBarometerCalibrationSilo). So the providers now exist. Next: Maps / Safari indoors (Wi-Fi location), then GPS test 14 at the window.
- **First app location ever (18:39, indoors at the PC, no GPS run, no sweetgps):** Safari's browserleaks geolocation (watchPosition) gets a position with **accuracy 35 m**, altitude present, heading and speed null. This comes from Wi-Fi positioning (ALS). The status bar shows the location arrow. Maps' map is still white (VectorKit needs Metal), so Maps can't show a dot. Next: GPS test 14 at the window. Expect accuracy to drop to ~5 m once sweetgps's fixes reach locationd through CLSimulationManager.
- **GPS reaches apps (GPS test 14 on prod1, 18:41-18:51):** sweetgps fix 1 went to locationd at t+~38 s (12.9 m), then 6.5 m by fix 60 and 4.9 m by fix 180. **Safari browserleaks (video 18:44) shows accuracy about 6.6-6.9 m with heading and speed filled in, updating every 2-3 s.** That is sweetgps's fixes through CLSimulationManager -> CLSimulatedLocationProvider (Wi-Fi alone gave 35 m with heading/speed null). Maps (video 18:47): the location button and the "Find Nearby" search list work, but the map is still white (Metal). The locwatch listener is still denied (authorization 0) but isn't needed; apps get the location through locationd. The last gpsstat line (t+256 s, no fix, 1 satellite in view) was taken back at the PC.
- **Location is done end to end. Open follow-ups:** (1) run sweetgps as a service (start at boot / when apps want location; currently a 600 s manual test); (2) drop or quiet the locwatch listener; (3) Settings > Privacy has no Location Services row (CoreTelephony, CommCenter not running); (4) the Maps map needs Metal (GPU project).
- **locationd log of the prod1 test (oslog-prod1.txt, 18:31-18:51, 105k lines; kept off GitHub):**
  - **Maps or Safari asking for location (foreground):** locationd logs "@ClxProvider, start, wifi / gps / pipeline / accessory / simulated / wifi2, desiredAccuracy, 1.0", "GpsAccessory starting accessory location" and "#techstatus,enquired,sz,6,gpsClientActive,1,gpsHwActive,0".
  - **Within about 5-15 s of the app leaving:** six "@ClxProvider, stop", then "sz,1,gpsClientActive,0".
  - **Without such an app:** only wifi/simulated at desiredAccuracy 1000.
  - **Each change** posts the Darwin notification **com.apple.locationd.techstatus** (CLLocationController::sendTechStatusNotification). CoreLocation's **CLCopyTechnologiesInUse()** (0x191d8b548, no arguments, returns a retained object via CLInternalService getTechnologiesInUseWithReplyBlock:) returns the current set.
  - **The GNSS provider:** locationd's own provider never finds hardware ("can't startLocation - no client", gpsHwActive 0).
  - **Clients:** system clients (MobileWiFi, Navd, SystemCustomization, FindMyDevice) received every simulated fix (~1500 each). Simulated fixes reached locationd 18:43:36-18:51:19 (491 "@ClxSimulated, Fix" lines).
  - **Plan, GPS on demand:** a `sweetgps serve` supervisor waits for techstatus. When GPS is wanted it starts a GPS run (child `sweetgps N`, which already stops cleanly on SIGTERM: loc_stop + mnl stop); it stops the run after a hold time once GPS is no longer wanted. Service logs must not contain coordinates and must not grow (no nmea.txt or mnl-dbg.bin, no positions in t+ lines). Start at boot through a job in /System/Library/xpc/launchd.plist.
  - **sweetgps 24th commit:** `sweetgps techwatch [SECONDS]` logs CLCopyTechnologiesInUse() at the start and on every techstatus notification, to learn what the object holds with and without an app asking.
- **techwatch (19:12-19:15, phone unplugged, run detached):** CLCopyTechnologiesInUse() returns an __NSArrayM of provider types, in about 0-26 ms. **Idle: (13). Safari or Maps asking: (1, 3, 4, 13), then (1, 3, 4, 10, 13)** in the same second the app asked (19:13:16, 19:14:29). Back to (13) when the app left (19:13:58 / 19:14:58, plus a repeat notification 10 s later). locationd's getActiveTechs (0x1002f1294) collects the provider type ([provider+0x378]) of every active provider (+0x37f), and **gpsClientActive = some provider has type 1, so 1 = GPS** (10 = wifi2, 11 = indoor are special-cased).
- **sweetgps 25th commit, `sweetgps serve [SECONDS]` (GPS on demand):**
  - **Triggers:** it listens for com.apple.locationd.techstatus, checks every 30 s, and starts one GPS run (the same binary as `sweetgps 604800`, env SWEETGPS_SERVICE=1, stdout to serve-run.txt, the previous run's to serve-run.prev.txt) while type 1 is in use.
  - **Stopping and restarts:** after `servehold` s (gpshost.conf, default 90) without demand it sends SIGTERM (SIGKILL after 60 s). A run that ends while GPS is still wanted restarts after 15 s, doubling up to 600 s while runs fail within 2 min; 60 s if it exited 3.
  - **Spawning:** POSIX_SPAWN_CLOEXEC_DEFAULT plus default signal actions.
  - **Logs and instances:** serve.log rotates to serve.log.1 at 512 KB. serve-run.txt is emptied above 4 MB. serve.lock allows a single serve.
  - **All GPS runs** now take an flock on gps.lock (exit 3 "another GPS run holds gps.lock") and set the SIGTERM handler before start-up.
  - **Service mode:** no host.log, nmea.txt, mnl-dbg.bin or dsp.cap; no locwatch listener; a status line every 60 s; no lat/lon in the t+ and done lines.
  - **notes/scripts/servestat.sh** shows the processes, serve.log, and the current run's loc: lines without the position.
  - **Next:** a 15-minute manual test (`serve 900`) indoors and at the window, then a launchd job in /System/Library/xpc/launchd.plist (backup first; needs the user's OK).
- **serve test 1 (`serve 1200`, 19:38-19:58):**
  - Idle (13) at start. GPS wanted 19:39:42 started run 1. Not wanted at 19:42:04, stop at 19:43:34 (hold 90 s). **The run did not end within 60 s of SIGTERM and was killed (signal 9 after 292 s).**
  - Wanted again 19:45:14: run 2 got its **first fix at t+15 s (hot start)**, 6.2 m by fix 120. An app switch at 19:47:15/16 (not wanted, then wanted 1 s later) was correctly ignored by the hold.
  - User: the GPS came back after about a minute, but browserleaks needed a hard refresh.
  - The cause of the ignored SIGTERM is unknown (libmnl installs/masks signals through bionic.c; or a hanging stop step).
  - **sweetgps 26th commit (run 48608962799):**
    - **Stopping a run:** service runs also stop on "stop"/EOF on stdin (a pipe from serve), and the main loop re-installs and unblocks the SIGTERM/INT/HUP handlers every second, logging when they had been replaced. The stop sequence records its step, and a watchdog exits the run 40 s after the stop starts and names the hung step (exit 4).
    - **Clearing the simulation:** serve clears the simulated location (CLSimulationManager stop/clear/flush) after any run that did not exit 0.
    - **Lost fix:** every run stops the simulation after 10 s without a new fix ("loc: no fix for 10 s"), so locationd stops repeating the last GPS position (repeat behaviour 1) and falls back to Wi-Fi. The next fix restarts it.
- **serve test 2 (26th commit, `serve 1200` from 19:59):**
  - Run 1 (wanted 19:59:29, not wanted 20:02:21, stop 20:03:51) **ended with status 4 after 40 s = the stop watchdog**, so a step of the stop sequence hung. serve cleared the simulated location.
  - Run 2 (wanted 20:05:26): **first fix at about t+5 s** (hot start; the first fixes show a speed of 6-8 m/s). By t+61 the fix was lost (back at the PC, 15 in view, 0 used).
  - User: GPS came back fine after 3 min on the Home screen.
  - servestat.sh now also shows "loc: no fix", "stop:", "mtk_gps_mnl_stop" and "handler was replaced" lines. Asked for run 1's stop lines from serve-run.prev.txt.
- **Why serve's runs did not stop (run 1 of test 2, serve-run.prev.txt):**
  - The stop log: "stopping (signal SIGTERM)", then loc_stop in 2 ms, then "mtk_gps_mnl_stop not done after 10 s" and the watchdog "at: close /dev/gpsdl1".
  - Time-based stops (run11/12/14) take 2 ms for mnl_stop. libmnl installs a handler for Linux signal 34 (Darwin SIGUSR2) at the stop and uses it to end its threads.
  - **Cause: serve spawned the run from a dispatch worker thread, and a posix_spawn child inherits that thread's mask (all signals blocked).** So SIGUSR2 never reached libmnl's threads, mnl_stop hung, and close(gpsdl1) blocked behind a reader's read. In test 1, SIGTERM itself never arrived either; in test 2 only keep_term_handler's unblock in the main thread let it in.
  - **27th commit (run 48612740773):**
    - **serve:** POSIX_SPAWN_SETSIGMASK with an empty mask, and stops a run through the pipe only (SIGTERM after 30 s, SIGKILL after 90 s).
    - **GPS run:** SIG_SETMASK at start with only TERM/INT/HUP blocked; the main loop unblocks them for itself.
- **serve test 3 (27th commit, 21:01-21:21): the stop is clean.** "stopping GPS run 9800: GPS not wanted for 90 s" at 21:07:31, then **"ended with status 0" 1 s later**. Run 2 (wanted 21:08:51) had its first fix about 7 s after start. A quick not-wanted/wanted flip (21:06:01, 21:09:40/41) was absorbed by the hold. **The service works.** Next: start it at boot with a job in /System/Library/xpc/launchd.plist. The user sends the phone's launchd.plist; the job is added with plistlib (every other job checked unchanged); then backup, scp to launchd.plist.new, mv, reboot, all after the user's OK. Undo: move the backup back.
- **GPS service at boot, prepared (21:15-21:25):**
  - **Original:** the phone's /System/Library/xpc/launchd.plist (sha256 ad3551b2…, 791078 bytes, 522 LaunchDaemons) round-trips byte-identically through plistlib (it was written by sweet-root-tweaks.py).
  - **New file:** tools/launchd-add-sweetgps.py adds `/System/Library/LaunchDaemons/com.sweet.gpsd.plist` = {Label com.sweet.gpsd, ProgramArguments [/private/var/mobile/gps/sweetgps, serve], WorkingDirectory /private/var/mobile/gps, RunAtLoad, KeepAlive, ThrottleInterval 60, POSIXSpawnType Interactive, EnablePressuredExit false, EnableTransactions false}, root like wifid/fseventsd. The result is launchd-gps.plist, sha256 b7419fe1…, 791287 bytes, with every other job and key unchanged; it stays off GitHub as Apple-derived.
  - **notes/scripts/gpsd-launchd.sh check|install|undo:** checks both hashes, backs up to /var/mobile/gps/launchd.plist.orig, copies to launchd.plist.new (0:0 644, hash checked), then mv, sync. Undo works the same way. Tested on copies here.
  - **Apple's own GPS daemon:** the plist has com.apple.gpsd (/usr/libexec/gpsd, user _gpsd, KeepAlive AfterInitialDemand, MachService com.apple.gpsd), which is what locationd's GNSS provider would talk to.
- **Boot service installed (21:18):**
  - gpsd-launchd.sh install: launchd.plist sha256 b7419fe1…, root:wheel 644; backup /var/mobile/gps/launchd.plist.orig. **iOS booted normally**, and launchd started `sweetgps serve` as pid 57 (parent 1, "until stopped", 21:19:00).
  - 5 s later GPS was wanted (some client right after boot). Run 195 exited 1 at uptime 7.8 s with **"open /dev/gpsdl0: No such file or directory"**: the GPS links do not exist that early. serve retried after 30 s, but the demand was gone by 21:19:28.
  - **28th commit (run 48627213614):** a GPS run waits up to 90 s for /dev/gpsdl0 (and /dev/gpsdl1 with L5), logging "waiting for /dev/gpsdl0…", and also reacts to serve's stop pipe while waiting.
  - To update the boot service: rm + scp + chmod as always, then reboot (the running serve keeps the old inode).
- **Boot service with the 28th commit (reboot 21:23):**
  - At shutdown the old serve logged "ending: signal 15 / stopped". The new serve (pid 57, 21:24:04) got the usual right-after-boot GPS request at 21:24:09. Run 198 ran normally and **stopped cleanly (status 0) 1 s after the 90 s hold**.
  - Window test: run 319 (21:26:26) had its first fix about 17 s after start (7.3 m, then 5.7 m). The first altitudes were off (about -120 m, ±68 m vertical).
  - **GPS on demand is done:** locationd asks, serve starts the GPS, fixes reach the apps, and serve stops the GPS 90 s after the last app; it starts at boot from launchd.plist.
  - Open follow-ups: MobileGestalt gps=false / DeviceSupportsNavigation=false (no gps-capable in /product, possibly limits Maps navigation); the Settings Location Services row (CoreTelephony); Metal for the map; the boot-time GPS request costs one ~2 min GPS session per boot.
- **MobileGestalt reads /product through obfuscated property names (2026-12-10, extracted libMobileGestalt):**
  - DT property names are hashed like the question names: base64(md5("MGCopyAnswer"+name)), no "=". 82 of the D20AP /product property names occur in the library this way.
  - The question table (__DATA_CONST, entries {question cstring, function}) gives **gps = IODeviceTree:/product "gps-capable"** (0x19c568e64, cfstring hK/qlAUuu8u6SvIRkKmjQQ) and **DeviceSupportsNavigation = IODeviceTree:/product/maps "navigation"** (0x19c560904, 1z6Kk4xUAVLdaBPGugsDSA). The D20AP values are u32 1 and u32 0 (presence counts; 3d-maps is also 0 on a 3D-capable phone).
- **New tree (user OK 21:28): wp210-bigfirst-wlan-product-gps.adt, sha256 25b01de76f5b968a7c23dd3c56cad613e338da82583882b8ab3c62dbc621dac9, 10988 bytes.** It has /product (phandle 24) with product-id, product-name, product-description and gps-capable, plus /product/maps (phandle 25) with navigation, made by `adt-add-product.py … --with=gps-capable,maps/navigation`. The identity-only output is byte-identical to the previous tree. build-boot.sh now requires it and also checks the payload for gps-capable/navigation. Verify after boot with `sweetgps mg gps DeviceSupportsNavigation`; a cached MobileGestalt answer could still say false, in which case use mgset. Possible side effect: with gps true, locationd may start Apple's gpsd on demand (no Broadcom chip), so check for crash loops.
- **prod2 installed (21:3x; wp210-boot-prod2.img sha256 9a3460de…, in boot_a; rebooted).** `sweetgps mg gps DeviceSupportsNavigation` still gives 0 / 0, neither in CacheExtra, so MobileGestalt answers from its cached CacheData and does not rebuild it when the DT changes. Fix: `mgset gps true` and `mgset DeviceSupportsNavigation true` (CacheExtra overrides; the first mgset saves /var/mobile/gps/MobileGestalt-original.plist), then reboot. After prod2, no Apple gpsd is running and locationd is normal.
- **mgset worked (21:36, after a reboot):** the cache now has 35 CacheExtra entries, and **gps = 1 and DeviceSupportsNavigation = 1** (both from CacheExtra). The cache file is only ~6.9 KB. Backup: /var/mobile/gps/MobileGestalt-original.plist; undo with `mgset gps -` and `mgset DeviceSupportsNavigation -`, or restore the backup. Next: check that gpsd is not crash-looping, and try Maps directions / GO.
- **Maps navigation works (21:41):** with gps/DeviceSupportsNavigation true, Maps' Directions gives a route and **GO starts turn-by-turn navigation** on our GPS. The map itself stays white (VectorKit needs Metal). No Apple gpsd is running; serve and locationd are normal. Location work done. Open items: Metal (map drawing), the Settings > Privacy Location Services row (CoreTelephony), the setup-screens test, and a cellular survey.
- **Settings > Privacy Location Services row (21:42, privacyui.bin disassembly of -[PUIPrivacyController refreshLocationServicesAvailable] 0x1ce6cb26c):**
  - **Logic:** getSubscriptionInfoWithError:. If there is an error, it logs and returns without setting the value, so the row stays hidden; that is the current case, because CommCenter's job was removed from launchd.plist by sweet-root-tweaks.py (it blocked Setup). Without an error it enumerates the subscription contexts and asks copyCarrierBundleValueWithDefault:key:"LocationServicesAvailable"; the first NSNumber decides. With no subscription or no value it sets a default constant (0x1daca5820, presumably YES as on a phone without a SIM).
  - **So a running CommCenter that answers, even with no SIM, should show the row.** This ties it to cellular. CommCenterMobileHelper and CommCenterRootHelper are still in launchd.plist. The original com.apple.CommCenter job dict is only in the IPSW's launchd.plist (the OS.dmg the root was built from with mkiosroot.sh).

## Metal (started 2026-12-10 21:45, user's choice)

- **Why:** Maps' map (VectorKit) and other GPU-drawn apps need a Metal device. On this port MTLCreateSystemDefaultDevice() returns nothing, and CoreAnimation draws through OpenGL ES (sweetgl.dylib, Mesa on the CPU, in backboardd).
- **Plan (proposed):**
  1. Research, read-only: how iOS 16's Metal.framework finds and loads a GPU driver (IOKit service + plugin bundle/class, e.g. AGXMetalA11 on the iPhone 8), what the driver class must implement, and what VectorKit's shaders/metallibs need (AIR = LLVM bitcode).
  2. A software Metal driver bundle (CPU): device, buffers, textures, command queue, blit; visible at first only to test tools, so that CoreAnimation in backboardd stays on sweetgl.
  3. Shaders: metallib -> AIR bitcode -> LLVM (the LLVM from the sweetgl-llvmpipe build) -> arm64 code, with the AIR intrinsics (textures, samplers, threads) implemented in the driver; compute first, then vertex/fragment.
  4. Rasterizer and render passes on the CPU (tiles, all cores), then CAMetalLayer drawables backed by IOSurfaces that CA composites.
  5. Turn it on for Maps and fill in what VectorKit uses.
  - **Later: Mali-G610 hardware.** It needs a kernel GPU driver (Panthor/kbase class) in XNU plus a hardware back end; that is a separate, larger project.
- **User (21:47): use the real GPU (Mali), not a CPU Metal.** What is available:
  - **The GPU:** WP210 DT `mali@13000000` (compatible mediatek,mali / arm,mali-valhall, regs 0x13000000+0x480000), IRQs SPI 0x200-0x204 named GPU/MMU/JOB/EVENT/PWR, operating-points-v2, protected-memory-allocator. This is the Mali-G610 MC6 (Valhall, CSF).
  - **Vendor modules (/home/claude/fw/vendor_dlkm):** mali_kbase_mt6895.ko (**kbase r32p1-01eac0**, firmware mali_csffw.bin), mali_mgm/prot_alloc, mtk_gpufreq_mt6895.ko, mtk_gpufreq_wrapper.ko, gpueb.ko, ged.ko, mtk_gpu_hal/qos/power_throttling. The vendor firmware files mali_csffw.bin and mali_csffw_reload.bin are in vendor_a. gpueb.img is a partition in the stock firmware.
  - **GPU power is behind GPUEB** (a MediaTek microcontroller at 0x13c00000, DT gpueb, gpufreq_wrapper gpueb-support 1, reserved memory 0x7b700000+2 MB). gpufreq_v2 sends CMD_POWER_CONTROL etc. by IPI (mailbox at 0x13c62000) to the GPUEB firmware. gpueb_init.c loads no firmware, so the bootloader (LK) presumably loads and starts it, and it may already run when XNU boots.
  - **Source:** OnePlusOSS android_kernel_5.10_oneplus_mt6895 (sparse clone at /home/claude/oneplusoss/…) now also has drivers/gpu/mediatek/gpufreq/v2 (gpufreq_mt6895.c also has the AP-side power sequence: buck, MTCMOS, clocks), gpueb/ and gpu_mali/mali_valhall/mali-r32p1 (kbase, the same version as the phone).
  - **Proposed stages:**
    1. Kernel: power the GPU (GPUEB IPI, or the AP sequence) and read GPU_ID.
    2. GPU MMU and booting the CSF firmware.
    3. A Panthor-like uAPI for user space.
    4. Mesa Panfrost (GL ES) in sweetgl, so the whole UI runs on the GPU.
    5. Metal on top (our Metal driver -> PanVK/gallium, AIR -> NIR).
- **GPU stage 1 = xnu 0317 (bsd/dev/wp210_gpu.c, `gpu N` in /dev/sweetctl, run in the writer's context; xnu run 48633960412):**
  - **What each command does:**
    - `gpu 1` is read-only: the 12 MFG power domains (SPM 0x1c001000 + PWR_CON 0xebc..0xee8, on = bits 31+30; SPM PWR_STATUS 0xf34/0xf38) and the GPUEB mailbox (send/receive status, slots 0-71).
    - `gpu 2` adds two GET_FREQ_BY_IDX questions (stack and GPU, OPP 0) as a harmless liveness test.
    - `gpu 3` adds CMD_POWER_CONTROL on, the domains again and, only if mfg1 and mfg2 are on, the Mali identity registers (GPU_ID, features, present/ready masks, MCU_CONTROL/STATUS).
    - `gpu 4` reads the identity registers only; `gpu 0` sends POWER_OFF.
  - **The IPI path, from source:** gpufreq_v2.c gpufreq_ipi_to_gpueb, gpueb_ipi.c pin tables, mtk-mbox.c, mtk_rpmsg_mbox.c mtk_mbox_send, with the WP210 DT gpueb tables. IPI_ID_GPUFREQ is pin 1, 8 slots, sent at slot 4 (0x13c5fd90) and answered at slot 47 (0x13c5fe3c). Registers: send status 0x13c62000, set 0x13c62004, clear 0x13c62074, receive status 0x13c62078. The message is struct gpufreq_ipi_data {cmd_id, target, union at offset 8} = 32 bytes. CMD_GET_FREQ_BY_IDX = 1, CMD_POWER_CONTROL = 6, CMD_INIT_SHARED_MEM = 0 (not sent: it would need the reserved memory at 0x7b700000).
  - **Risk:** reading GPUEB's SRAM or a powered-off block could hang the bus (watchdog reset). Test order: gpu 1, collect the log, then gpu 2, then gpu 3.
  - **xnu run 48633960412 built (20:14 UTC), artifact xnu-kernel.** Test plan: boot image gpu1 via build-boot.sh, then `gpu 1` and `gpu 2` (both non-modifying), collect /dev/sweetlog, then `gpu 3` after review.
- **0317 first test (22:1x, sweetlog-gpu.bin): GPUEB is alive under iOS and answers.**
  - `gpu 1`: all 12 MFG domains are off (PWR_CON 0x1112 each: SRAM_PDN bit 8 and its ack bit 12 set, plus bits 4 and 1; no power acks). SPM PWR_STATUS is 0xde0001bf / 0xde0001be. Mailbox send/receive status 0, slots all 0.
  - `gpu 2`: GET_FREQ_BY_IDX for the stack and for the GPU, OPP 0, was **answered in 18 / 30 us** with {cmd 1, target 0, 0xe7ef0} = **950000 kHz** (Mali-G610 MC6 at 950 MHz). **So the bootloader started GPUEB, and the IPI layout (pin 1, slots 4/47, registers) is right.**
  - The boot log also has an older "SWEET GPU: SweetGPU registered" line (the Pixel-era GPU service, unrelated).
  - Next: `gpu 3` (POWER_ON + identity registers), `gpu 4`, `gpu 0`.
- **0317 `gpu 3` (22:18): POWER_ON works.** The IPI cmd 6 arg 1 was answered in 1.2 ms with return 1 (power count). **Only mfg1 came on** (PWR_CON 0xc0000112, both acks); mfg2-12 stayed 0x1112. The GPU registers were not read, because the guard wanted mfg1+mfg2. POWER_OFF answered in 176 us with return 0, and mfg1 is off again.
  - The reason is MediaTek's **PDCv2** (gpufreq_mt6895.c __gpufreq_pdc_control): the host powers MFG0-1, and the GPU's own power controller switches the shader-stack domains mfg2-12 when L2/shaders are powered through the GPU's PWRON registers. The PDC enables are MFG_ACTIVE_POWER_CON_* in MFG top config 0x13fbf400.. / 0x13fbf100...
  - **0318:** reads the GPU's registers once mfg1 is on, and dumps MFG top config plus MFG RPC 0x13f91048. `gpu 5` writes L2_PWRON = L2_PRESENT and waits for L2_READY, then SHADER_PWRON = SHADER_PRESENT and waits for SHADER_READY, logging the domains. `gpu 0` first sends SHADER/L2 PWROFF.
- **0318 test (22:41): THE GPU RUNS UNDER iOS (stage 1 done).**
  - `gpu 3`: POWER_ON (1.2 ms) turned on mfg1, then the GPU's registers read fine.
  - **Identity:** **GPU_ID 0xa8670004** (arch 10.8.6, product major 7, r0p0 status 4 = Mali-G610).
    - **Cores:** SHADER_PRESENT 0x130013 (6 cores) in STACK_PRESENT 0x33 (4 stacks); L2_PRESENT 0x1, TILER_PRESENT 0x1.
    - **MMU and memory:** AS_PRESENT 0xff (8 address spaces), MMU_FEATURES 0x2830 (48-bit VA, 40-bit PA), MEM_FEATURES 0x301, COHERENCY_FEATURES 0x1 (ACE-Lite).
    - **Other registers:** L2_FEATURES 0x07130306, L2_CONFIG 0x07130000, TILER_FEATURES 0x809, CSF_ID 0x040a0412, MCU_CONTROL/STATUS 0, GPU_IRQ_RAWSTAT 0x100 (RESET_COMPLETED).
  - `gpu 5`: L2_PWRON 0x1 made L2_READY in 20 us and switched on **mfg2 by itself (PDCv2)**. SHADER_PWRON 0x130013 made SHADER_READY 0x130013 in 150 us (STACK_READY 0x33), with **all 12 MFG domains on**. GPU_IRQ_RAWSTAT is then 0x700 (POWER_CHANGED single/all).
  - **MFG top config:** the 0x13fbf100/120/140/0c0/098/400/418/430/448/460/478 words went 0x02000001 -> 0x018d0001; 0x404 = 0x80000060, 0xb4 = 0, 0x130 = 3 (timestamp already on). The line was cut after "MFG RPC +0x" (log line too long; split it next time).
  - `gpu 0`: SHADER/L2 PWROFF went to READY 0 at once, then POWER_OFF (168 us), and all domains are off again.
  - **The CSF firmware** is /vendor/firmware/mali_csffw.bin (= mali_csffw_reload.bin, 258048 bytes, sha256 de22d2fc…; kept off GitHub; extracted with debugfs to /home/claude/gpu/fw). Header magic 0xc3f13a6e, v0.1, entries up to 0x300. It is Panthor's format: `config` at VA 0 (R), code at 0x1000000 (64 KiB RX), data at 0x2000000 (248 KiB + 2 x 4 KiB RWZ), a read-only copy at 0x2800000, protected sections at 0x3000000 (P), and **`shared` at 0x4000000 (592 KiB RW, shared, cache mode 3; 8 KiB initial data)**. It also has config options (iterator suspend, log verbosity), trace buffers (fwutf, firmware trace, fwlog, benchmark, timeline) and build info. The same arch as linux-firmware arm/mali/arch10.8 (Panthor on RK3588).
  - **GPU MPU:** gpueb_gpumpu (IPI_ID_GPUMPU, MEM_ID_MPU page table) has no MEM_ID_MPU in the WP210 DT, so it presumably is not used.
- **GPU stage 2 = xnu 0319 (kwt b2e909d, xnu run 48644615481, built 21:04 UTC, no warnings in wp210_gpu.c): boot the MCU with its CSF firmware, as kbase r32p1 kbase_csf_firmware_init / Panthor panthor_fw_init.**
  - **Firmware delivery:** the kernel reads `/private/var/mobile/gpu/mali_csffw.bin` (vnode read, at most 1 MiB). The user copies it there; it is the phone's own vendor file (sha256 de22d2fc…) and stays off GitHub.
  - **`gpu 6`:**
    - POWER_ON if mfg1 is off; refuses if MCU_STATUS != 0.
    - Soft reset (GPU_COMMAND 0x101, wait for RESET_COMPLETED), then COHERENCY_ENABLE = 31 (none: the DT has no coherency).
    - Parses the entries. Each IFACE section that is not protected goes into physically contiguous, zeroed kernel memory (kmem_alloc_contig): data copied, the rest zero, then dc civac. Protected sections are skipped, as kbase does without a protected memory allocator; Panthor also ignores the CONFIG/TRACE entries.
    - Maps each section at its MCU VA in our own 4-level AArch64 4K page tables (a 128 KiB pool of 4 KiB tables; 8 are used).
      - ATE = PA | memattr index << 2 | RW 1 << 6 or RO 3 << 6 | AF 1 << 10 | 3, plus NX bit 54 when not executable. Tables = PA | AF | 3.
      - The memattr index follows convert_mem_flags: cache mode 1 (cached) → index 0 (0x88). Every other mode becomes "none" without coherency → index 5 (0x4c). So `shared` (mode 3) is non-cacheable for the MCU.
    - L2 on. AS0: TRANSCFG 0x42000006 (AArch64 4K, PTW write-back, read-allocate), TRANSTAB = L0 PA, MEMATTR 0x084c8d888d8f88 (kbase CSF indices 0-6), then AS_COMMAND UPDATE.
    - MCU_CONTROL = AUTO (2). Waits up to 2 s for JOB_IRQ_RAWSTAT bit 31 (global interface); an MMU IRQ or GPU_FAULT ends the wait early.
    - Logs MCU_STATUS, the IRQ raw states, GPU and AS0 fault status/address, and AS_STATUS. Then GLB_VERSION, FEATURES, INPUT_VA/OUTPUT_VA, GROUP_NUM/STRIDE, PRFCNT_SIZE and INSTR_FEATURES, and the first 0x80 bytes of `shared`. Our mapping is cached, so its lines are cleaned and invalidated before the read.
  - **`gpu 7`:** MCU_CONTROL = DISABLE, wait for MCU_STATUS 0, log the faults. **`gpu 0`** now halts the MCU before the PWROFF/POWER_OFF.
  - Memory is allocated once per boot. A second `gpu 6` copies the sections again into the same memory.
  - Also: the MFG RPC value is now on its own log line (it was cut).
  - **Expected:** "MCU BOOTED", with GLB_VERSION non-zero (Panthor expects major 1-3 on arch 10.8) and GROUP_NUM about 16.
  - **If it fails, what the log tells:** AS0 FAULTSTATUS/ADDRESS = a missing mapping or wrong attributes. GPU_FAULTSTATUS 0x80-0x8a = a bus, shareability or cacheability fault (EMI/MPU or the coherency setting). Nothing at all = the MCU did not start.
- **0319 test (2026-12-10 23:09, sweetlog-gpu6.bin): THE MCU BOOTS ITS FIRMWARE UNDER iOS (stage 2 done).**
  - **Power and reset:** POWER_ON in 1.2 ms (mfg1). The soft reset completed at once (RESET_COMPLETED).
  - **Firmware load:** the 258048-byte file parsed. Seven sections were loaded (config, code, data, two scratch pages, RO copy, shared); the three protected ones were skipped. PAs are around 0x1c66xxxxx-0x1c6axxxxx. 8 page tables, L0 at 0x1c66a4000.
  - **MMU and boot:** L2 came up in 10 us. AS0 UPDATE finished at once. After MCU_CONTROL = AUTO, **JOB_IRQ_RAWSTAT bit 31 came after 55 us**, with MCU_STATUS 1, **no MMU fault and no GPU fault**.
  - **The firmware wrote its global interface itself.** The file's initial data has GLB_VERSION 0 and PRFCNT_SIZE 0. After boot: GLB_VERSION **0x01010000 (1.1.0)**, FEATURES 0, INPUT_VA 0x4002000, OUTPUT_VA 0x4003000, **GROUP_NUM 8**, GROUP_STRIDE 0xa0, PRFCNT_SIZE 0x1b, INSTR_FEATURES 0x71.
    - The initial group 0 control (file 0x3e000 = shared + 0x1000) is input 0x4004000, output 0x400c000, 8 streams, stride 0xc.
  - **Power-down:** `gpu 0` disabled the MCU (MCU_STATUS 0 at once), switched L2 off, then POWER_OFF; all domains are off.
  - The code is MOVE48 (1), MOVE32 (2), WAIT (3), STORE_MULTIPLE (21: offset 0-15, mask 16-31, address register 40-47, first data register 48-55), opcode in bits 56-63, from Mesa genxml v10.xml (fuchsia.googlesource mirror; GitHub mesa3d/mesa is not reachable from this session).
- **GPU stage 2b = xnu 0320 (kwt d447037, xnu run 48654435707; the first run 48651241736 hung in Deps building brew packages and was cancelled):**
  - **`gpu 6`** also maps the queue user I/O pages (AS0 0x4100000 RO / 0x4101000 RW, non-cacheable) and a 1 MiB suspend buffer (0x4200000, cached). This happens before the MCU starts, so AS0 never changes under it.
  - **`gpu 8` = kbase global_init:**
    - GLB_PROTM_COHERENCY 31, GLB_ALLOC_EN = SHADER_PRESENT, GLB_PWROFF_TIMER = 800 us at CNTFRQ (system timestamp), GLB_PROGRESS_TIMER 2560000, GLB_ACK_IRQ_MASK 0x0480031e.
    - Toggles CFG_ALLOC_EN/PWROFF/PROGRESS against GLB_ACK, rings doorbell 0 (0x13080000) and waits for GLB_ACK. Then a GLB_PING.
    - Logs the core READY masks and the MFG domains: does the firmware power the shader cores itself?
  - **`gpu 9` = one group and one queue in AS1, with its own tables:**
    - Ring buffer at GPU VA 0x10000000 and result page at 0x10001000, both non-cacheable.
    - program_cs, then program_csg_slot (all 6 cores for compute and fragment, tiler 1, priority 15, AS1, suspend buffer). Waits for CSG_ACK START.
    - Then 5 instructions (MOVE48 d2, MOVE32 r4/r5 = 0xcafe1234/0x600df00d, STORE_MULTIPLE r4-r5 -> [d2], WAIT 0xff). CS_INSERT = 40, doorbell 1 (0x13090000).
    - Waits up to 1 s for both words, logs the CSG/CS status, faults and EXTRACT, then TERMINATE.
  - Test: `gpu 6`, `gpu 8`, `gpu 9`, `gpu 0`, then the sweetlog.
- **0320 test (2026-12-11 00:01, sweetlog-gpu9.bin): global init works; the queue test stopped too early (my bug).**
  - `gpu 6` was as in 0319: GLB 1.1.0 after 58 us. The queue pages and the suspend buffer are mapped, with 9 page tables.
  - **`gpu 8`:**
    - CNTFRQ is 13 MHz, so PWROFF_TIMER = 10 (800 us).
    - **The CFG_ALLOC_EN/PWROFF/PROGRESS toggles were acknowledged in 42 us** (GLB_REQ 0 -> 0xe, GLB_ACK 0xe). **PING answered in 23 us** (GLB_ACK 0x10e). JOB_IRQ bit 31 rises with each acknowledge.
    - The shader cores stay off (SHADER_READY 0, mfg1-2 on only; TILER_READY 1, L2 1). The firmware powers cores when there is work.
  - **`gpu 9`, group and stream:**
    - Group 0: input 0x4004000, output 0x400c000, **SUSPEND_SIZE 0x6600**, PROTM_SUSPEND_SIZE 0x6600, 8 streams with stride 0xc.
    - Stream 0: FEATURES 0x7085f (**96 registers, 8 scoreboards**, compute/fragment/tiler), input 0x4014000, output 0x4054000.
  - **`gpu 9`, what went wrong:**
    - AS1 UPDATE is fine. The CSG START request (REQ 0x11, CS_REQ 0x501, EP_REQ 0xf0010606) was sent, but the wait ended after 0 us. **MMU_IRQ_RAWSTAT was 0x20000 = AS1 COMMAND_COMPLETED from our own UPDATE**: on CSF GPUs bits 16-31 are command completion, not bus errors (Panthor masks them out; dri-devel 2025-04 "Let IRQ handlers clear the interrupts themselves").
    - No CSG_ACK was seen in that 0 us. The group was not terminated before `gpu 0` (that stopped the MCU cleanly anyway).
- **0321 (kwt 4e87ee3, xnu run 48658954387; run 48658193760 hung in Deps and was cancelled. The workflow now installs only missing brew packages (no source upgrades of bash/cmake), kwt "xnu workflow: do not upgrade preinstalled brew packages"):**
  - Only MMU_IRQ bits 0-15 count as faults (GU_MMU_FAULTS), and the command-completed bit is cleared after the AS1 UPDATE.
  - A failed group start now terminates the group.
  - After a good first kick, gpu 9 sends a second one: MOVE48 d8 = result + 0x40, MOVE32 r10 = 1, then SYNC_ADD32 (opcode 37: data register bits 32-39, address pair 40-47, scope 1-2 = 0 system, wait mask 16-31, signal slot 48-51), then WAIT 0xff. The 32-bit sync object at result + 0x40 must become 1.
  - Same test as 0320 (boot image gpu10).
- **0321 test (2026-12-11 07:18, sweetlog-gpu10.bin): THE GPU RUNS OUR COMMAND STREAMS (stage 2 complete).**
  - **`gpu 6` / `gpu 8`:** as before. Boot took 58 us, the configuration ack 41 us, the ping 16 us.
  - **`gpu 9`, setup:** the AS1 UPDATE sets MMU_IRQ_RAWSTAT 0x20000 (command completed, as expected). **Group 0 START was acknowledged after 44 us**: CSG_ACK 0x11, CS_ACK 1, CS_ACTIVE 1, JOB_IRQ_RAWSTAT 0x1 (the CSG 0 interrupt).
  - **First kick:** the result page read **0xcafe1234 0x600df00d 42 us after doorbell 1**. EXTRACT 40, and CSG_ACK became 0x20000011: the firmware toggled bit 29 (CSG IDLE event).
  - **Second kick: the SYNC_ADD32 sync object became 1 after 29 us.** EXTRACT 72, and CSG_ACK became 0x30000011 (bit 28, SYNC_UPDATE event).
  - **Clean shutdown:** TERMINATE was acknowledged after 58 us (CS_ACK 0, ACTIVE 0). No MMU, GPU or CS fault anywhere. `gpu 0` then powered down cleanly.
  - Mesa source: github.com/mirror/mesa works from this session (sparse clone, 26.2.0-devel at e24dc5b, the same commit sweetgl-sw uses). It has src/panfrost (genxml v10.xml, lib/kmod/panthor_kmod.c, vulkan/csf) and gallium/drivers/panfrost (pan_csf.c).
- **Stage 3 plan (sent to the user 07:2x):**
  - **Kernel GPU service:** an IOKit service with the Panthor uAPI semantics, as SweetGPU / sweet_drm.c did for msm on the Pixel. It provides DEV_QUERY, per-client VM on AS1-7 with VM_BIND, BO create/map, GROUP_CREATE / SUBMIT with Panthor's call wrapper (FLUSH_CACHE2, CALL, SYNC_ADD64, ERROR_BARRIER), and later a tiler heap.
  - **Interrupts:** GPU/MMU/JOB = SPI 0x200/0x201/0x202 = INTIDs 544/545/546 (level), through sweet_spi_attach (pe_fiq.c). No WP210 driver uses interrupts yet.
  - **User space:** a test tool, then sweet_drm for Panthor (DRM ioctls + syncobjs) and Mesa panfrost gallium (v10 CSF) built through tools/sweetgl.
- **Stage 3a = xnu 0322 (kwt f6ccb2f, xnu run 48724906913; 48721903580 failed: MIN/MAX are not defined for IOKit C++) + tools/sweetmali (sweetmali workflow run 48721905064, sweetmali-test sha256 5915d57e…): the SweetMali service.**
  - **Core (wp210_gpu.c + wp210_gpu.h):**
    - wp210_mali_up: map, halt a leftover MCU, boot, global init, interrupts. Done on a client's first call, with the user's process context for the firmware read.
    - Queue user I/O pages for 8 slots x 8 queues at MCU 0x4100000 + (slot*8+q)*0x2000, mapped before the MCU starts. Suspend buffers 0x4200000 + slot*0x20000.
    - csg_start/stop: program_cs for each queue, then program_csg_slot. A group's queues share doorbell slot+1, as Panthor does.
    - cs_kick (CS_INSERT + doorbell), cs_extract.
    - AS set (unmapped = TRANSCFG 1) and AS flush (LOCKADDR 0|47 = all 2^48, LOCK, FLUSH_MEM, wait ACTIVE).
    - wp210_mali_process, after kbase process_csg_interrupts/process_cs_interrupts:
      - acks CSG SYNC_UPDATE/IDLE/PROGRESS events, CSG_IRQ_ACK = IRQ_REQ, CS FATAL/FAULT (logged, acked, CSG_DB_REQ toggled), then the CSG doorbell;
      - GLB events acked;
      - AS page faults logged, and the AS set unmapped (kbase_mmu_disable);
      - GPU_FAULT logged.
    - **Interrupts:** sweet_spi_attach INTID 544/545/546 (SPI 0x200 GPU, 0x201 MMU, 0x202 JOB, level). The handler reads and clears STATUS, ORs it into pending, wakes the worker. After 10000 interrupts with STATUS 0, the line is masked. Masks: JOB 0x800000ff, MMU 0xffff, GPU 1. Power-down/halt/reboot paths stop them first (gu_irq_stop).
    - `gpu N` (except 4) is refused while the service owns the GPU.
  - **SweetMali.cpp (IOResources personality):** selectors 0 QUERY, 1 VM_CREATE, 2 VM_DESTROY, 3 VM_BIND, 4 BO_CREATE, 5 BO_CLOSE, 6 GROUP_CREATE, 7 GROUP_DESTROY, 8 GROUP_SUBMIT, 9 GROUP_STATE, 10 WAIT, 11 BO_SYNC, 12 SEQNO (layout in tools/sweetmali/sweetmali.h).
    - VMs: 1-7 = AS. Page tables come from 16 KiB pages carved into 4 KiB tables. Mappings are refcounted on bos, so unmap splits.
    - Bos: IOBufferMemoryDescriptor, cached user mapping. Submit flushes pages the user wrote (modified bit), as SweetGPU does. GPU memattr is index 0, or 5 when uncached.
    - Kernel VA above user_va_range for 64 KiB rings and the group's sync page, non-cacheable.
    - Panthor's call wrapper, 128 bytes per job: r92/r94 = cs_regs - 4.
    - Worker thread: interrupt wait, or a 5 ms poll while groups exist.
    - WAIT sleeps on the per-queue sync object seqno.
  - **sweetmali-test:** query, VM, 64 KiB bo at GPU VA 0x100000, group (1 queue, 64 KiB ring), then:
    - a store test (MOVE/STORE_MULTIPLE + FLUSH_CACHE2 clean, because the bo is GPU-cached);
    - 1000 submit+wait jobs, timed;
    - SYNC_ADD32 +5;
    - with `fault`, a store to an unmapped 0x7000000, which must fault, not hang.
  - CI note: on some macOS runner images brew has no bottles for gum/bash, and Deps builds Go and bash from source (22 min in run 48724906913). Bottles on others take about 50 s. The build itself takes about 23 min.
  - **Test (boot image gpu11):**
    1. Flash, reboot.
    2. Copy sweetmali-test to /var/mobile (rm first) and run it; then run `sweetmali-test fault`.
    3. Collect the sweetlog.
- **0322 test (2026-12-11 08:49, sweetlog-gpu11.bin + sweetmali-test output): THE SWEETMALI SERVICE WORKS (stage 3a done).**
  - **Service start:** on the first QUERY, 5.8 ms (POWER_ON, firmware, boot 57 us, global config 28 us, ping 14 us). A later QUERY takes 110 us.
  - **What the GPU reports:** GPU_ID 0xa8670004, CSF_ID 0x40a0412, shaders 0x130013, MMU_FEATURES 0x2830, 2048 threads. CSIF: 8 groups, 8 streams, 96 registers, 8 scoreboards. Timestamp at 13 MHz.
  - **Setup:** VM 1 = AS1 (user range 4 GiB). The bo is mapped at 0x102e18000 in the test. The group started on slot 0 in 24 us (group create in 187 us).
  - **Store job:** 221 us submit-to-done, result correct.
  - **1000 jobs:** average **139 us** submit-to-done (worst 1454 us on the first run, 187 us on the second), so **the GPU interrupts (INTID 544-546) work**; the 5 ms poll would give milliseconds.
  - **SYNC_ADD32 +5:** correct.
  - **Fault test:** store to unmapped 0x7000000. The log shows "AS1 PAGE FAULT status 0x7cc003c2 (exception 0xc2 = translation fault, access 3 = write) at 0x7000000", AS1 set unmapped, then CS_FATAL 0x10148 (exception 0x48 CS_BUS_FAULT). WAIT returned kIOReturnIOError after 151 us (outputs are not copied on an error return, hence "completed 0"). Group state FATAL_FAULT, fatal queues 0x1. TERMINATE was acknowledged after 46 us; VM destroyed. **No hang.**
  - Cleanup took 326-422 us. The service stopped and restarted cleanly between the runs.
- **Next: stage 3b**, Mesa panfrost (v10 CSF) for iOS:
  1. a sweet_drm-style libdrm/panthor shim over SweetMali;
  2. a Mesa build in CI (tools/sweetgl);
  3. a GLES test.
- **Stage 3b: Mesa panfrost for iOS (sweetgl-pan workflow run 48732847669, the first attempt built):**
  - **libpan:** Mesa's libpan OpenCL helpers need mesa_clc/vtn_bindgen2/panfrost_compile (LLVM + SPIRV-LLVM-Translator + libclc). Job `libpan` runs in a debian:trixie container (LLVM 19.1.7, libllvmspirvlib-19, libclc-19) and generates libpan_v{4..14}.{cpp,h} + libpan_shaders_v*.{c,h}. These are platform independent; the macOS job copies them into src/panfrost/libpan/.
  - **mesa-pan.patch:**
    - On darwin, panfrost is not a CL driver (with_driver_using_cl), and there is no src/panfrost/clc; libpan/meson.build uses the pre-generated files.
    - pan_kmod_bo_mmap and the LATEST_FLUSH_ID map call sweet_panthor_bo_map(); no munmap.
    - panfrost_bo_wait() calls sweet_panthor_bo_gpu_done() (SM_BO_SYNC clean+invalidate) after waiting on a GPU-written bo, because our bo maps are cached; gallium assumes uncached maps.
  - **sweet_panthor.c (libdrm + Panthor uAPI over SweetMali):**
    - drmGetVersion "panthor" 1.4 (timestamp info, priorities, BO_SET_LABEL; no user MMIO page).
    - DEV_QUERY from SM_QUERY. VM_BIND is synchronous; its signals are signalled fences.
    - Syncobjs are binary or timeline lists of fences (group, queue, seqno), checked with SM_SEQNO and waited with SM_WAIT. A broken group counts as signalled.
    - GROUP_SUBMIT: CPU waits for fences of other queues, one SM_GROUP_SUBMIT per queue submit, then signals with the job's fence.
    - TILER_HEAP_* map to selectors 13/14 (xnu 0323). Sync files and dma-bufs return -ENOSYS.
  - **sweetgl.c / sweetgl-pan-test:** SWEETGL_PANFROST screen = panfrost_drm_screen_create(fd, cfg). renderonly_create_kms_dumb_buffer_for_resource is a stub (renderonly.c needs libdrm). SWEETGL_STDERR=1 sends the log to stderr. Programs named sweetgl-* skip the EAGL install.
  - **Build:** 76 static libraries, ninja -k 0, 0 failures in 4.5 min. sweetgl.dylib (20.9 MB, sha256 21687c71…) and sweetgl-pan-test (20.3 MB, sha256 23ea399c…) linked with no undefined symbols.
- **xnu 0323 (tiler heaps):**
  - Selectors 13 HEAP_CREATE / 14 HEAP_DESTROY: a zeroed context plus initial chunks in the VM's kernel range, cached. Chunk headers link to the previous head: GPU VA | size >> 12.
  - TILER_OOM is left unacknowledged by wp210_mali_process. The worker then grows the heap by one chunk (up to max_chunks, while vt_start - frag_end <= target_in_flight), or answers 0, through wp210_mali_cs_heap_reply: CS_TILER_HEAP_START/END, the TILER_OOM acknowledge, CSG_DB_REQ, then the doorbell.
  - Kernel buffers can be any size (pa list allocated).
- **Stage 3b, first runs on the phone (2026-12-11, kernel gpu12 = 0323):**
  - Mesa came up: "Mali-G610 MC6 (Panfrost)", OpenGL ES 3.1, shaders compiled, jobs ran, no GPU faults and no hangs.
  - PAN_MESA_DEBUG=linear,noafbc,nocrc: clears are right (read back directly). In AFBC mode the read-back is a GPU blit (a draw), so it showed zeros.
  - "export failed": panfrost_fence_create() exports a sync file. Fixed in mesa-pan.patch: on iOS, the fence is a new syncobj given the context syncobj's fence (drmSyncobjTransfer).
  - sweetgl-pan-test now runs the GL steps one at a time:
    1. clears
    2. compute writing a buffer
    3. compute reading a CPU-filled buffer
    4. a gl_VertexID triangle
    5. a vertex-buffer triangle
    6. the selftest
  - Shim options: SWEET_PANTHOR_DEBUG=1 (log every object, submit and wait), SWEET_PANTHOR_FLUSHALL=1 (flush every bo before each submit), SWEET_PANTHOR_DUMP=1 (wait after each job, then log the tiler heap and geometry buffer through xnu 0325's DEBUG_READ). Optional second argument: which steps to run.
  - **Compute's first write faulted:** AS1 status 0x10003c3, translation fault level 3, write, at a bo bound just before the submit. SweetMali flushed the GPU MMU only when a bind replaced a mapping, so the GPU still had the empty page-table entries cached. The VM was then unusable and every later VM_BIND returned EINVAL.
    - Workaround in the shim: bind each map twice (the second bind replaces, which flushes).
    - Fix: xnu 0324 flushes (LOCK + FLUSH_MEM) after every map and every kernel buffer, including TILER_OOM chunks.
  - With the workaround: clears and both compute steps OK. The SWEET_PANTHOR_FLUSHALL run behaved the same, so CPU-to-GPU flushing is fine. Triangles (also from gl_VertexID) are not drawn and there is no fault.
    - The trace showed the tiler allocating the polygon list from the heap top (descriptor top moved down 0x580 per pass), but heap bottom, completed top/bottom and private state stayed 0: no primitive was binned.
  - **Cause (xnu 0326):** SweetMali's PTEs had no shareability bits. With the AS memattrs' SH_MIDGARD_INNER, inner-shareable is what makes a page coherent between the GPU's own agents (shader-core load/store caches, tiler, fragment). Panthor maps cached pages IS (uncached OS); kbase maps BASE_MEM_COHERENT_LOCAL memory, tiler heap chunks included, with SHARE_INNER_BITS (3 << 8). 0326 maps cached pages IS and uncached OS.
  - xnu 0325: SweetMali selector 15 DEBUG_READ (vm, GPU VA, size <= 4 KiB) reads GPU memory through the VM's page tables, kernel objects included.
- **Result with kernel gpu13 (0324-0326), 2026-12-11 14:20: Mesa GLES draws on the GPU.**
  - linear,noafbc,nocrc run: every step OK, ending with "MESA GLES ON THE GPU WORKS":
    - clears
    - compute (both steps)
    - triangles: 2016 red, 2080 blue of 4096 pixels
    - selftest: red at (32,32), blue at (224,224)
  - A second frame (clear, draw, finish) takes 0.37 ms.
  - Default (AFBC) run: steps 1-5 OK. The selftest read zeros: its second context got group handle 1 again, and the shim's done_seq[1][0] (13, from the first group) made the new jobs #2/#3 look finished, so the read-back ran before the blit.
    - Fix in sweet_panthor.c: a group created or destroyed on a handle bumps a per-handle generation and clears done_seq; fences of an older generation count as signalled. Also removed the double bind, since 0324 flushes the MMU on map.
- **Stage 4 groundwork (CoreAnimation's EAGL on panfrost):**
  - **xnu 0327:** SweetMali selector 16 BO_IMPORT (IOSurface id → handle, size). The surface's memory descriptor (from SweetSurface) is prepared for the bo's life and mapped by VM_BIND like any bo. CPU writes in any process show in the pages' modified bits. Unmanaged memory (the panel) is not flushed at submits. Imports do not count toward the 1 GiB bo budget.
  - **Shim:** sweet_drm_import_iosurface() over BO_IMPORT. dma-buf stand-ins: an fd (a /dev/null dup) stands for a bo in drmPrimeFDToHandle/HandleToFD, and sweet_panthor_fd_size() gives the size.
  - **mesa-pan.patch:** pan_kmod_bo_import takes the size from the shim instead of lseek. panthor_kmod treats imported/exported bos as unshared (their own timeline syncobj, no dma-buf sync files) and skips the sync-point migration on export.
  - **eagl.c:** on panfrost, IOSurfaces reach resource_from_handle as FD handles (closed after the import).
  - **sweetgl-pan-test step 7:** the GPU draws into a BGRA IOSurface that the CPU reads, and samples one the CPU filled.
  - **Deployment still to decide:** backboardd loads sweetgl via `sweetenv=backboardd:DYLD_INSERT_LIBRARIES=/usr/standalone/update/ramdisk/arm64SURamDisk.dmg` (the llvmpipe dylib written into that file's extent). The panfrost dylib (~21 MB) fits that space, but a failure would take the UI down until the llvmpipe dylib is written back. A safer option: one dylib with llvmpipe and panfrost, plus a runtime switch file.
- **Kernel gpu14 (xnu 0327), 2026-12-11:** sweetgl-pan-test (run 48782467039) passes every step in both modes (linear,noafbc,nocrc and AFBC), with the IOSurface steps: 7a "row 0 starts 0000ffff, 2016 red, 2080 blue", 7b 4096 green. sweetlog clean. Clear + draw + finish: 0.3-0.5 ms a frame.
- **Stage 4: the combined shim (decided: one file, a switch, the CPU as fallback).**
  - **llvmpipe-test 9713c77:** one dylib with llvmpipe, softpipe and panfrost.
    - sweetgl.c uses panfrost when SGLDRIVER=panfrost, or, with no SGLDRIVER, when `/var/mobile/gpu/sweetgl-driver` starts with `panfrost`. Otherwise, or when the GPU cannot start, it uses llvmpipe as before.
    - Guard: each GPU start counts in `/var/mobile/gpu/sweetgl-gpu-tries` (backboardd is uid 501: the file must be 501's). 120 frames at least 20 s after the start clear it. After 3 starts that never got there, llvmpipe until the file is deleted. Test programs (`sweetgl-*`) skip the guard.
    - PAN_MESA_DEBUG=nofp16 by default.
    - eagl.c on the GPU: no CPU fast paths. IOSurfaces are imported through BO_IMPORT as FD handles. Surfaces drawn since the last flush get SM_BO_SYNC after glFinish, because the kernel copies the displayed surface to the panel with the CPU.
    - The build also makes sweetgl-pan-test (SGLDRIVER=panfrost unless set). An llvmpipe run of it is not possible: llvmpipe's JIT needs `sweetjit=`, which names only backboardd, and a copy named backboardd would also get the old shim through sweetenv.
  - **Duplicate-symbol bug (fixed in ecdf7af):** the first build (run 48791394440; LLVM rebuilt because its cache had expired) linked every static library of the configuration, libglsl_standalone.a included. That is the offline compiler's stubs of Mesa functions: `_mesa_program_state_flags` returning 0, `_mesa_reference_shader` without reference counts, and so on. ld reported 12 duplicate symbols and kept one definition of each.
    - ecdf7af leaves the `*standalone*` libraries out (76 libraries) and fails the build on any duplicate symbol. The link has no undefined symbols, so nothing needed them.
    - wp210-a55-step's build-pan.sh got the same filter (e553fd1, not pushed yet). The GPU tests ran with that link.
  - **ecdf7af build (run 48806385848, macos-15-intel: no arm64 runner was free for 30 minutes, x64 LLVM cache hit):**
    - sweetgl.dylib: 55009424 bytes, sha256 766b73dc…ea8ba (fits under the bundle at 96 MiB).
    - sweetgl-pan-test: 55590832 bytes, 86543bec….
  - **Install from iOS:** `notes/scripts/ios-install-sweetgl-gpu-ecdf7af.sh`.
    - `--check` (read only) checks:
      - the new dylib's size and sha;
      - that it fits below 96 MiB;
      - the shim file's size and the SWSSHB01 bundle at block 24576;
      - that the first 51412768 bytes are 606a1cb (b7eaf67a…);
      - that reboot and sync exist, and 200 MB are free.
    - `--install` makes the same checks, then backs up the first 96 MiB to `/var/mobile/sweetgl-area-backup.bin`.
    - The write then runs detached, because backboardd maps the old shim from this file and crashes once it changes. The writer ignores HUP and PIPE and uses `toybox setsid` when it exists. Dropbear has its own session (POSIX_SPAWN_SETSID), so launchd's kill of backboardd's process group does not reach it.
    - The writer then does dd, sync, verify, and reboot. If verify fails, it restores the backup and reboots. The log is `/var/mobile/sweetgl-install.log`.
    - The kernel caches a loaded file's code signature per vnode, so the new shim only loads after the reboot.
    - The script's logic was checked on a sparse copy of the layout: check, install, verify, the restore path, and "already installed".
- **ecdf7af installed (2026-12-11 20:38):**
  - Before the install, both sweetgl-pan-test runs passed every step (linear,noafbc,nocrc and the default with nofp16).
  - The writer used toybox setsid; `--check` passed, then VERIFIED and reboot.
  - On the CPU (no switch file) the phone came back with SSH from the new shim.
- **First boot with CoreAnimation on the GPU (switch file `panfrost`, sweetlog-gl1):**
  - The GPU came up cleanly: "panfrost start 1 of 3", MCU booted, "screen Mali-G610 MC6 (Panfrost)", EAGLContext, group slot 0 started, CA's first two programs linked.
  - Then IOMobileFramebuffer swap_begin (sel 4) and nothing more from the display path; the screen kept the boot text.
  - No fault, no TILER_OOM, no Mesa error visible. backboardd was alive and almost idle (PROF: 661 then 460 samples a round, none in sweetgl), i.e. blocked: sweet_panthor's fence_wait loops on SM_WAIT for ever when a job never finishes.
  - The kernel acknowledged CSG PROGRESS_TIMER_EVENT (bit 31 of CSG_EVENTS) silently, so a stuck stream never turned into an error.
  - The user removed the switch file and rebooted to get back to the CPU.
- **Diagnostic round:**
  - **xnu 0328 (kwt 645074b):**
    - PROGRESS_TIMER_EVENT is logged with each queue's state (now with the SYNC_WAIT pointer and value) and times the group out (TIMEDOUT | FATAL_FAULT, every queue fatal), like panthor.
    - Selector 17 QUEUE_STATE {group, queue} returns and logs CMD_PTR, STATUS_WAIT, BLOCKED_REASON, WAIT_SYNC pointer and value, SCOREBOARDS, REQ_RESOURCE, EXTRACT, INSERT, ACTIVE and the CSG state.
    - Note: gu_cs_log's EXTRACT/ACTIVE come from slot 0 queue 0's pages (a bring-up shortcut); QUEUE_STATE reads the right ones.
  - **llvmpipe-test ad79b67:**
    - A wait for one job longer than SWEET_PANTHOR_HANG_S (5 s), or a group reported broken, logs "GPU FAILURE": the queue state, the commands around CMD_PTR, the sync object waited on, and the thread's stack (image + offset; symbolize with the artifact's sweetgl.unstripped.dylib and llvm-nm).
    - Then sweetgl_gpu_failed(): tries file 3 plus `/private/var/tmp/sweetgl/gpu-off` (writable by backboardd), then abort, so backboardd comes back on llvmpipe without help. SWEETGL_GPU_FAILURE=continue keeps going.
    - `/private/var/mobile/gpu/sweetgl-env`: NAME=VALUE lines become backboardd's environment at load (not overriding), for SWEET_PANTHOR_DEBUG, PAN_MESA_DEBUG, MESA_LOG_FILE and so on, without boot-args.
    - kwt's copy of sweet_panthor.c is now behind lp-wt's.
- **Diagnostic boot (gpu15 + shim ad79b67, SWEET_PANTHOR_DEBUG=1 via sweetgl-env; sweetlog-gl2):**
  - CA drew its first frames on the GPU (swap_submit happened) and hung at job 14. The safety net worked: "GPU FAILURE: a GPU job did not finish: group 1 queue 0 job 14 (waited 5017 ms): completed 12, submitted 14", gpu-off written, abort, backboardd back on llvmpipe (Apple logo, spinner, home screen, touch).
  - Queue state: EXTRACT 0x600 (= 12 jobs × 128 bytes, job 12's end), INSERT 0x700 (jobs 13-14 in the ring), no fault, CSG/CS events all acknowledged. CMD_PTR/STATUS_WAIT were 0: stale, because QUEUE_STATE did not ask for a CSG STATUS_UPDATE.
  - Just before job 13: BO_CREATE + VM_BIND (bo 22) while job 12 was still running. vmBind's flush (0324) = wp210_mali_as_flush, which wrote AS_COMMAND LOCK then FLUSH_MEM back to back.
  - LOCK drains the AS's transactions, which is slow when the GPU is busy in the AS, and a command written while AS_STATUS.ACTIVE is set is not taken. So FLUSH_MEM (which also unlocks) was lost, the whole VA range stayed locked, and every AS1 access stalled, including the ring fetch.
  - The pan tests bind while the GPU is idle, so they never hit it. The first GPU boot (gl1) hung in frame 1 the same way (a bind right after job 2's submit).
- **xnu 0329 (kwt 41e5474, run 48891398763, flashed as gpu16):**
  - As panthor's write_cmd/wait_ready: wait for AS_STATUS.ACTIVE clear before LOCK, before FLUSH_MEM, after it, and before UPDATE in as_set. A flush ≥ 2 ms or failing is logged.
  - QUEUE_STATE first requests CSG STATUS_UPDATE (bit 3).
  - The xnu workflow's Deps no longer compiles gum/bash from source (Homebrew has no Intel bottles any more): a gum stub, and bash 5.2.37 from GNU's tarball in the Actions cache. 2 min 18 s uncached, 8 s cached, instead of 18-34 min.
- **gpu16 + shim ad79b67, GPU on (sweetlog-gl3, video):** CoreAnimation runs on the GPU (over 1000 jobs in about 2 minutes, the guard cleared, no failure).
  - Home screen, icons, Control Center blur, Spotlight and keyboard all draw.
  - The Control Center glyphs for airplane, cellular and flashlight are solid white/pink boxes: three 2-byte-per-pixel surfaces failed EGLImageTargetTexture2D with 0x502.
  - "more than 8 IOSurfaces drawn between flushes (28 not invalidated)".
  - The user felt it slower than llvmpipe. SWEET_PANTHOR_DEBUG was on: it logs every call and filled the 4 MiB log.
    - Slow frames (20-100 ms) averaged 45-70 ms wall: 13-45 ms CPU on the display thread, 31-46 ms "off" (blocked or not running), finish 0.2-0.6 ms.
  - Maps shows no map: VectorKit draws with Metal in the app (stage 5), not through backboardd's GL.
- **Shim c2bfe0a (run 48895511862: 55009984 bytes, sha256 2fce486c…5eaa):**
  - On the GPU, a surface whose texture import fails is copied (upload_format), and the log names its fourcc, bpe and pipe format.
  - 64 drawn surfaces tracked per flush.
  - Install: `notes/scripts/ios-install-sweetgl-gpu-c2bfe0a.sh` (over ad79b67).
- **CI:** the sweetgl-llvmpipe Deps no longer installs Homebrew flex: it compiled from source with libunistring, 5-8 min, on Intel. macOS's flex 2.6.4 is used instead (59e2ec0).
- **c2bfe0a installed, GPU on, logging off (sweetlog-gl4):** the Control Center glyphs draw correctly; the user feels it a bit faster than with the debug logging.
  - The three surfaces were LA08 (bpe 2, pipe format 318 = L8A8): panfrost does not sample L8A8 in place, so they are copied now.
  - No GPU failure, no flush > 2 ms.
  - Light animation runs at 60 fps (16.7 ms frames, ~2.2 ms CPU).
  - Heavy frames are CPU-bound: about 50 ms wall with 46-62 ms CPU on CA's display thread, of which only 10-19 ms is in draw calls.
  - Interaction windows: slow frames average 72-82 ms wall, 15-28 ms CPU, 44-64 ms "off".
  - No like-for-like llvmpipe numbers yet: the old llvmpipe logs are idle. The PROF PC histogram is system-wide, not per process.
- **Profiling the GPU path (sweetlog-gl4, kernel symbols via `xnu.yml symbols_from_run=48891398763`; now on Linux with llvm-nm, 45 s):**
  - backboardd rounds 2-3: 10180 interrupts, **73% in kernel mode**.
  - Kernel leaf: FlushPoC_DcacheRegion 36%, ml_set_interrupts_enabled 15% (wake-ups), lock/fast-fault bits a few %.
  - Callers: SweetMaliUserClient::submit 33% (sm_bo_flush_written over every map), boSync 3.5%, pmap_clear_modify / arm_force_fast_fault 4%.
  - The PROF pc list is backboardd's own (the top 640 pcs; callers tagged in the low bits), so user leaf pcs are under-listed. Use the "by cpu" totals and the kernel count for shares.
  - The shared-cache slide is in UBT lines (`slide 0xd4cc000` in gl4).
  - `notes/tools/prof-images.py` maps pcs to images (cache image list of the phone's dyld_shared_cache_arm64 header, slide, dylib base, SYM lines).
- **xnu 0330 (kwt e4e85e3, run 48900124715, gpu17):** BO_CREATE flag SM_BO_WC (bit 8).
  - The buffer is allocated kIOMapWriteCombineCache and mapped so into the task, like panthor without DRM_PANTHOR_BO_WB_MMAP, which gallium panfrost never sets.
  - Submits skip such bos (DSB first), and BO_SYNC on them is a barrier.
  - The returned size has bit 63 set when WC took effect; it falls back to cached when the WC allocation or mapping fails.
  - Every 10 s: "SWEET GPU: submit flushes in N s: submits, pages of imported surfaces / created bos, us".
- **Shim 4763c9d (run 48900240284; 55010000 bytes, sha256 f92848aa…28df):**
  - Asks for SM_BO_WC and skips bo_gpu_done invalidation for WC bos. SWEET_PANTHOR_CACHED=1 (env file) restores cached bos.
  - Logs "sweetgl: images: sweetgl.dylib at …; shared cache at … slide …".
  - The hash_from_run job prints SYM lines.
  - Install: `ios-install-sweetgl-gpu-4763c9d.sh`.
  - The sweetgl-llvmpipe Deps took 18 s with Apple's flex.
- **Comparison plan (auto test, `build-boot.sh gpu17auto auto`):** GPU with WC bos, GPU with SWEET_PANTHOR_CACHED=1, CPU (llvmpipe), on the same kernel and shim.
- **Auto test A/B/C (gpu17auto = xnu 0330 + `wp210auto=90`, shim 4763c9d; 2026-12-12 09:45-10:05).** Rounds 2-3, steps without idle; "frames" counts framebuffer swaps in the step window:

  | run | frames | first frame, mean (median) |
  |---|---|---|
  | A: GPU, write-combined bos | 610 | 312 ms (219) |
  | B: GPU, cached bos (`SWEET_PANTHOR_CACHED=1`, as before 0330) | 403 | 410 ms (272) |
  | C: CPU, llvmpipe | 869 | 310 ms (220) |

  - Write-combined bos: +51% frames on the GPU.
  - Round 1 (cold): the GPU is far ahead. llvmpipe had single-frame steps with first frames of 0.9-2.9 s (spotlight, home, cc_up); the GPU had 216-481 ms.
  - Submit flush statistics:
    - B flushed ~5-6 M pages of created bos and ~2-3.6 M of imported surfaces per 10 s, about 4 s of CPU per 10 s.
    - A flushed no created bos, but still 1.2-6 M pages of imported surfaces (up to 3.3 s per 10 s). That is every page of every imported surface at every submit, up to 4000 pages (63 MB) each.
  - sweetprof A (kernel symbols of run 48900124715): backboardd 66% kernel. FlushPoC_DcacheRegion 53%: under submit 36%, under boSync (rt_written invalidating every drawn surface after each frame) 17.5%. pmap_clear_modify and fast faults ~4%.
  - Why the imports: an IOSurface's pages are also mapped in the kernel, and arm_force_fast_fault leaves kernel mappings alone. So pmap_clear_modify never clears the modified bit, and the pmap-based tracking flushed everything every time (created bos too, before WC).
- **xnu 0331 (kwt 11821ce, run 48950828429) + shim 978eec4 (run 48950833848):**
  - An import is flushed (all of it) only when its surface's write seed moved since its last flush. Every non-read-only IOSurfaceUnlock bumps the seed; it is read before the flush. Import no longer clears modified bits.
  - BO_SYNC op 2 marks a surface gpuWritten. IOSurfaceLock invalidates the whole surface; the panel copy (SweetFramebuffer, the CPU paths) invalidates the rows it copies.
  - The shim's rt_written uses op 2, falling back to op 1 when it fails.
  - Risk: a CPU writer that does not lock its IOSurface would be seen stale by the GPU.
- **Run D (gpu18auto = xnu 0331 + auto test, shim 978eec4, GPU on), 2026-12-12 10:52:**

  | rounds | A (GPU, WC) | B (GPU, cached) | C (CPU) | D (GPU, 0331) |
  |---|---|---|---|---|
  | warm 2-3: frames | 610 | 403 | 869 | **1240** |
  | warm 2-3: first frame, mean | 312 ms | 410 ms | 310 ms | **277 ms** |
  | cold 1: frames | 396 | 273 | 203 | **558** |
  | cold 1: first frame, mean | 255 ms | 277 ms | 798 ms | **247 ms** |

  - The GPU now beats llvmpipe: +43% frames warm, 2.7× cold. Spotlight 83 frames vs 24-37, Control Center 62 vs 29-42.
  - Submit flushes: 0 pages of imports and of created bos, 1-42 ms per 10 s. Submits per 10 s rose to 6000-8700 in the busy windows (A: up to 2847).
  - Watch for stale content: imports are now flushed only after a CPU write seen through the seed.
  - sweetprof D (kernel symbols of run 48950828429): backboardd 62% kernel, by function:
    - wp210_mali_info 20.6% (externalMethod → submit reads ~80 GPU registers over MMIO each submit, just for cs_regs and scoreboards);
    - IPC message signing (ccsha256, ccdigest) ~10%: one Mach message per IOConnect call;
    - ml_set_interrupts_enabled 6%: wake-ups;
    - FlushPoC 0.6%.
  - Next: cache cs_regs/scoreboards (no register reads per submit); fewer IOConnect calls from the shim (e.g. map each group's sync objects read-only so fence checks read memory).
- **The user saw no stale content with 0331** (wallpaper, icons, clock, notifications all update).
- **xnu 0332 (kwt a45cc87, run 48956879977) + shim 24b6de5 (run 48956884826):**
  - submit no longer calls wp210_mali_info: cs_regs and scoreboards are read once (gCsRegs, gScoreboards).
  - Selector 18 GROUP_SYNC_MAP maps a group's sync objects read-only and uncached into the task (the sync kbuf is allocated kIOMemoryKernelUserShared). fence_done reads them instead of calling SEQNO and GROUP_STATE.
  - A broken group's objects are poisoned (status ~0, seqno = submitted), like panthor's group_term_post_processing, so the shim reports the failure from the status.
  - Destroyed groups' mappings stay until client close (32 kept).
- **Run E (gpu19auto = xnu 0332, shim 24b6de5), 2026-12-12 11:45:**
  - Warm: 1271 frames, first frame 283 ms. Cold: 590 frames, first frame 250 ms. Run D was 1240/277 warm and 558/247 cold.
  - Control Center: 85 frames (D: 62, CPU: 29-42).
  - backboardd's sampled CPU fell 37%: 29000 interrupts vs 45758 in D. Its kernel share went from 62% to 42%: wp210_mali_info is gone, IPC signing is down to ~3%, and the rest is mostly wake-ups (ml_set_interrupts_enabled 9.5%).
  - Light frames: 15.8 ms wall, 4.2 ms CPU (60 fps).
  - Many steps now sit near the same frame counts (swipes ~95, home ~100 per step), so frame counts measure the display path and the animations more than the renderer.

## GPU stage 5: Metal (started 2026-12-12 11:52, user: "Lets go on Metal")

- **Goal:** MTLCreateSystemDefaultDevice() returns a device that draws on the Mali, so Maps' map (VectorKit, Metal in the app process) appears.
- **Approach (proposed):**
  - **Back end: gallium panfrost**, the same stack as backboardd's GL (sweet_panthor, SweetMali, IOSurface import, fences). PanVK (Vulkan 1.2 conformant on G610) stays a fallback if gallium gets in the way (bindless/argument buffers).
  - **Shaders: AIR (LLVM bitcode in .metallib) -> NIR -> Valhall**, translated in-process with the LLVM already in the shim (llvmpipe), unstructured NIR + nir_lower_goto_ifs (as Mesa does for OpenCL SPIR-V). Device/constant pointers -> global memory (all bos are mapped in the VM), threadgroup -> shared, textures/samplers -> gallium slots, buffer addresses in a driver constant buffer.
  - **API:** our own MTLDevice/queue/command buffer/encoder/resource classes. Encoders record a compact command list; commit replays it into a pipe_context on a queue thread (Metal allows encoding on many threads; gallium contexts are single-threaded). Unknown selectors are logged (forwarding), so missing SPI shows up in the log.
  - **Discovery:** to be decided from the survey: Metal.framework's device registration (+[MTLIOAccelDevice registerDevices], IORegistry MetalPluginName / MetalPluginClassName, bundle in /System/Library/Extensions) vs. interposing MTLCreateSystemDefaultDevice. No Sandbox.kext in our kernel, so an app may open our user client.
- **Steps:** (1) survey, read-only (notes/scripts/metal-survey.sh: Metal, IOGPU, AGXMetalA11, MTLCompiler, MetalKit, IOAccelerator cache pieces; all metallib names; VectorKit's and Maps' metallibs; bundle lists and Info.plists; kept off GitHub). (2) AIR -> NIR translator + an on-phone tool that translates every VectorKit shader and logs failures. (3) Metal driver on gallium + a triangle test into an IOSurface. (4) hook it into Metal.framework; CAMetalLayer drawables composited by backboardd. (5) Maps: fill in what VectorKit uses.
- **Cache pieces (sub-cache, 4 KiB block, blocks):** Metal .01 6584 x 448, IOGPU .31 404 x 52, AGXMetalA11 .39 8930 x 447, MTLCompiler .17 21521 x 149, MetalKit .29 7156 x 27, IOAccelerator .15 13427 x 6, libMTLCompilerHelper .29 18067 x 2, QuartzCore .03 5368 x 845, VectorKit .09 15064 x 3126, libLLVM .19 92 x 9971. TEXT sub-caches are odd-numbered; file offset = address - (0x180000000 + the sub-cache's VM offset).
- **Survey result (metal-survey.zip, 2026-12-12 18:00; files kept off GitHub in /home/claude/metal/survey):**
  - **How Metal finds a driver (Metal.framework, MTLRegisterDevices at 0x181b144c8, plugin loader 0x181a3c7c8):** IOServiceGetMatchingServices(IOServiceMatching("IOAcceleratorES")); per service: property MetalPluginName -> NSBundle bundleWithPath:"/System/Library/Extensions/<name>.bundle"; property MetalPluginClassName -> [bundle classNamed:] (else principalClass); the class must pass an isSubclassOfClass: check against a Metal class (classref 0x1dcdc0f70, probably MTLIOAccelDevice: see the runtime dump); then [[cls alloc] initWithAcceleratorPort:service] and MTLAddDevice (asserts conformsToProtocol MTLDevice and MTLDeviceSPI). So: a kernel IOService of class IOAcceleratorES with the two properties + our bundle in /System/Library/Extensions; Metal then loads it in every process (gate by process name at first, so backboardd's CoreAnimation does not switch to Metal).
  - The iPhone 8 driver bundle AGXMetalA11 (principal class AGXPrincipalDevice; AGXA11Device, AGXA11Family* classes per Metal object; the code is in the cache, the bundle holds metallibs and data).
  - **Maps' shaders:** VectorKit default.metallib = 309 functions (141 vertex, 166 fragment, 2 kernel; AIR 2.5, Metal 3.0, iOS 16.7) + AlloyCommonLibrary 13. **Upstream llvm-dis 18 reads all 322.** Used: math (convert, dot, mix, clamp, rsqrt, pow, min/max3, median3, fract, floor, log2, exp, dfdx/dfdy/fwidth, pack/unpack), sample_texture_2d/cube, sample_compare_depth_2d, gather, read/write_texture_2d, get_width/height, discard_fragment, is_uniform; 269 function constants (with predicates, also gating varyings and arguments); stage_in vertex inputs (air.vertex_input), varyings named generated(...); constant (addrspace 2) and device (addrspace 1) buffers; constexpr samplers (air.sampler_states); clip_distance, point_size, instance_id, vertex_id, depth output. **No argument buffers, no framebuffer fetch inputs, no threadgroup memory in render shaders.**
- **Translator plan:** LLVM (the shim's) parses the function's AIR, function constants are substituted, LLVM inlines/simplifies; then a walk emits NIR (unstructured, values crossing blocks through function_temp variables, phis as stores in predecessors) -> nir_lower_goto_ifs -> lower_vars_to_ssa -> panfrost. Pointers start as 64-bit global addresses (gallium resource_get_address; all bos are mapped in the VM); constant buffers become UBOs later. Textures/samplers -> gallium slots from air.location_index. Vertex/fragment translated together at pipeline creation (varyings matched by name).
- **sweetmtl-dump (kwt 31f8685, run 48995333487):** prints Metal/IOGPU/MetalKit/IOAccelerator/AGXMetalA11 classes (superclass chain, protocols, ivars, methods with types and IMP offsets), CAMetalLayer, and all MTL*/CAMetal* protocols with their methods. Read-only.
- **Runtime dump (sweetmtl-dump, 2026-12-12 18:09, kept off GitHub):** AGXPrincipalDevice : NSObject has only -initWithAcceleratorPort:, which returns the real device (AGXA11Device : AGXA11FamilyDevice : IOGPUMetalDevice : _MTLDevice). So the plugin class only has to be an NSObject (the loader's check is isSubclassOfClass:NSObject). _MTLDevice's -initWithAcceleratorPort: is abstract (doesNotRecognizeSelector), its -init sets up queues/library builder. Protocols: MTLDevice 105 methods, MTLDeviceSPI 337 required. _MTLFunction has -bitcodeData. CAMetalDrawable (QuartzCore) uses an IOSurfaceSharedEvent, -present/-presentAtTime:, presented/scheduled handlers.
- **Existing IOAcceleratorES:** SweetFramebuffer already publishes one without MetalPluginName (CAMetalContextCreate polls for it in every CA process; sweetaccel=0 leaves it out). The first 0333 defined a second class of that name (duplicate symbols, xnu run 48996179232 failed); **0333 now gives the existing nub MetalPluginName "../../../private/var/mobile/gpu/SweetMetal" and MetalPluginClassName "SweetMTLPrincipal"**, plus the /dev/null tee for lines starting with "sweetmtl" from any process (xnu run 48998158817).
- **SweetMetal stage 1 (kwt tools/sweetmtl, sweetmtl run 48998342008):** recording driver. SweetMTLPrincipal hands out SweetMTLDevice only to processes named in /var/mobile/gpu/sweetmtl-allow (default: sweetmtl-test). All classes are ours (NSObject-based, forwarding logger: "sweetmtl: MISSING -[Class sel] types", zero return), buffers are vm_allocate'd, textures have CPU/IOSurface backing, the metallib parser lists functions and keeps each function's bitcode, command buffers run scheduled handlers, present drawables, run completed handlers on a serial queue; logs pipelines (functions, formats, vertex layout), textures, samplers, render passes, commits. **Test on the phone (18:42, old kernel, bundle loaded directly by sweetmtl-test): library 309 functions, pipeline, render pass, commit, status 4 (completed), MISSING newHeapWithDescriptor: logged, nil returned.** The artifact's bundle includes a .dSYM and came over with mode 700 directories: chmod -R a+rX so Maps (mobile) can read it.
- **xnu 0333 built: run 49001277617** (Intel runner; the run before was never given a runner, 48998158817; the xnu workflow now has a `runner` input and one concurrency group per runner). Test plan: build-boot.sh gpu20, flash; sweetmtl-test must now get the device through Metal; then `sweetmtl-test` + `Maps` in /var/mobile/gpu/sweetmtl-allow, open Maps, collect sweetlog (sweetmtl lines from Maps, crash lines). Undo: remove the allow file (Maps gets no device) or the bundle (Metal finds nothing to load).
- **Translator notes (VectorKit AIR, 2026-12-12):** after always-inline/inline/sroa/instcombine/simplifycfg/gvn/adce (llvm 18 opt, triple removed) the 309 functions use only: fmul/fadd/fsub/fdiv/fneg/fcmp, fptrunc/fpext, load/store/GEP, shufflevector/insert/extractelement, insertvalue/extractvalue, phi/br/switch(16)/select/ret, a few int ops (add/sub/mul/and/or/xor/shifts/sdiv/srem/udiv, zext/sext/trunc, icmp), alloca (8), calls to air.* and leftover helpers. Texture intrinsics: sample_texture_2d(tex, smp, coord, i1, int2 offset, i1 is_level, float bias/lod, float min_lod, i32) -> {vec4, i8}; sample_texture_cube(tex, smp, float3, i1 is_level, float, float, i32); sample_compare_depth_2d(tex, smp, i32 1, coord, ref, i1, offset, i1, float, float, i32) (PCF taps with offsets); sample_depth_2d; gather_texture_2d(tex, smp, coord, i1, offset, i32 component, i32); gather_depth_2d; read_texture_2d(tex, int2, i32 lod, i32); write_texture_2d(tex, int2, float4, i32 lod, i32 2); get_width/height_texture_2d(tex, lod). Function constants: globals in section air.fc_initializer, !air.function_constants {global, type, name, index, required}; the entry stores air.normalize_function_constant_predicate(fc) into __metal_implicit_fc_pred_N globals, which gate varyings/arguments in their metadata (!"air.function_constant", !pred). Constexpr samplers: @__air_sampler_state i64 + !air.sampler_states. Panfrost takes NIR with shader_in/out variables and does its own nir_lower_io; NIR unstructured CF (nir_goto/nir_goto_if, phis as function_temp variables as vtn does) + nir_lower_goto_ifs.
- **Metal finds SweetMetal (2026-12-12 21:56).** First tries with kernel 0333: Metal found the IOAcceleratorES with both properties and the bundle loaded, but no device. sweetmtl-test read Metal's internals at run time (slide from dladdr; selectors of its objc stubs; classref): the plugin loader's check is **[class isSubclassOfClass:_MTLDevice]** (so MetalPluginClassName must name an _MTLDevice subclass; AGXPrincipalDevice is not what the AGX service names). MTLAddDevice then checks conformsToProtocol (MTLDevice, MTLDeviceSPI) and calls -initLimits, -initFeatureQueries (and -allowLibrariesFromOtherPlatforms under a condition). Fix (sweetmtl run 49018982903): SweetMTLPrincipal : _MTLDevice (linked from the SDK's Metal.tbd), its -initWithAcceleratorPort: returns the NSObject-based SweetMTLDevice and keeps the principal alive (so _MTLDevice's dealloc never runs on an uninitialized object). Now `MTLCreateSystemDefaultDevice()` returns "Mali-G610 MC6 (SweetMetal)", registryID 0x100000133; initLimits/initFeatureQueries logged as MISSING (harmless). Metal internals used (unslid, 20H392): MTLRegisterDevices 0x181b144c8, plugin loader 0x181a3c7c8, MTLAddDevice 0x181a1b368, device array global 0x1e1d86730.
- **Maps on the recording driver (sweetlog-m1, 2026-12-12 22:00):** Maps stays up; the map area is now black (our empty frames, presented through CAMetalLayer/backboardd) with the scale, location dot, buttons and search sheet drawn on top, where it was white without a Metal device. VectorKit: newDefaultLibraryWithBundle (VectorKit default.metallib, 309) + AlloyCommonLibrary via newLibraryWithData (13); drawables 750x1334 BGRA8_sRGB IOSurfaces; render passes into a 4x MSAA BGRA8_sRGB + D32F_S8 (private storage) resolved to the drawable (store 2); drawIndexedPrimitives, updateFence:afterStages:, blit copyFromBuffer:toTexture / copyFromTexture:toTexture, addScheduledHandler/addCompletedHandler/waitUntilScheduled (no presentDrawable:, it presents itself). Textures: 256x256 B5G6R5, small RGBA32F lookup tables, 128x128 R8 with 8 levels, RG8 256x352, an 8x8 RGBA8 cube. MISSING: initLimits, initFeatureQueries, newPipelineLibraryWithFilePath:error: (nil is fine), supportsMemorylessRenderTargets, **newFunctionWithName:constantValues:pipelineLibrary:error:** (VectorKit's map functions: nil, so only 4 Alloy pipelines were made: Clear, Icon). Fixed in sweetmtl run 49019659979 (also no CPU copy for MSAA/private textures; draws per commit). AegirPoster (lock-screen poster) aborted twice at 304 s with an uncaught ObjC exception in a FrontBoardServices block; it never asked Metal for a device, probably unrelated.
- **Maps with all its pipelines (sweetlog-m3, sweetmtl run 49019659979):** 13 pipelines from 10 shader pairs (Clear, GlobeAtmosphere, GlobeStars, Grid, PolygonSolidFill, SolidRibbon, PatternedRibbon, TextureWithReverseAlpha, GlyphWithNormalHalo, Icon), all into BGRA8_sRGB 4x MSAA + D32F_S8; up to 63 draws per commit; still black (stage 1 draws nothing). All of VectorKit's function constants are bool (267), named "Namespace::name" with an index.
- **Stage 2 (lp-wt f12866e, sweetgl-llvmpipe run 49023765051): SweetMetal draws on the Mali.** The driver moved to lp-wt tools/sweetmtl and is built with sweetgl's Mesa (panfrost + LLVM 19, static) into SweetMetal.bundle (artifact "sweetmtl", installed in /var/mobile/gpu like stage 1).
  - **sweetmtl_air.c (AIR -> NIR):** LLVM-C parses the function's bitcode; function constants become constant initializers (values from the app's MTLFunctionConstantValues through Metal's own -[MTLFunctionConstantValuesInternal constantValueWithFunctionConstant:] with an MTLFunctionConstantInternal; unset ones 0); normalize_function_constant_predicate -> zext(icmp ne); helpers internal + alwaysinline; passes globalopt, ipsccp, always-inline, sroa, early-cse, instcombine, simplifycfg, gvn, adce, globaldce. Then a walk in RPO emits unstructured NIR (phis as variables stored in the predecessors), nir_lower_goto_ifs, vars_to_ssa. Buffers: constant buffer 0 of each stage = 31 64-bit GPU addresses + the shader's constant data address (byte 248); loads/stores as load_global(_constant). [[attribute(n)]] -> VERT_ATTRIB_GENERIC0+n; varyings VAR0+i in vertex output order, matched by name in the fragment function; [[color(n)]] -> DATA0+n; textures/samplers by index, constexpr samplers 16+i (their packed state not decoded yet: linear/clamp, compare from bit 63 assumed). Then nir_lower_io_passes(renumber VS inputs) as GL's linker does, so IO reaches panfrost the way st/mesa hands it (panfrost only lowers IO variables itself for internal shaders).
  - **sweetmtl_pipe.c (gallium):** one panfrost screen per process (sweet_panthor), a queue context (one thread replays committed command lists in order) and an upload context under a lock (replaceRegion/getBytes, persistent buffer maps). Buffers: PIPE_BUFFER with a persistent coherent map (= -contents) and their GPU address (resource_get_handle KMS -> sweet_panthor_bo_va: the VA recorded at VM_BIND MAP). Textures single-sampled: a pass whose color store is a resolve renders straight into the resolve texture (Maps' drawables). Drawables: IOSurface imported in place when its pitch is a multiple of 64, else rendered into our own texture and copied into the surface at completion. Command lists: render pass begin (framebuffer, clears per load action), state, draws (vertex elements in attribute order, cb0 address tables as user constant buffers, sampler views made lazily, rasterizer states cached), flush at each pass end (raw-address reads are invisible to panfrost's batch tracking), copies (buffer/texture), fill, mipmaps; commit = flush with a fence; a completion thread waits for it, marks drawn IOSurfaces (sweet_panthor_surface_written) and runs Metal's scheduled handlers (late on purpose: VectorKit presents its drawable from one), drawables and completed handlers. setBytes data from 1 MiB transient buffers returned to a pool at completion.
  - Viewport: scale y = -h/2, translate y = y + h/2 (Metal's NDC y up, row 0 at the top), clip_halfz, z scale = zfar - znear; front_ccw for MTLWindingClockwise (the flip reverses it); provoking vertex first. Compare functions map 1:1, stencil ops reordered, color write mask bits reversed.
  - Stage 1 stays: no SweetMali, or /var/mobile/gpu/sweetmtl-record present -> recording only.
  - **sweetmtl-test:** `sweetmtl-test` = three frames with Alloy's Clear::clear_vertex/clear_fragment (a triangle over the lower left half, read back; (40,56) green and (40,8) red also checks the y direction): plain 64x64, 4x MSAA + resolve + D32F_S8 like Maps, into a 750x1334 IOSurface; then 60 frames for speed. `sweetmtl-test translate` = every function of AlloyCommonLibrary and VectorKit's default.metallib translated and compiled for the Mali (SWEETMTL_NOCOMPILE=1: translate only; SWEETMTL_NIR_DIR=dir: NIR per function).
  - Not yet: compute (2 kernels), texture views of a subrange, texture-to-buffer copies, indirect draws, alloca (only Flyover shaders), real MSAA.
- **Stage 2 first test (2026-12-12 23:06, lp-wt 3rd commit, run 49025092067): METAL DRAWS ON THE MALI.** sweetmtl-test: `GPU Mali-G610 MC6 (Panfrost): screen and contexts up` in the test process next to backboardd; Alloy's Clear pipeline translated + compiled in 14 ms (the next one 1 ms); frame 1 (64x64): (40,56) ff00ff00, (40,8) ffff0000, 2016 triangle / 2080 clear / 0 other pixels: GOOD (y direction right); frame 2 (4x MSAA resolve + D32F_S8 cleared): GOOD; frame 3 (750x1334 IOSurface, pitch 3008, imported in place): 500249 / 500251 / 0: GOOD. First frame 14.6 ms after commit, then 0.1-1 ms; 60 frames with two in flight 8 ms. Buffers at GPU 0x7ffffffa0000 etc. (sweet_panthor_bo_va works).
- **Translate test (2026-12-12 23:06, sweetmtl-test translate): 312 of 322 functions translated AND compiled by panfrost's Valhall compiler, 789 ms in all** (0.4-5 ms translation, 0.1-17.6 ms compile each; NIR 0-741 instructions; function constants all at their defaults). Failures: 7 Flyover vertex functions (Flyover, FlyoverMorph, FlyoverMorphNight, FlyoverMorphBorder, FlyoverBorder, FlyoverMasked, FlyoverNight: an alloca of their VertexOut struct), StandardPostchain::postchain_ssao_fragment (alloca [4 x <2 x half>]), the 2 kernels clearTexture/downscaleTexture (write_texture_2d). All 10 shader pairs of Maps' standard map (sweetlog-m3) pass. Kept off GitHub: translate.txt (function names).
- **Maps on the GPU, first try (sweetlog-g2, 2026-12-12 23:09): the GPU firmware hung, backboardd fell back to llvmpipe.** (sweetlog-g1 was still the old Maps process, pid 1580, with the stage 1 bundle mapped: replacing the bundle does not change a running app; `kill` it.) New Maps (pid 5767): device up (`stage 2`), two groups (slot 1 queue context, slot 2 upload context); its first work is replaceRegion level by level of two R8 128x128 textures with 8 levels: texture_subdata on panfrost's AFBC textures = staging + GPU blit per level on the upload context. Job 14 of that group never finished (`completed 13, submitted 14`, waited 5 s); the kernel's CSG STATUS_UPDATE for slot 2 was not acknowledged (1.7 s), then the same for slot 0 (backboardd): the MCU stopped answering for every group. backboardd: `GPU FAILURE ... job 221525`, sweetgl-gpu-tries = 3 + /private/var/tmp/sweetgl/gpu-off, abort, restart on llvmpipe (screen black, back to the home screen). Note: the kernel's "slot N queue on request" dump prints EXTRACT/ACTIVE from slot 0's user page (gu_cs_log reads gu_uio_kva + 0x1000), and the CS status words are stale when STATUS_UPDATE is not acknowledged.
  - Cause not proven (the sweetmtl-test runs had two groups too, with backboardd idle). Changes (lp-wt, run 49027221315): one pipe_context per process (queue thread + app threads under one lock: one group, uploads ordered before later lists without waiting), PAN_MESA_DEBUG=noafbc in SweetMetal processes (uploads/reads CPU-only), GPU failure in a SweetMetal process writes /private/var/tmp/sweetmtl-off and aborts (next start records only), sweetmtl-test frame 4 = Maps' start-up uploads + an R8 texture sampled with Alloy TextureRect.
  - Recovery: `touch /var/mobile/gpu/sweetmtl-record; rm -f /private/var/tmp/sweetgl/gpu-off /private/var/mobile/gpu/sweetgl-gpu-tries; reboot` (the firmware only comes back with a reboot).
  - Kernel follow-up worth doing: recover a hung MCU (GPU reset + firmware reload) instead of leaving every process without the GPU.
- **Maps, second run (sweetlog-g3, 23:36; one group, noafbc): drew, then the GPU stopped again.** Uploads fine (19 levels, CPU). Frames: pipelines translated and compiled in 1-6 ms each (Clear, GlobeAtmosphere, Grid with Tile::splineEnabled set by name+index lookup, PolygonSolidFill, SolidRibbon, Icon, GlyphWithNormalHalo), commits of up to 219 draws finishing 2 ms after commit. **TextureWithReverseAlpha_fragment failed: with framebufferFetchSupport = true it reads the color attachment (argument air.render_target)** - framebuffer fetch is needed (panfrost: fb_fetch_output). After ~130 command buffers, right after Maps made new 750x1334 MSAA + D32F_S8 targets: Maps' group job 45 never finished, CSG STATUS_UPDATE for slot 1 and then slot 0 not acknowledged, but TERMINATE of both was (the MCU is alive: the queues/hardware are stuck). Maps aborted (sweetmtl-off), backboardd failed (`sweetgl-gpu-tries NOT WRITABLE`: the file had been deleted and /var/mobile/gpu is root's; gpu-off written).
  - Both hangs came while the app changed GPU memory (g2: staging bos per upload; g3: new render targets) with its jobs in flight; the passing tests never did. Suspect: the kernel's MMU maintenance during GPU work in that AS (wp210_mali_as_flush: LOCK of the whole 2^48 VA + AS FLUSH_MEM, per bo map/unmap; panthor locks only the changed range and uses FLUSH_PT for page-table updates). The hang dump only shows AS1's status and slot 0's user page: AS2's AS_STATUS (lock/active) is not visible yet.
  - Next: sweetmtl-test `stress render` (Maps-like frames, no allocation) vs `stress alloc` (new bos every frame, new targets every 20 frames, frames in flight) (lp-wt, run 49029718185); Maps off the allow list meanwhile (white map, no device). Recovery line now also recreates sweetgl-gpu-tries as mobile's (`echo 0 >`, chown mobile, chmod 666).
- **Stress tests (2026-12-13 08:05): the hang needs two processes busy on the GPU at once.** `stress render 600` and `stress alloc 600` (4800 new buffers, 30 new MSAA/depth target pairs while frames ran) both fine with the screen still: ~8.5 ms per Maps-sized frame (200 draws, D32F_S8, resolve into a 750x1334 IOSurface), 600 frames in ~5 s. `stress alloc 3000` while the user swiped home pages and opened Control Center (sweetlog-g4): ~2600 frames, then the same hang as Maps (sweetmtl-test's group job 2615 never finished; STATUS_UPDATE not acknowledged for slot 1, then slot 0; both TERMINATEs acknowledged; AS2 unmapped with AS_STATUS 0). backboardd failed too (tries 3, gpu-off). (The stress test's `Trace/BPT trap` at exit: its in-flight semaphore freed below its start value; fixed.)
  - **Cause (likely): every group ran at CSG priority 8.** SweetMali maps the panfrost group priority (MEDIUM) to 8 for every group; Panthor gives each resident group a distinct priority (tick_ctx_apply: csg_slot_prog_locked(..., new_csg_prio--) from MAX_CSG_PRIO 0xf). **xnu 0334** (kwt 8f3562c, run 49075365757): backboardd's group 15, every other process the highest free value from 14 down (logged "SWEET MALI: group in slot N for NAME: CSG priority P"); hang dumps read the slot's own user I/O page (EXTRACT and INSERT) and AS, plus all AS_STATUS, GPU_STATUS, SHADER_READY/PWRTRANS, TILER_READY, L2_READY. Flash as gpu21 (no auto). Then: stress alloc while swiping, then Maps (back on the allow list).
  - Also built (lp-wt, run 49075401307): framebuffer fetch in the translator (TextureWithReverseAlpha).
- **xnu 0334 verified (sweetlog-g5, gpu21, 2026-12-13 08:30):** `stress alloc 3000` while swiping finished (backboardd CSG priority 15, sweetmtl-test 14, EP_REQ 0xe0010606 vs 0xf0010606); backboardd kept 12-17k submits per 10 s, frames ~35 ms while swiping (25 ms still); slot 1 TERMINATE acknowledged, no GPU FAILURE. The phone's toybox grep has no `\|`: use `grep -E 'a|b'`.
- **Maps on the GPU with 0334 + framebuffer fetch (sweetlog-g6, 08:44): no hang, still black.** Maps got CSG priority 14; 31 pipelines translated/compiled in 1-8 ms (incl. GlowAlpha and PatternedRibbon with framebufferFetchSupport); 512+ command buffers, up to 289 draws, each done 3-8 ms after commit. **The black is the display, not Metal:** with Maps up backboardd uses two hardware layers - layer 0 = Maps' drawable IOSurface (72/73/75, direct), layer 1 = its own full-screen UI surface (1/2) - and the kernel's present() copied every layer over the one below, so the UI layer's clear pixels covered the map (the "blue dots in black" since stage 1). Swaps with mask 0x2 change layer 1 only (layer 0 keeps its surface); mask 0x7 sets layer 2 to id 0 (off).
  - **xnu 0335** (kwt 0da1d21, run 49079193014): the framebuffer keeps per-layer state across swaps (fold: the layers in a swap's mask update it, id 0 turns one off, a surface named on one layer leaves any other), and two or more layers on are composed into a fWidth x fHeight buffer (lowest copied, the others blended premultiplied source-over, exact to the rounding in a 20M-sample test) before the one scaled panel copy. The swap wait key covers all layers. Logged: "SWEET FB: layers 0xA -> 0xB at swap N", "composed in N us" (first 8).
  - Also in g6: VectorKit makes a 4x color + D32F_S8 memoryless pair per frame; each became a new 4-5 MB GPU buffer (~1300 per 10 s, kernel_task 44% of a core). **SweetMetal now shares one resource per shape for memoryless textures** (lp-wt, run 49079282132).
  - Maps presents without presentDrawable: commit, waitUntilScheduled, then the drawable's own present (CA transaction); "0 drawables" per commit is expected.
- **Maps after xnu 0335 (sweetlog-g7, photo/video 17:58): labels and icons visible, everything else black.** Layers composed (3.6 ms per swap). Diagnostics added to SweetMetal (lp-wt, builds 49133488556 / 49136855289 on macos-15-intel: GitHub had no arm64 Mac): `/var/mobile/gpu/sweetmtl-framedump` (touch again for another dump: one command list logged per draw - state, buffer contents, indices, textures with first texels, samplers - plus color/depth/stencil read back, and half-size pictures of the color target after the first draw of each pipeline and at pass ends in /private/var/tmp/sweetmtl-dump-N-K.raw, 375x667 BGRA), `sweetmtl-nodepth`, `sweetmtl-nostencil` (read once per process). Pictures stay local (they show the user's area).
  - sweetlog-g8 (first frame at launch): Clear draw (Alloy Clear, indexed quad, depth always/write, stencil replace ref 128) -> beige f9f5ed, depth 1.0, stencil 128; GlobeAtmosphere -> d4e2f0. Correct.
  - sweetlog-g9 + pictures (map loaded): Clear color (0,0,0,0), then ~190 SolidRibbon draws (thin, mostly transparent), TextureWithReverseAlpha, Icon, GlyphWithNormalHalo: the frame is transparent except labels/icons -> black on the display. **Maps was in Satellite mode** (the Choose Map card showed Satellite selected): no satellite imagery is drawn at all - VectorKit never created any pipeline for it (no Flyover/raster pipeline, no FAILED pipeline). DaVinci::ground_base_vertex/ground_fragment pipelines were created but not drawn in that frame. After switching to Explore the user sees map graphics (19:21).
  - Open: why satellite imagery is never drawn (tiles not downloaded/decoded, or a capability VectorKit checks); the 7 Flyover vertex shaders still fail to translate (alloca).
- **Maps' map drawn completely on the GPU (2026-12-13 19:45).** In Explore, background/labels/icons were right but roads, buildings and parks missing: exactly the pipelines drawn with back-face culling (cull back, winding CounterClockwise: SolidRibbon, PolygonFill, PolygonAnimatableFill/Stroke, DaVinci ground); the unculled ones (Clear, GlobeAtmosphere, Icon, glyphs) drew. sweetlog-g10: with `sweetmtl-nocull` and with `sweetmtl-flipwinding` the map is complete (roads, buildings, parks, highway). **Fix (lp-wt, run 49142673883): MTLWindingCounterClockwise -> front_ccw, default (Clockwise) front_ccw 0** - the earlier mapping assumed the viewport's y flip reverses the winding; measured, it does not. Pipeline vertex layouts are now logged ("pipeline X vertex layout: format@offset/bBuffer/sStride"): VectorKit uses r16g16(b16a16)_unorm/snorm positions, half and float attributes.
  - Next for Maps: satellite imagery (never requested by VectorKit), Flyover shaders (alloca), speed; then strip or keep the diagnostics (all off unless their files exist).
  - Confirmed 19:57 with the fix build (run 49142673883) and no diagnostics files: the complete map in Explore.

## Cellular survey (2026-12-13, user's choice; no SIM in the phone)

- **Android (modem-survey.sh, notes/tools/android; output kept local: modem-survey.txt, modem-fdt.dtb):** modem firmware `mt6895_sp_nlwcg-r16_vmoly0252_prod` (5G NR/LTE/WCDMA/C2K/GSM, MOLY), partition md1img_a/b (+ mcf_ota). **LK loads the modem image** (`/sys/kernel/ccci/lk_md`: "LK Load MD:[Enabled] LK load MD success!"), md1 boot state 4 (ready), ccci_drv V2, MTK_MD_CAP 14, postfix `1_unlwctg_n`.
  - Kernel: GKI 5.10 modules ccci_util_lib, ccci_md_all (power/boot FSM, ports), ccci_ccif (control/AT channels: CCIF + shared-memory queues, 24 rx queues), ccci_dpmaif (packet data, DPMAIF v3), ccmni (network interfaces ccmni0-20), ccci_fsm_scp, ccci_rtc/md_clk/auxadc, mddp (Wi-Fi/MD data path), mtk_mdpm/md_cooling (power/thermal).
  - Device tree: `mddriver` (reg 0x0d124000/0x2000; IRQs SPI 0xfd MD_WDT, 0xf1/0xf2 CCIF_AP_DATA0/1; power-domains <scpsys 0>; ccci-infracfg/topckgen; md_vmodem 0.8 V, md_vsram 0.8 V (VSRAM_MODEM always on), md_vdigrf 0.7 V; mdhif_type 6; power_flow_config 4; ccci,modem_info_v2), `ccifdriver@10209000` (AP CCIF 0x10209000, MD CCIF 0x1020a000, SRAM 0x200, 6 infra CCIF clocks), `dpmaif@10014000` (v3, also 0x1022d000/0x1022c000/0x1022e000, IRQs SPI 0x100 + 0x2f8, 3 infra clocks), `ccci_scp` (CCIF2 0x1023c000/0x1023d000). Reserved memory (no-map): ap_md_c_smem 0x88000000+0x4360000, ap_md_nc_smem 0x8e000000+0x120000, md_mem_usage 0xd0000000+0x2310000, 0xd3000000+0x230000, 0xd4000000+0x89c0000, 0xed600000+0xa00000, ccci_tag_mem 0xbdbf0000+0x10000 (LK -> kernel tags). iOS uses 0x1c0000000-0x2c0000000 only, so none of these overlap.
  - User space: ccci_mdinit 0 (system; boots the MD with runtime data, starts the rest), ccci_fsd (serves the modem's NVRAM files: /mnt/vendor/nvdata/md/NVRAM CALIBRAT, NVD_IMEI, NVD_CORE, NVD_DATA - calibration and IMEI, private), ccci_rpcd, mtkfusionrild (MIPC/AT over /dev/ttyC*, ccci_* ports), gsm0710muxd (disabled), emdlogger, bip_ap. 50+ ccci char devices (ttyC0-6, ttyCMIPC0-9, ccci_fs, ccci_ims*, ...).
  - The dmesg ring buffer had already lost the boot (starts at 21.8 s); the CCCI driver keeps its own boot log (dump buffers init/bootup/normal, /sys/kernel/ccci/dump_max): read that next time (/proc/ccci_dump or similar).
- **What iOS would need:** (1) kernel: MD power-on (SPM power domain, clocks, bus protection, voltages) and reset release, then the CCIF boot handshake (boot stages, runtime-data exchange) - MediaTek's eccci driver is GPL (OEM MT6895 kernel trees), upstream mtk_t7xx is a related design (CLDMA/DPMAIF, HS1/HS2 feature exchange); (2) an FSD replacement serving the NVRAM files (copied from Android's nvdata, kept on the phone only); (3) an AT/MIPC client (no SIM: modem info, radio on, network scan, signal, emergency-only state); (4) with a SIM: PDP context + DPMAIF data path as an XNU network interface; (5) iOS integration (CommCenter expects Apple basebands: hardest, optional).
- **xnu 0336 (kwt, run 49146613375): cellular step 1, read-only modem probe.** `echo "md 1" > /dev/sweetctl`: SPM MD1_PWR_CON 0xe00 + PWR_STATUS 0xf34/0xf38 bit 0 + ext buck iso 0xf2c; INFRACFG_AO bus protection en/sta 0xc50/0xc5c, 0xc40/0xc4c, 0xc60/0xc6c, MD srcclkena 0xf0c, clock gate status 0x90/0x94/0xac/0xc8/0xd8/0xe8; LK's CCCI tags at 0xbdbf0000 (v2: name[64], data_offset, data_size, next; data printed, text of img/chk/ver/hdr tags); 128 bytes of ap_md_c_smem 0x88000000, 64 of ap_md_nc_smem 0x8e000000. `md 2` adds ATF's MD boot status (SMC 0xc2000505, x1 6 MD_POWER_CONFIG, x2 4 MD_BOOT_STATUS). Lines "SWEET MD:". Source tree for the modem work: OnePlusOSS android_kernel_5.10_oneplus_mt6895 (drivers/misc/mediatek/eccci, ccci_util, soc/mediatek/mtk-scpsys-mt6895.c); md_gen 6298, power_flow_config 4.
- **0336 result (2026-12-13 21:17, kernel cell1): LK loads the modem under iOS too.** `md 1`: MD1_PWR_CON 0x4000000d (ON, ON_2ND, RST_B set, ISO clear, one ack), PWR_STATUS bit 0 = 1 / 2nd 0; bus protection not enabled; infra clocks for CCIF/CCIF1/CCIF4/CCIF5/CLDMA/DPMAIF ungated (ifrao1 sta 0x4c00, ifrao3 0x1000000). LK's 27 CCCI tags at 0xbdbf0000 (v2): md_platform MT6895_S00, md_build_ver **MOLY.NR16.R1.MP1MP2.MP.V157.4**, build 2025/01/03 (NLWCG_6895), md_capability 0xe, md1img 0x238fddc bytes, md_mem_layout / md_bank0_base 0xd0000000 (0x2310000), nc_smem_layout (0x8e000000, 20 entries) / smem_layout / c_smem_layout (0x88000000, 6) / md1_bank4_cache_info (0x88000000, 0x4360000, cache offset 0x8000000) / ccb_info (0x88300000 + 0x4000000), hdr_tbl_inf (0xd0000000, 0x1e000000, 0xe0000, 0x238fddc), err_trace (1555 bytes, starts "[CCCI][ccci_resv_named_memory:65"). Shared memory not initialised (random DRAM contents): the kernel driver sets it up. `md 2`: ATF MD_BOOT_STATUS ret 0, **boot status 0x5443000c / 0x53320000** (0x5443000c is one of the values the Android driver expects before the modem is let go). So: image loaded and checked by LK, MD waiting; the kernel's part (power-on flow, shared memory, CCIF, MD_KERNEL_BOOT_UP, handshake) is next. Android reference log next: modem-bootlog.sh (/proc/ccci_dump, /proc/ccci_log).
- **Android's modem boot (modem-bootlog.txt, local only):** let go 6.578 s → HS1 6.807 s (state 2→3) → ~150 reads / 130 writes / 241 opens of the modem's NVRAM files through FSD (6.81–7.64 s) → HS2 7.633 s → READY 7.644 s. Before the let-go: md_cd_start first boot = clear shared memory (regions without SMF_NCLR_FIRST), md_start_platform (ATF MD_CHECK_DONE "BROM PASS", MD_CHECK_FLAG, boot status, power off), power on, MD_KERNEL_BOOT_UP (ret 0, boot status 0/0, boot slave 1). md_first_power_on is 0 until the first power on ends, so the sequencer enable/disable steps are skipped then. CCIF reset (INFRA_AO 0x150/0x154 bit 8, no ccif_hw_reset_ver in the DT) happens earlier, at BOOT_WAITING_FOR_HS1. Step 2 split: **2a** start + listen only; **2b** answer HS1 with the AP runtime data (Android's 0x800-byte block, 50 features, in the log), then the FSD file service, then RPC answers (SIM GPIO names/numbers in the log).
- **xnu 0337 (kwt 2ac9b47, run 49153540456): cellular step 2a.** `echo "md 3" > /dev/sweetctl` (wp210_md.c, runs in the writer's context, ~4 s): BROM check (poll MD_CHECK_DONE 2 s; a failure powers off and stops, as Android) → CCIF reset + SRAM clear + boot-trace pointer (pattern 0x7274626e, MDSS_DBG MD view 0x40010800 + 0x6000) → power off (sequencer 0x1c803204 = 0, poll 0x310 == 0x1010001, 0x208 = 0x5000d; bus protection infra1/infra0/emi0 set + ack; PWR_ON off, status bit 0 → 0; iso 0xf2c |= 3; RST_B off; ATF MD_FLIGHT_MODE_SET 1; topckgen +0 |= 0x300) → shared memory clear (nc 0x8e000000: 0..0x28000, 0x29000..0x2c000, 0x10b800..0x110000; cached 0x88180000..0x8c300000) → power on (topckgen &= ~0x300; flight mode 0; iso clear, RST_B, PWR_ON, status bit 0 → 1; bus protection cleared emi0/infra0/infra1) → MD_KERNEL_BOOT_UP → 3 s listening: CCIF RCHNUM every 5 ms (bit 15 = HS1 on D2H_SRAM: dl_header + md_query_ap_feature head/features/tail logged, ACK low 16 bits), ATF boot status every 100 ms; at the end the CCIF registers, the MD-side SRAM and the SRAM's last 72 bytes (the modem's boot-up trace). Nothing answers HS1 yet. `md 9` = power off only (9, so a bare "md" does nothing). Lines "SWEET MD:".
- **0337 result (21:52, kernel cell2): panic before any hardware step.** `md 3` → `kmem_alloc(..., 68681728 = 0x4180000, 0x100021) failed with 3 @vm_kern.c:178`: ml_io_map → io_map takes its space from io_submap (osfmk/arm/io_map.c IO_MAP_SIZE **8 MB**, KMA_PERMANENT, KMA_NOFAIL), so the 65 MB cached clear window could never fit. It panicked in md_map2, before the first "SWEET MD" line of md 3: nothing was powered, clocked or written. Rule: ml_io_map only for small register windows; big or temporary memory windows go through ml_io_map_unmappable (kernel_map, KMA_DATA) + ml_io_unmap.
- **xnu 0338 (run 49156137893): the fix.** md_clear_phys(pa, n): page-aligned windows of at most 1 MB, ml_io_map_unmappable(base, len, VM_WIMG_IO 0x7), zero, ml_io_unmap. All four clear ranges use it; md 3 keeps only its four register pages (topckgen, sequencer, CCIF AP/MD) mapped for good. Test as before with image cell3.
- **0338 result (2026-12-13 22:14, kernel cell3): HS1 under iOS, 190 ms after the release (Android: 229 ms).** `md 3`: start state SPM config 0x1, MD1_PWR_CON 0x4000000d, md1_clk_mod 0, sequencer 0x200 0xe0 / 0x204 0x6 / 0x208 0x80000 / 0x310 0x1010001 (already "reverted"). BROM check PASS, check flags 1 1 1 1, boot status 0x5443000c / 0x53320000. Power off: MD1_PWR_CON 0x8, PWR_STATUS bit 0 → 0, iso 0x3, md1_clk_mod 0x300; flight mode SMC 0. Shared memory cleared (1 MB windows, ok). Power on: MD1_PWR_CON 0x4000000d, iso 0, bus protection sta back to 0xfbf80080 / 0xefff1800 / 0xff000020. MD_KERNEL_BOOT_UP: ret 0, boot status 0 0, boot slave 1 (= Android). Boot status 0 0 at 0 ms, 0x5443000c 0x53320000 at 100 ms. **RCHNUM 0x8000 (channel 15, D2H_SRAM) at 190 ms**: dl_header ffffffff 00000000 00000000 5555ffff = CCCI_MAGIC_NUM, channel 0 (control), reserved MD_INIT_CHK_ID; md_query_ap_feature head 0x49434343, feature bytes (support_mask low nibble: 2 must, 3 optional, 1 not supported) feature 0 = 2, features 1..40 = 3, 41 = 1, 42.. = 3 (dump showed 44 of 64), tail 0x49434343. Boot trace in the SRAM's last 72 bytes: 56552552 00000205, then 0x21 ×12, 0, 0; our pattern 7274626e / 40010800 / 6000 intact. CCIF CON/BUSY/START/TCHNUM all 0 both sides. **The modem firmware runs under iOS.** It now waits for the AP runtime data (no answer sent).
- **xnu 0339 (kwt, run 49158902782): cellular step 2b part 1, `md 4`.** Before the release (md 3 and md 4): CCIF rings as ccif_late_init (CCISM_MCU 0x8e039000: 16 rings, gen98 sizes rx 80/80/40/80/20/20/48/0/8/16 K, tx 128/40/8/40/20/20/48/0/8/16 K, each 0xEE0000EE×2 + struct ccci_ringbuf {rx read/write/length, tx read/write/length} + rx buf + tx buf + 0xFF0000FF×2 = 0xb4280 total; CCISM_MCU_EXP 0x8e0ed400: exp sizes 12/32/8/0/0/0/8 K both ways). On HS1 (md 4): feature query logged and checked against Android's answer; AP runtime data = Android's 0x360-byte block (216 words, 64 entries {id, mask|ver<<4, 0, len, data}; seed word 32 random, CLIB time words 56/57 = calendar seconds) at RUNTIME_DATA 0x8e01e800; SRAM v2_1 answer at CHDATA+0x100 (pattern 0x43434349, feature_set[1] ver 1, share_memory_support 2, rt 0x4001e800/0x800, md rt 0x4001f000/0x800, nc MPU 0x40000000/0x120000, c MPU 0x48000000/0x4360000, tail) with ccci_header at CHDATA+0xf0 (0, 172, CCCI_CONTROL_TX 1, MD_INIT_CHK_ID); BUSY bit 15 + TCHNUM 15. Then 5 s: RCHNUM every 2 ms, ACK low 16 bits, ring packets (0xAABBAABB, len, ccci packet, 0xCCDDEEFF×2, 8-aligned) logged + consumed (read pointer moved), never answered. End: MD runtime data 0x8e01f000, ring pointers, exception channels, MDCCCI_DBG / MDSS_DBG strings. md 3 / md 4 once per boot (EBUSY after). Not done: PBM DBM section levels (md_cd_smem_sub_region_init), DPMAIF start, CCB ctrl info.
- **0339 result (22:40, kernel cell4, md4.txt local only):** ring buffers 0xb4280 (= Android), exception rings 0x1e280. HS1 at 184 ms; full 64-byte query: f0 = 02, f1..f40 = 03, f41 = 01, f42..f48 = 03, f49..f63 = 00 → **0 differences** from Android's answer (1 must-support). Answer sent (BUSY 0x8000, cleared by the MD). **2 ms later, q1 (RCHNUM 0x2): RPC request, channel 32 (CCCI_RPC_RX), 216 bytes, op 0x4014 = IPC_RPC_AMMS_DRDI_CONTROL**, 1 param of 0xbc bytes: cmd 1 (init), seq 1, version 3, 9 sets {start, size}: (0, 0xc060), (0xc840, 0x6660), (0x13680, 0x20), (0x13e80, 0x11a0), (0x15800, 0x3880), (0x19860, …). Then silence for 4.8 s (waiting for the answer); no exception, MD runtime data area still zero, MDCCCI_DBG starts "CCCIEDBG" (0x49434343 0x47424445, 0x70000007). AMMS_DRDI_CONTROL is a userspace RPC on Android (ccci_rpcd): copy RF parameter sets from md1img's md1drdi section into MD_DRDI smem (0x8e110000, 64 KiB).
- **References found (public):** karagos01/plinius-mainline (mainline Linux on MT6878 with working data/SMS; ccci-server.py: RPC incl. AMMS DRDI init/copy protocol, GPIO/EINT/DTSI/LHIF; ccci_fs.py FS server; mk-modem-nvram.py) and MT6895-Mainline/mtk-ccci-userspace (GPLv2, same SoC; FS/RPC service; their pearl board still asserts before READY in ccismcore_ccci.c:2004). Protocol facts only; our code is written from Android's GPL kernel source.
- **xnu 0340 (kwt, run 49161795164): `md 5`** = md 4 + RPC answers in the kernel: DRDI (md1img_a read through new read-only `sweet_ufs_part_pread()`, MTK image headers 0x58881688/size/name, 16-aligned; init {status, seq, version 3}; copy sets {src, dst, len} into MD_DRDI, more-flag 0 when last), GET_GPIO_NUM (DT gpio_usage_mapping MD view: SIM1_HOT_PLUG 42, SIM2_HOT_PLUG 43, SIM2_SCLK 44, SIM2_SRST 45, SIM2_SIO 46, SIM1_SIO 47, SIM1_SRST 48, SIM1_SCLK 49, FDD band detect 1 = 10; reply {num, num}, -5 unknown), GET_EINT_ATTR (SIM1 {0, 10 ms, 0, 0, 0, 0, src 1}, SIM2 {1, 10, 0, 0, 0, 0, 2}; {0, val} or {-11/-12, same}), DTSI_QUERY ({0, 68 × 0x0f}), LHIF_MAPPING ({0, 0}), TRNG. Replies on q1 tx (CCCI_RPC_TX 33, seq per channel, assert bit until HS2). FS (ch 14) logged only. 10 s listen. Plan after this: kernel packet device + userland FS daemon serving NVRAM files copied from Android (phone only).
- **0340 result (23:04, kernel cell5, md5.txt local only): the modem's whole RPC setup phase passes.** md1img_a images: md1rom (0x230be00 at 0x200), cert1md, cert2, **md1drdi at 0x230d0c0, 0x842c0 bytes**. DRDI: init (9 sets) then 11 copies: sets streamed in 64 KiB chunks to DRDI +0 (set 6: 0x19860+0x10000, 0x29860+0xa80; set 7: 0x625e0 ×2 + 0x825e0 0xd00; set 8: 0x2aac0, 0x3aac0, 0x4aac0, 0x5aac0 0x7340; set 5: 0 0xc060), the last one (more-flag 1) sets 0-4 at DRDI +0/+0x20/+0x40/+0x11e0/+0x4a60; every reply 2 ms. Then GET_GPIO_NUM ×8 (SIM1/2 HOT_PLUG, SIO, SCLK, SRST = 42-49), GET_EINT_ATTR for SIM1/SIM2 (attrs 6, 0, 5 = src pin, number, dedicated) and SIM3, SIM4, MD1_PMIC1_EINT, MD1_PMIC2_EINT (not in this phone's DT: -11, as Android). **300 ms after the release: first file request**, q4, channel 14 (CCCI_FS_RX), op 0x1001 (Open) "Z:\nv_boot_trace" flags 0x10400 (FS_CREATE). No exception. Seq numbers on q1 0..37 in order.
- **xnu 0341 (kwt dc26306, xnu run 49165403121) + sweetfsd (run 49165404267): cellular step 2b part 2b.** `md 6` = md 5 in a kernel thread until `md 9` (1 ms polling), file requests through **/dev/sweetccci** (minor 3, root 0600, one opener; read = one q4 packet or EAGAIN after 1 s; write = one reply, kernel sets length/channel 15/seq/assert, q4 tx + CCIF kick; one mutex for all CCIF tx). Also GET_GPIO_ADC v1/v2 (GPIO DIN at 0x10005200 + 0x10 per 32 pins), RPC 0x4016 {0,0}, HS2 logged, exceptions logged + exception memory dumped + H2D_EXCEPTION_ACK. **sweetfsd** (tools/sweetfsd, C): the 38 FS ops of ccci_fsd (Open/Seek/Read/Write/Close/CloseAll/CreateDir/RemoveDir/GetFileSize/GetFolderSize/Rename/Move/Count/GetDiskInfo/Delete/GetAttributes/OpenHint/FindFirst/Next/Close/LockFAT/UK/Shutdown/XDelete/GetDrive/GetClusterSize/OTP*/Restore/CMPT_Read/Write/Read_EX/GetFileDetail/BinRegionAccess), drives Z X Y W V U T S R Q under /var/mobile/modem/nv, request/reply fragments of 0xd80 by slot, logs ops (never content); `--untar TAR ROOT` (ustar, GNU long names, pax path; refuses ".."). Differential test against Plinius' ccci_fs.py on Linux (SOCK_SEQPACKET as the device): 53 requests, identical replies, identical trees. Data: notes/tools/android/modem-nvram-copy.sh (Android root; copies nvdata/md, protect_f/md, protect_s/md, nvdata/md_cmn, /data/vendor/mdlpm, /vendor/etc/mdota, nvcfg, /vendor/etc/md, /data/vendor_de/md into one tar; prints names/counts/sizes only). The tar (IMEI, calibration) stays on the PC and the phone.
- **Ready for the test (user tests 2026-12-14):** kernel = xnu run 49165403121 (image name cell6); sweetfsd = run 49167324619 (sha256 bea67bbd…, adds `-d` detach + SIGHUP ignored; the first build 49165404267 lacked it). Order: Android round trip with modem-nvram-copy.sh → modem-nv.tar on the PC; flash cell6; install sweetfsd to /var/mobile/modem/; `sweetfsd --untar /var/mobile/modem/modem-nv.tar /var/mobile/modem/nv` (the tar stays on the phone as the untouched copy); start `sweetfsd -d /var/mobile/modem/nv </dev/null >/var/mobile/modem/fsd.log 2>&1`; then `echo md 6 > /dev/sweetctl`, wait ~20 s, collect md6.txt (SWEET MD lines) and fsd.log. Expect: the FS requests of Android's 6.81–7.64 s phase, then HS2 (first control message) = modem READY. Stop: `md 9` / reboot, kill sweetfsd by pid.
- **0341 result (2026-12-14 08:09, cell6 + sweetfsd; fsd.log/md6.txt local only): the file service works.** sweetfsd pid via -d, drives Z X Y V U S R present (W T Q missing). HS1 201 ms, RPC phase as 0340 (DRDI 12, GPIO 8, EINT 18). File requests from 308 ms: Open Z:\nv_boot_trace (create) → 1; X:\nv_config → -9; X:\nv_mini_dump (create); Z:\FATE…log → -9; Open Z:\NVRAM (dir, flags 0x900); CMPT_Read X:\MTBT_000 + Move 0x10001 + CMPT_Write; CMPT_Read Z:\BITMAP (1932); Z:\NVRAM\NVD_IMEI\NV0S_000 / NV01_000; X:\MT00A001, MC00_007, MC01_006, MC05_005, MC09_000, MC10_000, MC06_009 each read + Move (backup) + BITMAP write; Z:\NVRAM\NVD_DATA\MC04_010 (16384+16384+11040); CreateDir S:\mdota → -18 (EEXIST, as stock); GetAttributes S:\mdota\MTK_RAWOTA_DEFAULT.mcfrawota, T:\custom\…, T:\mtk_default\… → -9. All within 100 ms. Kernel: 3 × "q4: CCIF channel busy, packet left in the ring" (as Android's md_ccif_send; the modem still took them). **Then RPC 0x4010 (SAR_TABLE_IDX_QUERY, param 0) at 409 ms, unanswered → the modem waited.** Boot status 0x5443000c / 0x53320000 at 1 s. No exception.
- **xnu 0342 (run 49225115784):** RPC 0x4010 → {0, 0xffff} (vendor ccci_rpcd's no-match, per MT6895-Mainline/mtk-ccci-userspace qqc_rpc_sar.py), 0x400f property → {strlen, value+NUL} ("" for unset; names logged; table md_props to fill from Android getprop), 0x4013 card type → echo (Android), 0x4006 GPIO value → DIN, every other op → FS_NO_OP (-1) (ccci_rpc_work_helper default). Test as cell7 (restart sweetfsd after the reboot).
- **0342 result (2026-12-14 08:26, cell7; logs local only):** SAR {0, 0xffff} accepted at 410 ms; then **~200 FS ops** (fsd.log): MCF OTA lookups (MTK_RAWOTA_DEFAULT, HW_CONFIG_SAR_Type65535_Set0_{GSM,WCDMA,LTE,C2K,NR_FR1,NR_FR2,MMRF}.mcfrawota, MTK_OTA.mcfota, MTK_OPOTA_SBPID_0 / GENERAL.mcfopota in S:\mdota, T:\custom, T:\mtk_default: all -9, as Android has none), NVD_DATA SP80A636/SP84A000/SP82A001/SP81A133, LTEB/ER1B/LTEA/LTEG/LTEH/LTEK/LTEM/LTEN, EC76, AS01, IM83/IM90/IM92/IM03, UM04/UM12, NR02/NR01/NR04/NR06/NR08 read + rewritten (multi-chunk CMPT_Write with the handle carried, {8, handle, written} replies), twice; DTSI query md_product_name_model_id at 443 ms. Last file op ~706 ms. **At 3774 ms: exception channel 16 → "[EX Early Stage] Assert fail: ccci_shm_bm.c 603 0x0 0x0 0"** (mcu/service/hif/ncccisrv/ccci_shm_bm/src/ccci_shm_bm.c; MDSS_DBG text [AFOUND_BEGIN] … ExceptionSource MCU, category 0); then channels 17, 18 (INIT_DONE, CLEARQ_DONE) at 3776 ms, 19 at 13775 ms. Cause (MT6895-Mainline mdinit.py "v451"): stock ccci_mdinit's ccci_ccb_init_users() writes 20 × 64-byte CCB control headers into SMEM_USER_RAW_CCB_CTRL before the start; cccisrv_task_init asserts in ccci_shm_bm when dl_page_size (+0x14) is 0.
- **xnu 0343 (run 49227396326):** md_ccb_init(): zero nc 0x28000 (4 KiB), per ccb_configs[] entry i at +0x40·i: +0x14 dl_page, +0x18 dl_buff, +0x1c 0xEEFF0011, +0x34 ul_page, +0x38 ul_buff, +0x3c 0xEEFF0011 (table from port_smem.c: 18 DHL entries, MD monitor {512, 1024, 16384, 16384}, META {66560, 66560, 532480, 532480}; totals 458752 / 32768 / 1064960 = Android's log). Test as cell8.
- **0343 result (2026-12-14 08:52, cell8; logs local only): THE MODEM IS READY UNDER iOS.** CCB headers written; no ccci_shm_bm assert. RPC phase as before, SAR 411 ms, DTSI 444 ms; RPC 0x4015 (not in Android's handler table → FS_NO_OP, accepted) at 867 ms. **HS2 at 936 ms** (q0, ch 0, data ffffffff 00000000, reserved 0 ≠ MD_INIT_CHK_ID = Android's CCCI_EVENT_HS2 → READY). Then: q6 ch 57 (IMSA_DL) {7}, ch 59 (IMSDC_DL) {3, 0, 0}; q1 ch 200 (MD_DIRC_RX) {1, 0x11, 4, 0x100}; q0 ch 2 (SYSTEM_RX) msg 0x110 = MD_SW_MD1_TX_POWER_REQ at 2381 ms; **q5 ch 10 (UART2_RX = ttyC0, DATA_AT_CMD_Q) "\r\n+EIND: 128\r\n" at 2392 ms** (AT interface up); q0 ch 4 (PCM_RX) speech message at 2399 ms. FS: ~2000 requests in ~2.4 s (fsd.log 1492 lines: CALIBRAT ML*/NL05, NVD_DATA CK1x/IM79/EL8T/LD35 …), only errors CreateDir S:\mdota -18, GetDrive 0x8/2/0xc -2, 42 × -9 (absent files, as Android). Kernel "q4: CCIF channel busy" many times (harmless, as Android). No exception in 20 s.
- **xnu 0344 (run 49231005788) + sweetat (tools run 49231006869: sweetfsd 8072aa39…, sweetat b7b1d4bc…):** /dev/sweetat (minor 4): ch 10 (CCCI_UART2_RX, ttyC0) payload → 16 KiB FIFO (not logged), read = FIFO bytes (1 s wait, EAGAIN); write = one packet ≤ CCCI_MTU 3456 on ch 12 (UART2_TX), q5, header {0, len+16, ch|seq<<16, 0}; needs md 6 + HS2. `sweetat 'AT…'` prints the kept output (<<), sends the command + CR, prints lines up to OK/ERROR/+CME/+CMS/NO CARRIER (10 s, -t N); `sweetat -m [s]` listens. Test as cell9; don't query IMEI (AT+CGSN / +EGMR) into logs.
- **0344 result (2026-12-14 21:08, cell9): AT commands work under iOS.** `sweetat`: kept "+EIND: 128"; `AT` → OK; `AT+CGMR` → "+CGMR: MOLY.NR16.R1.MP1MP2.MP.V157.4, 2025/01/03 14:48"; `AT+CFUN?` → 0 (radio off); `AT+CREG?` → 0,0; `AT+CSQ` → 99,99. Echo is on (the command comes back first). Next: AT+CFUN=1 and a network scan (no SIM: limited service at most). Keep operator names / cell IDs from scans out of the notes (location).
- **Radio on (2026-12-14 21:10, still 0344, no SIM):** `AT+CFUN=1` → OK with "+ESIMS: 1,29" then "+ESIMS: 0,1" (MediaTek SIM status, last one = no SIM). After 20 s: `+CREG: 0,0` (not registered, expected without a SIM), `+CSQ: 11,99` (about -91 dBm: the receiver hears a cell, so the RF path, antennas and calibration data work), `+COPS: 0` (automatic, no operator). 0 exceptions (md7.bin, 598905 bytes). `AT+COPS=?` → plain ERROR (verbose errors off). Next: `AT+CMEE=2` to see the reason, `AT+CESQ` for the per-technology signal.
- **Scan / per-technology signal (21:11, no SIM):** `AT+CMEE=2` OK. `AT+COPS=?` → "+CME ERROR: operation not allowed" within 1 s (the modem refuses a manual scan without a SIM; not our bug). `AT+CESQ` → 99,99,29,38,255,255,87,126,47: 2G not reported, 3G RSCP 29 (about -92 dBm, matches CSQ 11) and Ec/No 38 (about -5 dB, good), LTE 255 (not measured); the 5G fields (SS-RSRP index 126 = top of range) look like filler rather than a real 5G measurement. `+CEREG: 0,0`, `+C5GREG: 0,0`. **Conclusion: the receive path works under iOS; the modem hears a 3G cell.** Without a SIM nothing more can be tested on the network side (don't test emergency calls). Open: modem requests after radio-on (md7.bin not yet looked at), TX power request, autostart.
- **md7.bin (the radio-on run, 2026-12-14; full log, stays local) looked at:** 0 exceptions. After `AT+CFUN=1` (83.6 s into md 6): one packet on **ch 38 = CCCI_IPC_UART_RX** (Android's ttyC2; the C2K table calls its twin "for agps"), 8 bytes `0000000d 000004b0`, not needed; then the modem asked the SIM1 hot-plug EINT attributes again (RPC 0x4005 ×6, all answered as at boot). The only **system message** of the whole run is still **MD_SW_MD1_TX_POWER_REQ (0x110)** at 2.4 s. Android (port_sysmsg.c → ccci_swtp.c swtp_md_tx_power_req_hdlr) answers it with ID_UPDATE_TX_POWER = system message **MD_SW_MD1_TX_POWER (0x10e), reserved = tx_power_mode**; this phone's Android log has "swtp_init_delayed_work end: ret = -4" (no swtp-eint pins), so the mode is the default **SWTP_NO_TX_POWER (1)**. Android's CCIF hif sets the **assert bit on every packet** except RPC/FS after HS2 (ccci_md_inc_tx_seq_num); our AT writes had none.
- **xnu 0345 (kwt 26be64e, run 49371646289) + sweetfsd -l/-m (run 49371648876):** md 6 answers 0x110 with {0xffffffff, 0x10e, ch 3 | seq | assert, reserved 1} on q0 (proxy_send_msg_to_md layout); other system messages logged "not answered"; system channel never quiet. AT packets get the assert bit. **Idle polling:** 1 ms while busy, 20 ms after 2 s without traffic (RCHNUM bits, pending rings, or a write; /dev/sweetat and /dev/sweetccci writes wake the thread); the first 3 switches are logged. sweetfsd: `-l LOG` (previous run → LOG.1), `-m FILE` (after opening /dev/sweetccci, "md 6" to /dev/sweetctl if FILE exists; EBUSY = already started), bad options → usage. Difftest unchanged (0 fails, identical tree). tools/launchd-add-sweetmodem.py: boot job com.sweet.modem = `/private/var/mobile/modem/sweetfsd -l …/fsd.log -m …/autostart …/nv`, RunAtLoad, KeepAlive, ThrottleInterval 60 (as the GPS job). Needs the phone's current launchd.plist (expected sha256 b7419fe1…, the GPS one).
- **0345 result (2026-12-14 21:59, cell10; md10.bin local only): all three changes work.** "+EIND: 128", `AT` → OK and `AT+CFUN?` → 0 **with the assert bit on AT packets** (no complaint, no exception). **2886 ms: MD_SW_MD1_TX_POWER_REQ answered, "system message 0x10e (value 1) to the modem: sent, seq 0"**. Idle polling: "no modem traffic for 2000 ms: polling every 20 ms" at 4930 ms, and again at 17917 ms after the AT commands had woken it. No "exception channel" line.
- **Modem boot job prepared (22:00):** the phone's launchd.plist = b7419fe1… (the GPS one, as expected; local only). `tools/launchd-add-sweetmodem.py` → **launchd-modem.plist, sha256 81ef8132…, 791619 bytes, 524 LaunchDaemons (was 523), only com.sweet.modem added** (local only, sent to the user; Apple-derived). **notes/scripts/modem-launchd.sh check|install|undo** (like gpsd-launchd.sh): checks both hashes, that /var/mobile/modem/sweetfsd is the new build (string "modem autostart") and nv/ exists; backup /var/mobile/modem/launchd.plist.gps; undo restores the GPS-only file. Tested on copies (old binary refused, install, already-installed, undo, undo again). Switch: /var/mobile/modem/autostart (touch = on, rm = off). The radio stays off at boot.
- **CI:** the sweetfsd -l/-m build did not get a GitHub macOS machine for 40+ min (macos-15-intel "not acquired … after multiple attempts", macos-15 / macos-26 / macos-latest queued; macos-14 "not supported" any more). sweetfsd.yml now has a `runner` input (default macos-15-intel).
- **All sweetfsd builds failed at 22:15** ("The job was not acquired by Runner of type hosted even after multiple attempts" on macos-15-intel, macos-15, macos-26/latest; GitHub's note: macOS arm64 capacity constraints). **The boot job no longer needs the new build:** it runs **notes/scripts/modem-boot.sh** (sha256 10b02577…) with the ssh bundle's dash (`/private/var/mobile/Library/sweetssh/bin/sh`; iOS has no /bin/sh; PATH set to sweetssh/bin for toybox mv/sleep/date): rotates fsd.log → fsd.log.1, `exec >fsd.log 2>&1`, if `autostart` exists a background subshell does `sleep 3; echo md 6 > /dev/sweetctl` and logs the result, then `exec ./sweetfsd /var/mobile/modem/nv` (any build). New **launchd-modem.plist b097bd39…** (791549 bytes, only com.sweet.modem added, ProgramArguments [dash, modem-boot.sh]); modem-launchd.sh checks it, modem-boot.sh's hash and the four sweetssh tools. Both tested on copies here (wrapper: log rotation, md 6 written after 3 s, "off" message without the switch). The sweetfsd -l/-m code stays (unused by the job).
- **Modem boot job installed (2026-12-14 22:20, cell10 = 0345): the modem now starts at every boot.** modem-launchd.sh install (launchd.plist b097bd39…, backup /var/mobile/modem/launchd.plist.gps), reboot. After boot: launchd started `./sweetfsd /var/mobile/modem/nv` as **pid 57** (parent 1; sweetgps serve pid 58), fsd.log "sweetfsd: root … device /dev/sweetccci" at 22:20:58, **"modem autostart: md 6 started the modem service" at 22:21:01**; `sweetat AT` → kept "+EIND: 128", OK. The radio stays off (CFUN 0) at boot. Switch: /var/mobile/modem/autostart. Undo: modem-launchd.sh undo + reboot.
- **Cellular status (end of 2026-12-14):** the MD1 modem boots under iOS at every boot from md1img_a + the NVRAM copied from Android, file service and RPCs answered, READY, AT port works, radio on → a 3G cell heard (no SIM). Open: a SIM for registration/SMS/data (DPMAIF for data), iOS integration (CommCenter / signal bars), property values for RPC 0x400f, battery-info system message if the modem ever asks.

## Back to stock, then Nura (2026-12-26, user's choice)

- **User:** wipe iOS, back to stock Android, then port Nura (mainline Linux, formerly postmarketOS) as a daily driver. Base: MT6895-Mainline/linux (branches 7.3-mt6895-xiaomi-xaga etc., last commit 2026-12-16; mt6895.dtsi covers disp/DSI, UFS, mtu3, Mali CSF + gpueb, AFE + MT6368 sound, MT6363/MT6368/MT6375 PMICs, camera blocks). The phone's own FDT says model "MT6896", compatible "mediatek,MT6895" (Dimensity 8200 = MT6895 platform). Reference port: karagos01/plinius-mainline (Volla Plinius, MT6878): pmOS/Phosh with calls, SMS, data, Wi-Fi (mt76/mt7921 over connsys), BT, panthor GPU, UCM audio, sensors, Waydroid, ~20 mA idle; boot = stock LK → U-Boot in boot_a → Linux, rootfs on microSD. WP210's LK refuses `fastboot boot` (2026-11-19), so every test needs a flash.
- **What iOS changed (to undo):** boot_a = wp210-loader + XNU; userdata (GPT entry 70, LUN 2 /dev/block/sdc, 4 KiB sectors) shrunk 3553280-124956663 → 3553280-119713535 (only that entry's last LBA + CRCs, primary LBA 1-4 and backup LBA 124960760-124960767); the iOS HFS volume sits raw at 119713536 (+ sweetlog area). Nothing else (LK, preloader, vbmeta, nvdata untouched; boot_b is Android, Magisk-rooted).
- **Undo plan:** (1) on Android, read-only `notes/scripts/gpt-dump.sh` (LBA 0-7 and the last 8 LBAs → /data/local/tmp/gpt-{primary,backup}.bin); (2) `notes/scripts/gpt-restore-userdata.py` here: entry 70 last LBA back to 124956663, entry-array + header CRCs of both copies, everything else checked unchanged (synthetic test: changes primary LBA 1 and 4, backup header + one entry block); (3) a check/install write script with the exact hashes; (4) factory reset (formats userdata at full size; wipes Android data and the iOS volume); (5) a stock boot image to boot_a, slot b stays active. Bootloader stays unlocked (needed for Nura). Unroot only if the user wants it.
- **GPT check (2026-12-26 16:00):** the user still has the 2026-11-12 copies (wp210-shim): gpt_main.bin 6bbe90ea… / gpt_main_new.bin e934ebd6… (LBA 1-4, 71 entries × 128 B at LBA 2-4) and gpt_tail.bin c18f676b… / gpt_tail_new.bin be3a63c4… (LBA 124960760-767: entries 760-762, header 767). Today's dump: **LBA 1-4 = gpt_main_new exactly**. gpt-restore-userdata.py on today's primary + gpt_tail_new gives **byte-for-byte gpt_main.bin and gpt_tail.bin** (changed blocks primary 1 and 4, backup 124960762 and 124960767). gpt-dump.sh's "last 8 blocks" were all zero because **Android's sh does 32-bit arithmetic**: `$((511839305728 / 4096))` gave 180224, so it read LBA 180216-180223. sdc really is 999686144 × 512 B = 124960768 blocks (the backup header is the last LBA, as the GPT says). Both scripts now use `blockdev --getsz` (512-byte sectors, fits 32 bits). **notes/scripts/gpt-write-stock.sh check|install**: checks size, both files = originals, LBA 1-4 = MAIN_OLD and LBA 124960760-767 = TAIL_OLD (busybox dd iflag=direct), then writes backup first, reads it back, then primary, reads back. Tested on a sparse fake disk. Then: stock boot.img (74d48f32…, the user's wp210-shim\boot.img) to boot_a over fastboot, Android, factory reset in Settings.
- **2026-12-26 16:07-16:08:** user: stock boot.img flashed to boot_a, boot_b keeps Magisk root (kept on purpose), **factory reset done**. Not yet known whether gpt-write-stock.sh install ran before the reset: check with `adb shell df -h /data` (restored userdata ≈ 463 GiB / 497 GB; iOS-era size ≈ 443 GiB / 476 GB). If small: reinstall the Magisk app, run gpt-write-stock.sh check/install, factory reset again.
- **MT6895-Mainline boot method (xaga/rubens, 7.3 branch):** a normal Android boot image from stock LK; setup_arch swaps LK's runtime FDT for a board DTB linked into the kernel (`_binary_arch_arm64_boot_dts_mediatek_mt6895_xiaomi_xaga_dtb_*`), copying /chosen/atag,devinfo (efuse shadow) from LK's FDT first; bootargs from the embedded DTB (LK ignores boot.img cmdlines there). Config fragments arch/arm64/configs/xaga.config / rubens.config. Bring-up hacks in setup.c (boot-stage markers, GPU MFG power-on).
- **Back to stock: DONE (2026-12-26 16:10).** `df -h /data` = 463G (GPT restored before the reset). boot_a = stock boot.img 74d48f32…, slot b active, boot_b Magisk-rooted (kept), bootloader unlocked. iOS is gone from the phone (code, notes and backups stay).
- **Nura groundwork (local only: /home/claude/nura/wp210-lk.dts = LK's runtime FDT as text; it holds atag,devinfo/masp efuse data, keep it off GitHub):** stock boot.img header v4 (kernel 19656625 B, ramdisk 1380093 B, os_version 0x18000196, empty cmdline; LK appends vendor_boot's ramdisk + DTB). LK chosen: initrd at 0x66f00000, framebuffer `atag,videolfb` base 0xfe1af000, vram 0x1e50000, LCM name **nt37705_fhdp_hx_dsi_cmd_dphy_lcm_drv** (Novatek NT37705 AMOLED, DSI command mode: a plain simple-framebuffer will not refresh; needs a frame trigger like the iOS panel kick). Touch **goodix,brl-d** (Goodix Berlin-D; mainline has goodix_berlin). Memory 0x40000000 + 12 GB; ~46 LK mblock reserved regions (TEE 0x70000000 80 MB, BL31 0x48200000, modem smem 0x88000000/0x8e000000, md_mem_usage, SCP, SSPM, MCUPM, GPUEB, consys, wifi DMA pool 0xbb000000 …) to copy into the board DTS.
- **Nura repo: saar1991/wp210-nura (public, created 2026-12-26).** First commit 189847b (stage 1): MT6895-Mainline/linux b4570b9 + patch 0001 (CONFIG_OUKITEL_WP210: embedded mt6896-oukitel-wp210.dtb replaces LK's FDT; LK ramoops window kept in Android's layout; xaga hwid/model fixups skipped), board DTS (46 LK fixed reserved regions, simplefb at LK's scanned buffer 0xfebc7000 1080x2412 stride 4320, panel kick, NCM device-mode USB with the iOS gadget's IDs → 192.168.7.2, watchdog; xaga devices of mt6895.dtsi disabled), wp210-panel-kick.c (MMSYS CG_CLR, OVL L1 retarget if needed, mutex EN + DSI_START every 50 ms, DSI INTSTA bit 31 busy wait), allnoconfig + wp210.config, Alpine initramfs (busybox + dropbear, root/alpine), mkboot.py (v4, os_version 0x18000196, signature 0 like the iOS images). Build workflow on ubuntu-24.04. No microSD card: root filesystem storage decision still open (shrink userdata again while Android is empty, or a card).
- **Nura stage-1 image built (wp210-nura f774d22, run 51964675863):** nura-boot.img 4407296 B sha256 331ae032…, Image.gz 3010982 B (allnoconfig + wp210.config, 0 lines not taken, no warnings), initramfs 1385536 B. Fixes on the way: MISC_FILESYSTEMS for pstore; xaga's mt6375@34 node deleted (its Type-C endpoint needs xaga's mtu3_hs_role_sw label); all RD_* decompressors (LK's initrd = vendor_boot ramdisk ~26 MB first, then ours; chosen initrd 0x66f00000-0x68954c33); no vusb33-supply (no regulator framework; a driverless supplier would hold ssusb back). Test: fastboot flash boot_a, set_active a; back: set_active b. LK's A/B retry count falls back to slot b after failed boots (panic=15 reboots).

## 2026-12-26 Nura stage 1, first test: reset loop
- First image (331ae032…) on boot_a: LK loaded it (Nura-sized ramdisk allocation), then a software RGU reset (STA 0x40000000, not a HW timeout) each time; after 7 tries LK's A/B retry ran out and it booted slot b by itself. No pstore console was left.
- Android's ramoops layout (root): record 4 KiB, console 0x40000, ftrace 4 KiB, pmsg 0x10000, ECC off, at 0x48090000/0xe0000: the same as the mainline defaults, so pstore needs no extra parameters.
- Found in the base kernel: xaga_i2c_power_on (postcore) rewrote GPIO 8/9/29-34/109-112/131/132/135 modes/pulls and i2c/spi clock muxes; skipped on the WP210 now, as is the mini-rdump marker clear.
- Second image (wp210-nura run 51968787062, nura-boot.img 2162739e…): startup system built into the kernel as /nura-init; printk mirrored into log_store (0x7ffbf000, LK copies it to expdb); panics stay on screen 60 s (panel-kick drives frames from panic_blink and stops TOPRGU).
- Root on slot b is back (Magisk app 31.1 reinstalled; boot_b untouched).

## 2026-12-26 Nura stage 1: kernel and init run; log via expdb works
- Third image (on-screen progress): green 30 / white 0254: all initcalls ran, init started; screen kept LK's frame.
- Fourth image (init status on the panel, warm restart at 150 s): status 0101 (no /dev/fb0, UDC there, "not attached", dropbear up). The XAGR printk ring came back through expdb (LK copies log_store at the next boot): full kernel log.
  - simplefb: "cannot reserve video memory at [mem 0xfebc7000-0xfebc6fff]", -ENOMEM; panel-kick -ENOMEM: mt6895.dtsi's root has #size-cells 1, our root-level reg entries used 2.
  - mtu3 peripheral probe OK, pullup D+, host saw nothing: peripheral-only mtu3 never calls phy_set_mode(DEVICE) (IDDIG not forced).
  - "Initramfs unpacking failed: Decoding failed" for LK's appended ramdisks (harmless: our init is built in); "unable to open an initial console" (no /dev/console in the archive); early_ioremap leak WARN from the XAGR writer (harmless).
  - mtk-wdt: enabled, timeout 31 s, pinged by the kernel. pstore did not survive (the forced power-off to reach fastboot is a full PMIC reset); expdb did.
- Fifth image (run 51974458215, nura-boot.img 56a6166e…): reg cells fixed, phy_set_mode(DEVICE) in mtu3 probe for peripheral mode, /dev/console.

## 2026-12-26 Nura stage 1 done: SSH over USB works
- Sixth image (PHY wake-up): tphy u2 port before power-on DTM0 0x2000000 DTM1 0 ACR6 0x4b2 (REV6 0); after: DTM1 0x24, ACR6 0x401004b2; device mode DTM1 0x226. Still no link: mtu3 MISC_CTRL 0x80000000 (mtu3_regs_init clears VBUS_FRC_EN/VBUS_ON; only the OTG role-switch path forces them). OTG_STS 0x16401640.
- Seventh image (run 51978342137, nura-boot.img a9127bbd…): VBUS forced for peripheral-only + mediatek,force-vbus: MISC_CTRL 0x80000003, OTG_STS 0x16c016c0 (as under iOS), link opstate 0x12; ping and SSH to 192.168.7.2 work (Windows reuses the iOS-era adapter, no connect sound). Clean dmesg apart from the known harmless lines (LK ramdisk "Decoding failed", XAGR early_ioremap leak WARN, /sys/firmware/fdt CRC).
- Dropbear makes a new host key each boot: ssh -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL.
- **Stage 2b (2026-12-26):** wp210-nura run 51987630527 (nura-boot.img 21e85673…, 34.8 MB: Image.gz 19.3 MB with the 13 MB Alpine rootfs tarball in the built-in initramfs, ramdisk 15.5 MB) **boot-looped with a black screen**: expdb shows no kernel ring, `[RGU] rst from: lk`, wdt_status 0x6, ATF wdt_isr at ~16.6 s each try, so LK hung loading/decompressing it and the watchdog reset; after the A/B retries it booted slot b. Fix (run 51989426489, nura-boot.img 1e5c4efe…, 8.2 MB: kernel 6.0 MB, ramdisk 2.2 MB): the rootfs tarball stays out of the boot image, the PC sends it over SSH (`ssh … "nura-setup receive" < nura-rootfs.tar.gz`, checked against the sha256 baked into the image); mkboot.py stops at a 12 MiB kernel / 8 MiB ramdisk. Then `nura-setup check` / `install` (ext4 label nura in /dev/mapper/nura), init switch_roots into it (rescue flag /etc/nura-boot-attempt).
- **Root cause of the slot-a loop (2026-12-26 20:55):** not the image size itself. The stock boot.img (sha256 74d48f32…, 64 MiB) has an AVB footer whose vbmeta blob ("AVB0") lives at 0x1412000 inside boot_a; fastboot writes only our image's bytes, so the blob left by the 16:07 stock flash survived under all ≤ 8 MB images. The 34.8 MB image overwrote it; afterwards LK on slot a (lk_a sha256 7c92bdc1…, differs from lk_b 04f4694f…) panicked for every image, ced889 included: ATF watchdog snapshot pc 0xffff000050f19dac = `b .` after "HALT: spinning forever" in platform_halt (lk.bin offset 0x19c80, LK linked at 0xffff000050f00000), reached only via _panic (0x622e8); LK's DRAM log is full (cut mid-line in display register dumps) so the panic text is lost. Fix: flash stock boot.img to boot_a, then our image. mkboot.py now refuses images ≥ 16 MiB / reaching 0x1412000. lk_a.img kept locally only (/home/claude/lk, vendor firmware).
- **Stage 2 done (2026-12-26 21:09):** after re-flashing stock boot.img then nura-boot.img (run 51989426489, 1e5c4efe…) slot a boots again (root cause confirmed). `nura-setup receive` (13399404 B, sha256 001655b2…), `check` (sdc 731217920-999653312, empty), `install`: ext4 label nura, 125.4G, 57 MB used, e2fsck clean. Next boot: init e2fsck -p, mount, switch_root at 3.4 s; OpenRC 0.64.3 / Alpine 3.25 default runlevel at 11.9 s, sshd up (persistent host keys), tty1 login. Warnings: hwclock (no RTC driver; now swclock), /proc/sys/kernel/hotplug missing (CONFIG_UEVENT_HELPER off; mdev), modprobe /lib/modules (now created). Next: stage 2c touch, keys, battery.

## 2026-12-26: Nura stage 2c — touch, buttons, battery voltage (wp210-nura 2446069)

- Touch (Goodix GT9916, SPI2) works; power + volume up via mtk-spmi-keys (MT6363).
- Volume down = GPIO107, orange key = GPIO108 (KPCOL0/1 pins, found with nura-keytest: low while
  held; GPIO199 = RTC32K_CK and a few others toggle on their own). LK leaves them in GPIO mode, the
  keypad block got 0 interrupts → gpio-keys, kp disabled. First gpio-keys try failed -22: these are
  R1/R0 pull pins, a bare `bias-pull-up` is invalid → keep LK's pull-up. Run 52004018919
  (331b8bfe…): Volume Down 6 and Orange key 4 interrupts for 3 + 2 presses.
- MT6375 on i2c5 (DEV_INFO 0x72 rev 0x02), ADC only: VBAT 4.39 V full, charger input 5.06 V ↔ 0 when
  unplugged. IBAT reads 0 on battery power (charge current only) → real percentage needs the gauge.
- Next: MT6685 RTC (base tree has an MT6685 MFD core, no RTC driver).
- Clock (wp210-nura run 52007798195, 4984963b…): MT6685 RTC, base 0x580 on SPMI USID 9; the time
  counter starts at +0x12 (sec, min, hour, dom, dow, mth, yea; 2 bytes each, year from 1968), UTC.
  +0x0a..+0x11 read 0, so not the MT6358 offset 0x0a. rtc-mt6685 is read only; RTC_HCTOSYS sets the
  system clock at 3.3 s. swclock then set it back to its saved shutdown time → replaced by osclock
  (rootfs build and on the phone). Confirmed 21:12:41 UTC = PC time. Stage 2c done.

## 2026-12-27: Nura fuel gauge (wp210-nura run 52068724578, e7467575…)

- mt6375-fg (read only, only the FG read latch is written): current and coulomb counter agree
  (-76 → -83 mAh in 112 s ≈ -225 mA mean). Units ×2 (LK: 20 A range, unit multiple 2). Power-on OCV
  register already consumed by LK (not ready). Start estimate 99.4 % at 4356 mV / -306 mA.
- ΔV/ΔI between -430 and -208 mA ≈ 45 mΩ (instant); 120 mΩ in the DT over-compensates the OCV
  estimate → lower it (~60 mΩ).
- FOUND: with USB connected the battery still discharges (-219 mA, charger ADC IBUS ~25 mA): the
  charger is not supplying the system under Nura (no charger driver; LK's settings likely lost or
  input limit low). Next: read the charger state (read only), then minimal charger control.
- 2026-12-27 nura-usbinfo (run 52072400390, c2a0b7ba…; startup system after a forced restart left
  the rescue flag): CHG_TOP1 0xb3 (charging, buck on, no HZ, OTG off), AICR 0x4e = 2000 mA, MIVR
  4500 mV, CV 0x2d = 4350 mV, ICHG 0x28 = 2000 mA, IEOC 150 mA TE off, WDT off, timer on 10 h,
  state EOC, BC1.2 port 0x0e (CDP). So charging works on LK's settings; the -220 mA with USB in was
  VBAT 4.39 V > CV 4.35 V (Android charges higher). Earlier "Nura does not charge" was wrong.
  TCPC 29cf:6375, ROLE_CTRL 0x0a (Rd/Rd, no DRP), CC_STATUS 0x14, POWER_STATUS 0x0c (VBUS present),
  POWER_CTRL 0x68 (VBUS monitor off). OTG_V 0x1c (5050 mV), OTG_C 0x33. ACM + NCM gadget works.
- 2026-12-27 fast charging (wp210-nura run 52149971742, dbda80d2…): battery thermistor via MT6375
  AUXADC BATON/VREF (1838 mV pull-up, 10 k NTC, 24 k pull-up) ≈ 28.6 C. mt6375-fg charge control:
  ICHG 3000 at 10-45 C (0.9 A/4.25 V cool/warm, off <0/>55), CV ≤ 4.35 V, VBUS OVP was 14.5 V
  already (code 3). tcpci_mt6375 managed mode + PD: PD charger → 2000 mA / floor 8500 mV (9 V);
  PC → 1500 mA / 4400 mV. Pitfall: power_supply_get_by_reference matches the supply's PARENT
  device node — power-supplies pointing at a child node deferred tcpc forever, MTU3 role stayed
  none, USB link lost (2 images). Also tcpci_mt6375 passes INPUT_VOLTAGE_LIMIT in mV.
