# M8 completion ledger

This ledger records the observed state on the integrated checkout. `IMPLEMENTED`
describes source only; only `PASS` records a completed verification. Local
fixtures and build evidence remain outside Git.

## Baseline M8.0

| ID | Stream | State | Commit | Files / evidence | Result and limits |
| --- | --- | --- | --- | --- | --- |
| M8.0-01 | Coordinator | PASS | current branch `master`, base `fdcceecb8d7a8ba4b660b45be83f37eda4ddc66d` | `git status`, `git branch`, `git log` | Work now proceeds on local `master` tracking `origin/main`; no M8 topic branch remains. The supplied working tree changes were merged into the checkpoint and preserved. Current uncommitted user work is limited to `kernel/wm/frame.c`, `userland/programs/nova-wm/theme_frame_dc.c`, and `userland/uxtheme/theme_draw.c`; the only files staged by the current QA commit are the gallery and ledger/status docs. |
| M8.0-02 | Coordinator | PASS | same | `build/CMakeCache.txt` | Existing stable `build/`, Unix Makefiles, Debug, `NOVA_WM_SCENE_TEST=ON`, `NOVA_WM_SURFACES_ONLY=ON`. No reconfiguration or clean build performed. |
| M8.0-03 | Coordinator | PASS | same | Host tools and `scripts/build-macos.sh` | macOS 26.3 arm64, CMake 4.4.4, Apple Clang 21.0.0, Python 3.11.3, QEMU 11.1.3. Docker CLI/server available. Existing script and persistent cache used for successful incremental builds; no `--clean`. |
| M8.0-04 | Coordinator | PASS | same | `/Users/lvx/Downloads/aero.msstyles`; `build/m8/evidence/aero11-24H2/aero11-24H2/aero.msstyles` | Both fixtures are present and unchanged. Initial PE32+ x86-64 fixture is 1,491,088 bytes; SHA-256 `7688fe0d80089f04eba381ecd853ab84b00dbd7e5d1d42b7ec724a3ba2332010`. Guest copy hash matches. 24H2 fixture has SHA-256 `41dccfde125e68a229faa9413d6d19b3a0b26a17c472553ed1251cdabd3ea19a`; companion MUI files exist. Windows build/UBR, edition, verified source provenance and signature remain unavailable. Neither fixture was modified. |
| M8.0-05 | Coordinator | PASS | same | `build/m8/evidence/synthetic.msstyles`, `invalid.msstyles` | Local synthetic and malformed fixtures exist; hashes recorded during audit: `2537f05c749dd88fb7ef1f9128496df937617fbf48d1dd273f0b4108e5cc1a26` and `6a66537dba58df8463adba87629707ef515f69b0c1ae4fd889322e685f0922cb`. |
| M8.0-06 | Coordinator | BLOCKED | same | `docs/WM_RING3_MIGRATION_STATUS.md`, especially Definition of Done and final M7 notes | M7 is formally open: lifecycle/window relationships remain in the kernel and ordinary compatibility paths remain outside the Ring 3 contract. Its required replaceable-shell lifecycle and full regression matrix are not demonstrated on this checkout. The M8 architecture spec says to suspend dependent M8 changes until M7 closes. Independent host parser and tooling checks continue; no M7 or M8 gate claim is made. |

## Independent host checks on this HEAD

| ID | Stream | State | Command | Result |
| --- | --- | --- | --- | --- |
| M8-HOST-01 | F | PASS | `NOVA_MSSTYLES_FIXTURE=build/m8/evidence/aero11-24H2/aero11-24H2/aero.msstyles python3 tests/tools/test_msstyles.py` | 4 tests passed. |
| M8-HOST-02 | A | PASS | `python3 tests/tools/test_msstylec.py` | 3 tests passed. |
| M8-HOST-03 | E | PASS | `python3 tests/tools/test_wm_click.py` | 1 test passed. This is a narrow click test, not the M7 lifecycle gate. |
| M8-HOST-04 | Coordinator | PASS | `python3 tools/build_userland.py --check` | ABI generation check: 2275 types match, 0 differ; 140 DLL and 222 program manifests valid. |
| M8-HOST-05 | A | PASS | `make -C tools/msstyleinfo` | Existing target up to date. |
| M8-HOST-06 | Coordinator | PASS | `git diff --check` | No whitespace errors in current worktree changes. |
| M8-HOST-07 | A | PASS | `cc -std=c11 -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra -Werror -I userland/uxtheme userland/uxtheme/msstyles_resource.c userland/uxtheme/theme_model.c userland/programs/msstyleinfo.c -o /tmp/msstyleinfo-m8-sanitized`; run against the original fixture and four generated malformed inputs | Apple Clang ASan+UBSan accepted the original fixture and rejected legacy marker, inheritance cycle, malformed variant map, and truncated PE without sanitizer diagnostics. Fixture SHA-256 remained unchanged. `ASAN_OPTIONS=detect_leaks=1` is unsupported by this macOS sanitizer runtime; leak detection was not verified. |
| M8-HOST-08 | A | PASS | `CC='clang -fsanitize=address,undefined -fno-omit-frame-pointer' NOVA_MSSTYLES_FIXTURE=build/m8/evidence/aero11-24H2/aero11-24H2/aero.msstyles python3 tests/tools/test_msstyles.py` | 4 parser/model tests passed with ASan+UBSan, including the original fixture. |
| M8-HOST-09 | B | PASS | `python3 tests/tools/test_uxtheme_sysprops.py` | Compiled wrapper regression passed for valid, failed, and null-output cases. |
| M8-HOST-10 | F | PASS | x64 and x86 `clang -fsyntax-only` checks of `userland/programs/themetest.c` | New DPI probe compiles for both ABI targets; it has not yet been run in the guest. |
| M8-HOST-11 | Coordinator | PASS | `scripts/build-macos.sh --jobs 8` | Incremental kernel, userland, bootloader and disk image build passed after correcting a missing closing brace in the pre-existing dirty caption-image diagnostic in `theme_draw.c`. One earlier retry exposed that syntax error. Cache report on the successful retry: 236/238 cacheable calls hit (99.16%), 2 misses. No clean/reconfiguration. The current uncommitted frame/renderer edits were preserved and included in that build. |
| M8-GUEST-01 | F/E | PASS | `python3 build/m8/evidence-rerun-master-dpi/run-gallery.py --boot build/nova.img --reboot` | On the original 7688 fixture, QEMU passed x64 and WoW64 rendering, malformed candidate rejection (`0x8007000D`) without replacing Aero, synthetic theme visual change, cross-process Classic switch, caption raster change, and Aero persistence after reboot. DIB probes painted 33/34 samples per ABI; the missing sample is base `LISTVIEW` part 1/state 3. `BUTTON`, `WINDOW` caption and close probes each painted 12/12 target-DPI samples across 96/120/144/192 for both ABIs. This checks `OpenThemeDataForDpi` rendering, not monitor geometry or Windows parity. Evidence and screenshots are local under `build/m8/evidence-rerun-master-dpi/`; boot image SHA-256 `50a6c206926f9b80d1e6aac32e5e2ec511d103fd6cd3159483c3a27629f52e81`. |
| M8-HOST-12 | E/F | PASS | `NOVA_MSSTYLES_STANDARD_FIXTURE=/Users/lvx/Downloads/aero.msstyles NOVA_MSSTYLES_FRAME_QEMU_LOG=build/m8/evidence-rerun-master-dpi/serial.log python3 tests/tools/test_msstyles_standard_frame.py` | Two regressions passed: standard Aero resolves none of Aqua private IDs `0x7f01–0x7f04` at WINDOW caption part 1, active/inactive states; QEMU logs show all four property queries return `0x80070490` (not found) and frame metric apply succeeds via default metrics. This verifies the standard fixture's fallback path, not every third-party theme. |
| M8-HOST-13 | B | PASS | `python3 tests/tools/test_uxtheme_parentbg.py` and `python3 tests/tools/test_uxtheme_sysprops.py` | Compiled wrapper tests pass for parent-background rect clipping, DC state restoration, flag dispatch and window-DC origin, plus the existing global system-property wrappers. Full integrated build is recorded separately. |
| M8-HOST-14 | Coordinator | PASS | `scripts/build-macos.sh --jobs 8` | Incremental kernel, userland, bootloader and disk image build passed with the parent-background and sizing-template updates. 117/118 cacheable compiler calls hit (99.15%); build image SHA-256 `9c5558b1fed64d9b72c62dffc1f9eaf97d53b6e5bcadddffa4c058dc45752acc`. No clean or reconfiguration. |
| M8-GUEST-02 | E/F | PASS | `python3 build/m8/evidence-rerun-master-dpi/run-gallery.py --boot build/nova.img --reboot` | Repeated x64/WoW64 original-theme render, 96/120/144/192 DPI API probes, malformed-candidate fallback, synthetic visual change, cross-process Classic switch, caption raster change, and persisted Aero after reboot. Serial log SHA-256 `d42574b61182c1683da9cd06f4039d906e7deeadd0907588829a857d92018ae2`; reboot screenshot SHA-256 `e19cdfb31beff5511f8ec84bdfbf4c8a7b89a027a5d915ca834b000db40c6b70`. This does not certify Windows parity or WM per-monitor geometry. |

## Functional checkpoints on `master`

| ID | Stream | State | Commit | Result |
| --- | --- | --- | --- | --- |
| M8-A-01 | A | TESTED | `283b41f5` | Empty `STRINGTABLE` values now remain present empty strings instead of being mistaken for missing resources. Regression distinguishes empty entry from absent entry; sanitizer flags can be supplied through `CC`. |
| M8-B-01 | B | TESTED | `59d2cfd8` | `GetThemeSysInt`/`GetThemeSysBool` resolve typed values only from global `globals` SysMetrics, validate output/type and do not read caller-class part/state zero. Focused wrapper test and agent-reported x64/x86 syntax builds passed. |
| M8-F-01 | F | TESTED | `32d94c0f` | `themetest` probes `OpenThemeDataForDpi` and logs BUTTON plus WINDOW caption/close query/render results for 96, 120, 144 and 192 DPI. Syntax checks pass x64/x86; QEMU rendered all 12 samples per ABI. Windows comparison and per-monitor WM geometry remain open. |
| M8-E-01 | E | TESTED | `e6e7f201` | The original standard fixture has no Aqua private frame properties at WINDOW caption state 1/2. QEMU returns not-found for each query and accepts the baseline metrics. Hit-test parity across real Windows remains open. |
| M8-B-02 | B | TESTED | pending | Current worktree | `DrawThemeParentBackground[Ex]` now validates flags/handles, clips to the requested child rectangle, handles client/window DC coordinate origins, dispatches erase/print and static-color messages, and restores DC state. `HTTB_SIZINGTEMPLATE` now uses theme sizing margins and takes precedence over system sizing margins. Compiled wrapper test and integrated build pass; QEMU gallery/reboot regression passes. Windows differential tests remain outstanding. |

No Windows VM/oracle is available in the recorded evidence, so Windows HRESULT
and pixel comparisons remain unverified. A targeted ASan+UBSan `msstyleinfo`
build was run against the original fixture and malformed generated inputs; the
macOS runtime does not support LeakSanitizer's `detect_leaks=1` option. A full
incremental build and QEMU gallery/reboot test were subsequently run; details
are in the host and guest rows above. Build artifacts, caches, data images and
fixture files remain local and uncleaned.

## Gate matrix

| ID | Stream | State | Required evidence still outstanding |
| --- | --- | --- | --- |
| M8-G-01 | Coordinator / M7 | BLOCKED | Close M7 lifecycle, ordinary policy/compatibility, replaceable shell, compositor restart and applicable graphics/DPI/security regressions. |
| M8-G-02 | F | BLOCKED | Fixture provenance/profile metadata and signature status where verifiable; Windows reference machine and pinned API/render corpus. |
| M8-G-03 | A | IN_PROGRESS | Empty strings and one sanitizer path are covered. Complete modern PE/resource and resolver corpus, including localized companion resource behavior and remaining sanitizer/fuzz coverage. |
| M8-G-04 | B | IN_PROGRESS | Global system int/bool paths implemented. Full required UXTheme export/API semantics, sizing-template and font glyph behavior, colors/fonts, concurrent generation/lifetime and Windows comparison remain. |
| M8-G-05 | C/D | BLOCKED | Continue control state coverage, Explorer ListView host/runtime probe. Classic/v6 activation semantics require activation-context and loader support outside COMCTL32; no manifest oracle is available. |
| M8-G-06 | E | IN_PROGRESS | WINDOW caption/close render probes and BUTTON probes pass in QEMU at target DPI values. Per-monitor WM geometry/hit-test matrix, scaling changes, multi-monitor, resize/snap/fullscreen, secure desktop and recovery remain. |
| M8-G-07 | F | IN_PROGRESS | QEMU x64/WoW64, DPI API probes, live switch, malformed fallback, reboot persistence and synthetic difference pass. Windows differential corpus, secure desktop/session isolation and M7 regression matrix remain. |
| G-MSSTYLE-ORIGINAL | All | BLOCKED | Must remain open until M7, fixture provenance, Windows differential corpus, required x64/x86/DPI/session/security tests and all required component rows pass. |

## Read-only stream audits

| ID | Stream | State | Findings |
| --- | --- | --- | --- |
| M8-AUDIT-UX | B | IN_PROGRESS | `GetThemeSysInt` and `GetThemeSysBool` resolve global SysMetrics in `59d2cfd8`. Parent-background clipping/flags and sizing-template option now have local implementations and a compiled wrapper test for the former. `DrawThemeIcon` remains unimplemented; `GetThemePropertyOrigin` HRESULT behavior and unsupported `DrawThemeTextEx` flags lack Windows differential tests. Handle generation/lifetime and remaining API semantics still need coverage. |
| M8-AUDIT-CTRL | C/D | BLOCKED | Theme drawing is wired into the listed USER32 and COMCTL32 controls, with classic fallbacks. Activation-context selection is blocked outside COMCTL32: `kernel32/extra.c` does not maintain a per-thread current context or resolve manifest sections, loader parses only requested execution level, and COMCTL32 has one DLL identity. Global-forcing v6 would change legacy behavior. ListView's unqualified `LISTVIEW` relies on the existing `SetWindowTheme(hwnd, L"Explorer", L"ListView")` namespace override; direct Explorer-host execution remains required. |
| M8-AUDIT-CTRL-TEST | F | IN_PROGRESS | `themetest.c` and local `build/m8/evidence-rerun-master-dpi/` | x64/WoW64 class probes, target-DPI BUTTON/WINDOW probes, live switch, invalid fallback, synthetic rendering and reboot persistence now pass QEMU. Interactive control state comparison and Windows oracle remain open. |
| M8-AUDIT-QA | F | BLOCKED | The 7688 fixture is present at `/Users/lvx/Downloads/aero.msstyles`, and both fixture hashes remained stable. QEMU coverage expanded, but Windows build/UBR/signature provenance, Windows API/pixel reference, secure desktop and M7 gate remain unavailable/open. |

## Next actions

1. Implement more independently verifiable UXTheme behavior and tests; tie
   HRESULT choices to documented contracts.
2. Keep the new x64/x86 themetest gallery and QEMU DPI evidence; extend the
   WM geometry/per-monitor tests with the existing guest runner.
3. Continue M7 lifecycle work where a narrow fix is possible; kernel policy and
   activation-context/loader gaps remain separate blockers.
4. Obtain an authorized Windows reference environment with pinned metadata
   before claiming API or pixel parity. Do not infer Windows results from QEMU.
5. Update this ledger and `MSSTYLES_STATUS.md` for each verified block and
   commit. No remote push is authorized by this task.
