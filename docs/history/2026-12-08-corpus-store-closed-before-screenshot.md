## The app corpus closes the App Store before a program's screenshot

`store install NAME` opens the App Store's window behind the Terminal,
and the corpus left it open until the program's tests were over.  The old
window (820x540) happened to fit behind ShareX's; the redesigned one
(980x640) shows under it, so ShareX's screenshot differed from its
reference by 10% from the redesign on.  `tools/appcorpus.py` now runs
`store close` before it starts a windowed program the Store installed,
so no reference depends on the Store's size or on what its Home page
shows that day.
