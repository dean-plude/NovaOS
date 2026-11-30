# App Store viewport painting

The native Store uses a shared GDI painter for its category sidebar, catalog cards, Installed page, Updates card, and scrollbar. The native adapter supplies text and status for each intersecting row. It owns the catalog, scroll input, status sampling, serial logging, downloads, installer actions, and updates.

`StoreDescribeScenePaint` captures a viewport for a scene generation. Its 34,752-byte packet contains the intersecting catalog rows, prepared status text and flags, and the resolved sidebar icon. The row capacities follow the catalog parser's text limits, and the viewport carries at most 32 intersecting rows. A viewport outside those bounds can use the native adapter.

The opt-in broker exposes Store through operation 56 for a current full frame. It checks the session, window lifetime, and scene generation, then compares the staged viewport and resolved icon against a new snapshot before presentation. Only an accepted frame commits scrollbar geometry, the sampled Updates state, and the native view log. The normal Store path continues to use the native adapter when the scene experiment is disabled.

`python3 tests/tools/wm_store.py capture` drives All apps, Page Down, the scrollbar arrow, Internet, and Installed. Use `--updates` to also check acknowledgment of the live Updates page. The `compare` command compares the client pixels for the deterministic pages.
