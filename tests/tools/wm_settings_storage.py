#!/usr/bin/env python3
"""Compare System, Storage and returned System on matched NovaOS images.

    python3 tests/tools/wm_settings_storage.py legacy LEGACY.img build/storage-legacy
    python3 tests/tools/wm_settings_storage.py ring3 RING3.img build/storage-ring3 --storage-ring3
    python3 tests/tools/wm_settings_storage.py compare build/storage-legacy build/storage-ring3

Only the workspace/tray clocks, System's live memory/uptime text and the
Storage RAM-used label and bar can vary. The whole disk card compares exactly.
"""

from wm_settings_display import main


if __name__ == '__main__':
    main("Storage", __doc__)
