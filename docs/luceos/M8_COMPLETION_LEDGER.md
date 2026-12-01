# M8 completion ledger

This ledger records the observed state on the integrated checkout. `IMPLEMENTED`
describes source only; only `PASS` records a completed verification. Local
fixtures and build evidence remain outside Git.

## Baseline M8.0

| ID | Stream | State | Commit | Files / evidence | Result and limits |
| --- | --- | --- | --- | --- | --- |
| M8.0-01 | Coordinator | PASS | `fdcceecb8d7a8ba4b660b45be83f37eda4ddc66d` | `git status`, `git branch`, `git log` | Branch `main`, one commit ahead of `origin/main`. User changes exist in `scripts/run-qemu.sh`, `themes/aqua/theme.json`, `tools/build_netsurf.py`, `tools/build_userland.py`, KMDF headers, XAML build scripts, `userland/user32/button.c`, plus untracked `Dockerfile` and `docs/luceos/M9_M10_THEME_MANAGER.md`; all preserved. This HEAD is newer than the reference revision in the request. |
| M8.0-02 | Coordinator | PASS | same | `build/CMakeCache.txt` | Existing stable `build/`, Unix Makefiles, Debug, `NOVA_WM_SCENE_TEST=ON`, `NOVA_WM_SURFACES_ONLY=ON`. No reconfiguration or clean build performed. |
| M8.0-03 | Coordinator | PASS | same | Host tools | macOS 26.3 arm64, CMake 4.4.4, Apple Clang 21.0.0, Python 3.11.3, QEMU 11.1.3. Docker CLI is present. `scripts/build-macos.sh` already exists and uses persistent `build/` and cache directories; it was inspected, not run. |
| M8.0-04 | Coordinator | PASS | same | `build/m8/evidence/aero11-24H2/aero11-24H2/aero.msstyles` | Fixture exists, PE32+ x86-64, 1,491,088 bytes; SHA-256 `41dccfde125e68a229faa9413d6d19b3a0b26a17c472553ed1251cdabd3ea19a`, matching the documented archive fixture. Companion MUI files are present. No Windows version/UBR, edition, source provenance, signing verification, or Windows oracle metadata were found in the local record. Fixture was not modified. |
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

## Functional checkpoints on `main`

| ID | Stream | State | Commit | Result |
| --- | --- | --- | --- | --- |
| M8-A-01 | A | TESTED | `283b41f5` | Empty `STRINGTABLE` values now remain present empty strings instead of being mistaken for missing resources. Regression distinguishes empty entry from absent entry; sanitizer flags can be supplied through `CC`. |
| M8-B-01 | B | TESTED | `59d2cfd8` | `GetThemeSysInt`/`GetThemeSysBool` resolve typed values only from global `globals` SysMetrics, validate output/type and do not read caller-class part/state zero. Focused wrapper test and agent-reported x64/x86 syntax builds passed. |
| M8-F-01 | F | IMPLEMENTED | pending | `themetest` now probes `OpenThemeDataForDpi` and logs query/render results for 96, 120, 144 and 192 DPI, alongside the existing class/state corpus. Syntax checked for x64/x86; guest execution and Windows comparison remain open. |

No Windows VM/oracle is available in the recorded evidence, so Windows HRESULT
and pixel comparisons remain unverified. A targeted ASan+UBSan `msstyleinfo`
build was run against the original fixture and malformed generated inputs; the
macOS runtime does not support LeakSanitizer's `detect_leaks=1` option. No full
build was started; the existing build configuration and user-owned changes
were left intact.

## Gate matrix

| ID | Stream | State | Required evidence still outstanding |
| --- | --- | --- | --- |
| M8-G-01 | Coordinator / M7 | BLOCKED | Close M7 lifecycle, ordinary policy/compatibility, replaceable shell, compositor restart and applicable graphics/DPI/security regressions. |
| M8-G-02 | F | BLOCKED | Fixture provenance/profile metadata and signature status where verifiable; Windows reference machine and pinned API/render corpus. |
| M8-G-03 | A | IN_PROGRESS | Empty strings and one sanitizer path are covered. Complete modern PE/resource and resolver corpus, including localized companion resource behavior and remaining sanitizer/fuzz coverage. |
| M8-G-04 | B | IN_PROGRESS | Global system int/bool paths implemented. Full required UXTheme export/API semantics, sizing-template and font glyph behavior, colors/fonts, concurrent generation/lifetime and Windows comparison remain. |
| M8-G-05 | C/D | BLOCKED | Continue control state coverage, Explorer ListView host/runtime probe. Classic/v6 activation semantics require activation-context and loader support outside COMCTL32; no manifest oracle is available. |
| M8-G-06 | E | IN_PROGRESS | WINDOW state/DPI/monitor coverage, geometry and hit-test parity, secure desktop, fallback and restart behavior remain; DPI gallery probes are implemented but not run. |
| M8-G-07 | F | BLOCKED | Windows x64 and WoW64 oracle matrix, DPI 96/120/144/192 and guest matrix; M7 regressions. |
| G-MSSTYLE-ORIGINAL | All | BLOCKED | Must remain open until M7, fixture provenance, Windows differential corpus, required x64/x86/DPI/session/security tests and all required component rows pass. |

## Read-only stream audits

| ID | Stream | State | Findings |
| --- | --- | --- | --- |
| M8-AUDIT-UX | B | IN_PROGRESS | `GetThemeSysInt` and `GetThemeSysBool` are implemented against global SysMetrics in `59d2cfd8`. `DrawThemeIcon` is unimplemented; `HTTB_SIZINGTEMPLATE` returns `E_NOTIMPL` (`theme_region.c`). Parent-background clipping/flags, `GetThemePropertyOrigin` HRESULT behavior and unsupported `DrawThemeTextEx` flags have no Windows differential tests. Handle path is generation-associated, but lifetime semantics are not certified against Windows. |
| M8-AUDIT-CTRL | C/D | BLOCKED | Theme drawing is wired into the listed USER32 and COMCTL32 controls, with classic fallbacks. Activation-context selection is blocked outside COMCTL32: `kernel32/extra.c` does not maintain a per-thread current context or resolve manifest sections, loader parses only requested execution level, and COMCTL32 has one DLL identity. Global-forcing v6 would change legacy behavior. ListView's unqualified `LISTVIEW` relies on the existing `SetWindowTheme(hwnd, L"Explorer", L"ListView")` namespace override; direct Explorer-host execution remains required. |
| M8-AUDIT-CTRL-TEST | F | IN_PROGRESS | `themetest.c` | DPI probes were added, but class/state interaction coverage and Windows API/pixel comparisons remain unexecuted. |
| M8-AUDIT-QA | F | BLOCKED | Existing QEMU evidence covers some x64/x86, switch and reboot scenarios, but not the Windows oracle, pinned fixture metadata, full required DPI matrix, or M7 gate. The original fixture hash `7688fe0d...` is not present locally. |

## Next actions

1. Implement more independently verifiable UXTheme behavior and tests; tie
   HRESULT choices to documented contracts.
2. Build the new x64/x86 themetest gallery, run available QEMU DPI profiles,
   and preserve existing evidence.
3. Continue M7 lifecycle work where a narrow fix is possible; kernel policy and
   activation-context/loader gaps remain separate blockers.
4. Obtain an authorized Windows reference environment with pinned metadata
   before claiming API or pixel parity. Do not infer Windows results from QEMU.
5. Update this ledger and `MSSTYLES_STATUS.md` for each verified block and
   commit. No remote push is authorized by this task.
