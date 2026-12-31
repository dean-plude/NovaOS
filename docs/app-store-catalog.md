# App Store catalog

The App Store reads its list of programs from a JSON file,
`userland/store/catalog.json`, built from the nightly corpus tests and
`userland/store/listings.json` ([below](#changing-the-catalog)).  Each
scheduled nightly run also publishes the same list with what it learned
about every program, `catalog-2.json` ([schema 2](#schema-2)), which the
App Store reads first.  The list can change without a new NovaOS build:
an installed NovaOS downloads the current file from GitHub when the user
refreshes the App Store.

## Changing the catalog

`catalog.json` is generated: `tools/ci/build_catalog.py` builds it from
two sources, and CI's Checks job fails a pull request whose
`catalog.json` is not what they build.

- **A program the nightly app corpus tests** carries its listing in its
  test (`tests/appcorpus/*.py`), as a `STORE` block: a dict in the
  catalog's own format (below).  `name` may be left out; it is then the
  test's `store=` name, else its program's name.  These entries follow
  the hand-written ones, in test-file order.
- **Everything else** (runtimes, helpers, programs the corpus does not
  test, and the entries listed before tests carried listings) is
  hand-written in `userland/store/listings.json`, which has the
  catalog's format.

A test whose program is listed under another name, or with another
download than the test's own, sets `STORE` to that entry's name
(`STORE = 'Git'` in the MinGit test); a test that is not of a Store
program sets `STORE = False`.  Otherwise a test is matched to its entry
by its `store=` name, then its download URL, then its program's name.
**Every corpus test with a rating in [compatibility/](compatibility/)
must match an entry**, so a program that works cannot be left out of
the App Store: `build_catalog.py --check` names each one that does not.

1. Edit `userland/store/listings.json` or the test's `STORE` block in a
   pull request.
2. Run `python3 tools/ci/build_catalog.py` to write `catalog.json`, and
   the host tests (below), before you push.
3. Once the change is on `main`, the next scheduled nightly run puts it
   in `catalog-2.json`, and users get it with **Refresh** in the App
   Store, F5, or `store refresh` in the Terminal.  (Until then a refresh
   still gets last night's `catalog-2.json`; NovaOS releases from before
   schema 2, and a refresh when `catalog-2.json` cannot be had, read
   `catalog.json` from `main` at once.)

The ISO also carries the catalog as it was at build time, as a fallback.

## How NovaOS loads it

| File on drive C: | What it is |
|---|---|
| `C:\Windows\AppStore\catalog-2.json` | The nightly run's schema 2 catalog, downloaded by the last refresh.  Read first. |
| `C:\Windows\AppStore\catalog.json` | The last schema 1 catalog downloaded by a refresh (or the one `catalog-url.txt` names).  Read when `catalog-2.json` is missing or invalid. |
| `C:\Windows\AppStore\default-catalog.json` | The catalog built into the image.  Used when `catalog.json` is missing or invalid. |
| `C:\Windows\AppStore\catalog-url.txt` | Optional.  One HTTPS URL to refresh from instead of the default. |
| `C:\Windows\AppStore\badges.json` | The nightly app corpus's badges, saved by the last refresh ([below](#nightly-badges)); used with a schema 1 catalog only, as `catalog-2.json` carries its own. |
| `C:\Windows\AppStore\Media\` | Each badge's icon and screenshot, fetched once ([below](#icons-and-screenshots)). |

A refresh, without `catalog-url.txt`:

1. downloads
   `https://raw.githubusercontent.com/dean-plude/NovaOS/store-badges/catalog-2.json`
   and, when it is a valid schema 2 catalog, saves it as `catalog-2.json`
   and shows it, with its own badges ("Catalog and badges updated
   (nightly tests of DATE)");
2. otherwise (no network to it, not there yet, invalid, or schema 1)
   downloads
   `https://raw.githubusercontent.com/dean-plude/NovaOS/main/userland/store/catalog.json`,
   saves it as `catalog.json`, deletes `catalog-2.json` (so that the next
   start shows the same list) and then fetches the badges as before.

With `catalog-url.txt`, a refresh downloads that URL only (step 2, which
also accepts a schema 2 document there; then no badges are fetched).

Each download follows up to eight redirects; the whole document is
parsed and validated, saved through a temporary file and a rename, and
only then replaces the list on screen and clears each row's status
message.  If anything fails (no network, a non-HTTPS URL, a download
error, invalid JSON, an unsupported version, an unsafe path, a write
error) the App Store keeps the list it has and says why.

- Downloaded and installed programs are found from their files, as
  before.  A program removed from the catalog disappears from the App
  Store, but its downloaded and installed files stay on disk.
- A refresh waits for a download or unpack in progress to finish, and new
  actions wait for the refresh.
- To update a machine without a network, copy a valid catalog to
  `C:\Windows\AppStore\catalog.json` and reopen the App Store.
- Delete `catalog-url.txt` to go back to the default URL.

Only use a catalog source you trust: its URLs and install instructions
decide what the App Store downloads and runs.  The download is checked by
NovaOS's normal HTTPS certificate validation; the catalog itself is not
signed.

## Nightly badges

Each program that the nightly app corpus tests with the App Store's own
download shows a badge next to its name: its rating from
[compatibility.md](compatibility.md) (**Platinum**, **Gold**,
**Silver**, ...; **Verified** when it has no rating yet) when every one
of its corpus tests passed in the latest scheduled run, or **Failed last
nightly** when one failed.  The sidebar says which night's results it
shows.  Programs the corpus does not test, or tests with a different
download than the catalog's, have no badge.

The badges also decide where a program is shown:

- A program rated **Bronze** or **Borked** is on the **Experimental**
  page only: not on Home's shelves and not in its category.
- Home's shelves hold programs that are not Experimental, are not
  runtimes and did not fail the last nightly run; the nightly-tested ones
  come first, and games are ordered by rating.  The game Home leads with
  is the first of that order.
- Without badges (a fresh install before its first refresh) nothing is
  Experimental and the shelves follow the catalog's order.

- After a scheduled nightly run that ran the corpus, the **Corpus result**
  job writes `store-badges.json` (`tools/ci/store_badges.py`) and
  force-pushes it as the only file of the `store-badges` branch, so the
  branch is one commit and is replaced every night.  Do not delete that
  branch.
- A catalog refresh then also downloads
  `https://raw.githubusercontent.com/dean-plude/NovaOS/store-badges/store-badges.json`,
  validates it and saves it as `C:\Windows\AppStore\badges.json`.  If
  that download fails the catalog is still updated and the old badges
  stay ("Catalog updated; badges kept").
- Offline, the App Store shows the badges the last refresh saved.  A
  fresh install has none until its first refresh.

```json
{
  "schema_version": 1,
  "date": "2026-10-14",
  "commit": "549c6c7",
  "run": "https://github.com/dean-plude/NovaOS/actions/runs/1",
  "apps": [
    { "name": "Krita", "result": "passed", "rating": "Silver",
      "icon": "icons/krita.0a1b2c3d4e.png", "screenshot": "screenshots/krita.5f6a7b8c9d.png" },
    { "name": "WinSCP", "result": "failed", "rating": null }
  ]
}
```

`name` is the program's catalog name (case-insensitive, unique);
`result` is `passed` or `failed`; `rating` is `Platinum`, `Gold`,
`Silver`, `Bronze`, `Borked` or `null`.  `schema_version`, `date` and
`commit` are required, unknown fields are ignored, and the file is at
most 64 KiB.  `store-badges.py` matches a corpus test to its catalog
entry by the test's `store=` name, else by an identical download URL,
and takes the rating from the `docs/compatibility/` file whose
`checked:` line links the test.

### Icons and screenshots

The Store shows each nightly-tested program's real icon in place of its
coloured letter tile, and the screenshot its test took of it running on
NovaOS: on its app page ("Running on NovaOS"), on game cards and on
Home's lead.

- Each app corpus job runs `tools/ci/store_icon.py` after the programs:
  it finds the program's `.exe` in the download the test already used
  (the catalog's `exe`, else the `.exe` the tests start; a zip is read
  directly, an installer, `.7z` or MSI is unpacked with 7-Zip), takes the
  largest image of its first icon group and keeps it as
  `store-icons/NAME.png` (128x128) beside the test's own screenshot.
- `store_badges.py --media` puts them in the `store-badges` branch next
  to the badges, as `icons/NAME.HASH.png` and `screenshots/NAME.HASH.png`
  (the screenshot at 640x400, 256 colours), and names them in each badge
  (`icon`, `screenshot`; both optional, `null` or absent when there is
  none).  HASH comes from the file's content, so a picture that did not
  change keeps its name.
- After the badges arrive, and whenever the Store opens, it fetches the
  pictures this PC lacks, one at a time (the open app page's screenshot
  first, then the icons, then the screenshots), from
  `https://raw.githubusercontent.com/dean-plude/NovaOS/store-badges/`,
  into `C:\Windows\AppStore\Media` (the path with `/` as `-`), and
  deletes the ones no badge names any more.  A path must be
  `icons/` or `screenshots/` then a name of `a-z`, `0-9`, `.` and `-`
  ending in `.png`; a file must be a PNG of at most 1 MiB.  A failed
  fetch is not tried again until the next badges.
- A program without a picture keeps its letter tile and colour, and
  older NovaOS releases ignore both fields.

## Schema 2

Each scheduled nightly run also publishes `catalog-2.json` beside
`store-badges.json` on the `store-badges` branch
(`tools/ci/build_catalog.py --schema 2`): the same programs, in the same
order, with what the nightly run learned about them.  The App Store and
`winget` read it before `catalog.json` ([above](#how-novaos-loads-it));
NovaOS releases from before it keep reading `catalog.json` (schema 1),
which is built from the same sources.

What the App Store does with it:

- **Badges** come from the catalog itself: each program with a `result`
  gets the badge, icon and screenshot a schema 1 catalog takes from
  `badges.json` (`store_badges_of()` in `userland/programs/appstore/store_catalog.h`),
  and the sidebar names the catalog's `date`.
- **`rating`** also counts for programs the nightly run did not test with
  the Store's download (from their compatibility file): a Bronze or
  Borked one is on **Experimental**, and games sort by it.
- **`hidden`** programs are off Home's shelves and the category pages;
  search still finds them.
- **`failed_nights`**: a program that failed one night stays on the
  shelves; from the second night in a row it is off them (and stays in
  its category, with "Failed last nightly").
- **`tested`** is the app page's "Tested" date, or "Last passed" while it
  fails; **`works`** and **`problems`** are its "What works" and "Known
  problems" sections.  The first of `screenshots` is its "Running on
  NovaOS" picture.

Its parser takes `schema_version` 1 or 2.  `schema_version` must come
before `apps` (so that each entry is read by its schema's rules).  In
schema 2, `category` may be `games`, and the fields below are checked:
`rating` one of the five ratings or `null`, `result` `passed` or
`failed`, `tested` at most 40 bytes, `failed_nights` 0 to 100000,
`icon` and each of up to 16 `screenshots` a picture path as in the
badges, `works` and `problems` at most 1280 bytes, `hidden` `true` or
`false`.  Schema 1 skips all of them, as older releases do.

```json
{
  "schema_version": 2,
  "date": "2026-12-15",
  "commit": "f2c1e17",
  "run": "https://github.com/dean-plude/NovaOS/actions/runs/1",
  "apps": [
    { "name": "OpenTyrian", "category": "games", "rating": "Gold",
      "result": "passed", "tested": "2026-12-15",
      "icon": "icons/opentyrian.1a2b3c4d5e.png",
      "screenshots": ["screenshots/opentyrian.6f7a8b9c0d.png"],
      "works": "Installs from the App Store ...", "problems": "Needs \"Mesa 3D\" ...",
      "...": "and every schema 1 field" }
  ]
}
```

| Field | Meaning |
|---|---|
| `schema_version` | The integer `2`. |
| `date`, `commit`, `run` | The nightly run, from the badges. |
| `apps` | At most 1024 programs; the document is at most 2 MiB.  NovaOS still refuses a schema 1 catalog over 256 programs or 512 KiB, the limits of releases from before schema 2. |
| `category` | Schema 1's `store_category` when there is one, else its `category`, so `games` is a category of its own; `store_category` is dropped. |
| `hidden` | `true` for runtimes and helpers (`category` `runtimes`): installed through other programs' `requires`, not shown on shelves. |
| `rating` | `Platinum` to `Borked`: the nightly badge's, else the rating in [compatibility/](compatibility/) of the program's corpus test.  Absent when neither has one. |
| `result` | `passed` or `failed` in the latest nightly run; absent when the run did not test the program with the App Store's download. |
| `tested` | The date of the last nightly run it passed (kept from the previous `catalog-2.json` while it fails). |
| `failed_nights` | With `failed`: how many nightly runs in a row it failed.  The proposal takes a program off the shelves after two. |
| `icon`, `screenshots` | Paths in the published picture pack on the same branch, when the badges name them. |
| `works`, `problems` | Plain-text lines from the program's [compatibility/](compatibility/) file, at most 320 bytes each. |

The App Store's **Updates** page lists the installed apps whose catalog
version is newer than the recorded one.  NovaOS itself updates from
Settings' NovaOS Update page ([updates.md](updates.md)); that has nothing
to do with refreshing the catalog.

## Format

```json
{
  "schema_version": 1,
  "apps": [
    {
      "name": "Example Editor",
      "publisher": "Example Project",
      "summary": "A portable text editor",
      "category": "developer",
      "url": "https://example.org/releases/1.0/editor.zip",
      "file": "editor-1.0.zip",
      "dest": "Example Editor",
      "exe": "Example Editor\\editor.exe",
      "kind": "archive",
      "size_mb": 12,
      "note": "Compatibility testing pending",
      "label": "Ed",
      "color": "#3671A6"
    }
  ]
}
```

| Field | Required | Meaning |
|---|---|---|
| `schema_version` | yes | The integer `1`. |
| `apps` | yes | Array of at most 256 programs (schema 2: 1024).  An empty array is valid.  Comes after `schema_version`. |
| `name` | yes | Display name, at most 80 bytes of UTF-8.  Unique (case-insensitive). |
| `publisher` | yes | At most 100 bytes. |
| `summary` | yes | One line, at most 320 bytes. |
| `category` | yes | `utilities`, `internet`, `media`, `graphics`, `office`, `developer` or `runtimes`.  Runtimes have no page in the App Store: search finds them, and they are installed through other programs' `requires`. |
| `store_category` | no | Where the redesigned App Store files the program, when that differs from `category`: one of `category`'s values, or `games`.  NovaOS releases from before the redesign refuse a catalog with a `category` they do not know but skip this key, so games keep `"category": "media"` and add `"store_category": "games"`. |
| `url` | yes | `https://` download URL, at most 500 bytes, no spaces. |
| `file` | yes | File name the download is saved as in `C:\Downloads`, at most 180 bytes.  One path component, unique (case-insensitive). |
| `kind` | yes | `setup`: the download is an `.exe` installer or `.msi` package that **Install** runs.  `portable`: the download is the program itself.  `archive`: a `.zip`, `.7z`, `.tar.gz`, `.tar.zst` or 7-Zip self-extractor that 7-Zip (installed from the App Store) unpacks. |
| `dest` | for `archive` | The folder under `C:\Programs` to unpack into: one path component.  Optional or `null` otherwise. |
| `exe` | no | The installed program, relative to `C:\Programs`, or starting with `\` for a path from the root of C:.  A `**` component matches any folders (for archives with a versioned top folder).  **Open** appears when this file exists. |
| `size_mb` | yes | Approximate download size, an integer from 0 to 4096.  Downloads are still limited by what the network stack allows. |
| `note` | yes | Compatibility note shown with the program, at most 512 bytes. |
| `label` | yes | Tile label, at most 4 bytes. |
| `color` | yes | Tile colour, `#RRGGBB`. |
| `id` | no | The program's winget package identifier (`7zip.7zip`), so `winget install <id>` finds it in the catalog first.  Two to eight dot-separated parts, unique.  Without one, winget calls it `Store.<name>`. |
| `version` | no | The version `url` downloads, at most 64 bytes.  Installing records it in `HKLM\SOFTWARE\NovaOS\WinGet\Packages\<id>`; when it is newer than the version recorded there, the App Store offers **Update** in My apps, and `winget list` and `winget upgrade` list the upgrade.  Raise it whenever `url` moves to a new release, or installed copies are never offered the new one. |
| `requires` | no | Up to four names of other catalog entries the program needs (`["Mesa 3D", "DXVK"]`), case-insensitive.  **Get** and **Install** in the App Store, and `winget install`, install the missing ones first, each after what it needs in turn (and 7-Zip when any of them is an archive and 7-Zip is missing).  Each named entry must have an `exe`, so NovaOS can tell it is installed; a program may not need itself, however far down.  Older NovaOS releases skip this key. |
| `system` | no | `archive` only: a space-separated list of files in the archive to install into the system folders instead of `dest` (files from an `x86` or `x32` folder go to `SysWOW64`, others to `System32`).  `path>name` renames a file, as in `x64\file.dll>renamed.dll`.  Vulkan driver manifests among them are registered. |
| `path` | no | `archive` only: a folder of the unpacked program, relative to `C:\Programs` and inside `dest` (`Git\cmd`), that the App Store and `winget` add to the system `Path` once the program is installed, as its own installer would, so other programs find it by name.  Backslashes only; no `;`, `%`, `..` or wildcards, and no closing backslash.  `winget uninstall` takes it out again. |

Other rules:

- The whole document is at most 512 KiB (schema 2: 2 MiB).
- Display strings must not be empty or contain control characters.
- Paths may not contain `..` or characters that could break a quoted
  command line.
- Unknown fields are ignored.  A change in what a required field means
  needs a new `schema_version` and matching NovaOS support.

## Tests

Run the host tests before publishing a change:

```bash
python3 -m unittest discover -s tests/tools -p test_store_catalog.py -v
python3 -m unittest discover -s tests/tools -p test_corpus_store_catalog.py -v
python3 -m unittest discover -s tests/tools -p test_store_badges.py -v
python3 -m unittest discover -s tests/tools -p test_build_catalog.py -v
python3 tools/ci/build_catalog.py --check
```

`test_store_catalog.py` compiles NovaOS's own catalog parser
(`userland/programs/appstore/store_catalog.h`) and the App Store's own
logic (`userland/programs/novastore.c`) with the host C compiler and runs
the parser on the repository's catalog, so a catalog NovaOS would refuse fails the
test.  It also tests refresh and validation edge cases.  Real downloads
and installs are tested by the boot-test suites and the nightly app
corpus.

## Other users of the catalog

`winget` reads the same catalog as its `novaos` source, with the same
parser, and installs its programs with the App Store's own code
(`userland/programs/appstore/`): it reads `catalog-2.json`
first too, and `winget source update` refreshes it as **Refresh** does.  See
[user-guide.md](user-guide.md#winget).

The catalog is also the source of download URLs for the test tools:

- `tools/appcorpus.py` (the nightly app corpus) looks up each App Store
  program it tests by name.  The entry must be unique and its `url` must
  match the test's download exactly.
- `tools/ci/stage-graphics.sh` takes the Mesa 3D and DXVK downloads for
  the CI graphics tests from the catalog.  Venus and VKD3D-Proton, which
  NovaOS builds itself and publishes on the `latest` release, are built by
  `tools/build_venus.py` and `tools/build_vkd3d_proton.py` instead (or
  taken from `VENUS_7Z` and `VKD3D_7Z`).  The nightly corpus takes
  VKD3D-Proton from `CORPUS_LOCAL_DOWNLOADS` when the nightly job has
  built it.
- CI's cache key for the graphics downloads includes the catalog's hash,
  so changing the catalog refreshes that cache.
