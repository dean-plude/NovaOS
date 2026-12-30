## App Store: reads the nightly catalog (schema 2)

The App Store now reads `catalog-2.json`, the schema 2 catalog each
scheduled nightly run publishes on the `store-badges` branch
([catalog from tests](2026-12-15-app-store-catalog-from-tests.md)).  This
is the "catalog" step of the App Store redesign
([App Store redesign](2026-12-07-app-store-redesign.md)).

- **One parser, two schemas.**  `store_catalog_parse()`
  (`kernel/apps/store_catalog.h`) takes `schema_version` 1 or 2.  Schema
  2 holds up to 1024 programs in 2 MiB (schema 1 keeps to 256 and
  512 KiB, so that older releases can still read `catalog.json`), may
  file a program under `games` directly, and carries per program
  `rating`, `result`, `tested`, `failed_nights`, `icon`, `screenshots`,
  `works`, `problems` and `hidden`, each checked.  `schema_version` must
  now come before `apps`.
- **Refresh.**  From the default channel a refresh fetches
  `catalog-2.json` first and, when it is valid, saves and shows it with
  its own badges: one download instead of two.  When it cannot be had
  the refresh falls back to `catalog.json` from `main` and the badges,
  as before, and deletes the saved `catalog-2.json`.  A channel of one's
  own (`catalog-url.txt`) is fetched as before.  Opening the Store reads
  `catalog-2.json`, then `catalog.json`, then the image's copy.
- **What it changes on screen.**  Badges, icons and screenshots come
  from the catalog (`store_badges_of()`); a program's `rating` counts
  even when the nightly run does not test it (Experimental, game order);
  `hidden` programs stay off the shelves and categories; a program
  leaves Home's shelves only after failing two nights in a row; the app
  page shows the date it last passed and "What works" and "Known
  problems" from its compatibility file.
- **winget** reads `catalog-2.json` first too, and `winget source
  update` fetches it as the Store does.
- The Store's two lists of up to 1024 visible programs moved off the
  16 KiB kernel stack (static arrays).

Tests: `tests/tools/test_store_catalog.py` checks schema 2 parsing (every
new field, the limits of both schemas, "games") and, in the refresh
harness (`tests/unit/store_catalog.c`), the nightly-first refresh, its
badges, reading it back first, and the fall back to the list and badges
when the nightly address answers with schema 1 or not at all.  Not
booted: the boot tests use the image's catalog or a channel of their
own, so the first real `catalog-2.json` is read on a machine with a
network after the next nightly run.
