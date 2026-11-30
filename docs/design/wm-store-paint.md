# App Store viewport painting

The native Store uses a shared GDI painter for its category sidebar, catalog cards, Installed page, Updates card, and scrollbar. The native adapter supplies text and status for each intersecting row. It owns the catalog, scroll input, status sampling, serial logging, downloads, installer actions, and updates.

`StoreDescribePaint` captures a 22,184-byte viewport for a scene generation. It includes only the rows that intersect the list and the strings and flags the painter uses. The row capacities follow the catalog parser's text limits, and the viewport carries at most 32 visible rows. A viewport outside those bounds can use the native adapter. The shared painter takes the sidebar icon through a callback so an eventual peer can supply the same exported asset as the native renderer.

Store currently paints through the native adapter. When a peer consumes this snapshot, the broker must commit the corresponding native scrollbar and Updates state only after the frame is accepted. The packet contains fixed-width drawing fields and text.
