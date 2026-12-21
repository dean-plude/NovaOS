## A file's contents freed twice

A corpus run of Teeworlds joining its own server stopped NovaOS with a
divide error in the kernel's `kfree`, called while `teeworlds.exe` closed
a handle (`um_close_handle` → `handle_close` → the file system's
`unload`).  `kfree` divided by the size it read from a block's slab
header, and found none there: the block was not an allocation any more.

`unload` drops a file's contents from memory once nothing holds the file
open, on a volume that keeps it on disk.  Two threads can get there for
the same file: the last handle's close, on the program's own thread, and
the flush that writes changed files to their disks, on the thread syncing
the drives.  Each checked that the contents were loaded and then freed
them, with nothing between the check and the free, so both could free
the same block.  `unload` now does its check and its freeing under the
big kernel lock, which the close already holds, so the second caller
finds the contents gone and leaves them.

This came from reading the code after one crash; the corpus runs show
whether it stops.
