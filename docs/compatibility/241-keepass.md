program: **KeePass 2.62** (App Store; .NET Framework, Windows Forms, on Wine Mono)
kind: program
rating: Silver
works: Installs from the App Store, whose Get installs Wine Mono first; opens and unlocks a KDBX 4 database (Argon2d) given on its command line and shows its groups and entries ([history](history/2026-12-28-keepass.md))
problems: Editing and saving a database, auto-type and plugins not checked yet
checked: nightly corpus ([`871-keepass.py`](../tests/appcorpus/871-keepass.py))
