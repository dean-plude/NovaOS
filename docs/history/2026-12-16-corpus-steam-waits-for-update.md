## The Steam corpus test waits for Steam's update to finish

The test started Steam and waited a fixed 900 seconds before checking
that the 64-bit client and its browser were in place.  Under KVM the
update takes 11 to 15 minutes depending on the runner: the two client
downloads (the 32-bit one is 336 MB) take 100 seconds each every time, but unpacking the two
packages and moving about 7,000 files into place on drive C: took
between 530 and 800 seconds in nightly and pull-request runs from 12-09
to 12-16, the same commit 761 s on one runner and 896 s on another.  On
the slow runners the browser started a few seconds after the 900 s,
and the shard failed on pull requests that do not touch Steam (#703,
#711, #712).  `092-steam.py` now waits, up to 23 minutes, for the
64-bit client's install manifest (`package\steam_client_win64.installed`,
written once the update is in place, just before Steam starts the new
client and its browser), then gives the browser 30 seconds to start.  A
fast runner now finishes the test sooner.

The time goes to NovaOS's NTFS writes: adding or renaming a file reads
its directory's whole index and writes it back
(`kernel/fs/ntfs.c`: `load_index`, `write_index`), so a directory of
many files costs more for each file put in it.  Updating the index in
place is left for its own change.
