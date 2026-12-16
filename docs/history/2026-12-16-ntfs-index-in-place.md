## NTFS: a folder's index is changed in place

Steam's self-update in the app corpus unpacks about 7,000 files onto
drive C: and took 530 to 800 seconds on CI runners. NovaOS's NTFS writer
read a folder's whole index (its B tree of names) and wrote all of it
again for every file created, renamed, deleted or written to (the folder
entry carries each file's size and times), and looked a name up by
reading every entry: making 7,000 files in one folder read 11.7 GB and
wrote 7.8 GB on the host test below.

- **`kernel/fs/ntfs.c`**: a create, rename, link or delete puts the one
  entry into (or takes it out of) the index block it belongs in. A full
  block splits in two and its middle entry moves up a level; when the
  root, kept in the folder's MFT record, fills, its entries move down into
  a new block and the tree grows a level; the index's allocation grows by a
  quarter when it has no free block. An entry in an internal node that
  goes is replaced by the one just before it. Writing a file updates its
  folder entry in the block that holds it. A lookup (`NtfsLookup`, and the
  "is this name taken" checks) goes down the tree, one block per level.
  Only the changed blocks and the folder's record are written. Whatever
  this does not handle (a small folder whose index still fits in its
  record, a block that would be left empty, a full index bitmap) is done
  as before, rebuilding the whole index, with nothing changed beforehand.
- **`tests/tools/test_ntfs_bigdir.py`** (`tests/host/ntfs_bigdir.c`):
  7,000 files in one folder in hash order, one in seven made as `.tmp`
  and renamed, one in thirteen deleted, all looked up again after a
  remount and checked with `scripts/ntfs-check.py`. Before: 5.9 s, 11.7 GB
  read and 7.8 GB written for the creates; after: 0.14 s, 376 MB read
  and 109 MB written (renames and deletes: 1,634 MB written before, 14 MB
  after). The test holds the creates under 1,000 MB read and 300 MB
  written.
- **`scripts/ntfs-check.py`** also reports an index block marked in use in
  the index bitmap that no node points to.
- **`tests/host/ntfs_cut.c`**: the churn also fills a folder past its
  record and empties it again, so the cut points still reach every kind of
  repair (a rebuilt index giving its blocks back is now the only change
  that frees index clusters).
- The existing limit stays: a folder's index can't grow past 512 blocks
  (about 12,700 files with long names in one folder), as before.
