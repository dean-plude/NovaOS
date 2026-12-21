program: **WinSCP 6.3.5** (App Store; 32-bit, C++Builder VCL, Inno Setup installer)
kind: program
rating: Silver
works: Installs from the App Store (its Inno Setup installer, silently, registering its 64-bit shell extension through `regsvr32`) and opens its Login dialog over its main window, whose two panels open on local folders and list their files ([history](history/2026-10-14-winscp.md)).  The Login dialog lists New Site and fills in SFTP and port 22 ([history](history/2026-12-03-wmpaint-dc.md)).  Its console, `WinSCP.com`, signs in over SFTP with a password, downloads a file and uploads it back ([history](history/2026-12-21-ssh.md))
problems: Connecting from the Login dialog in its window not checked (the transfer is checked through its console); SCP, FTP and key sign-in not checked
checked: nightly corpus ([`952-winscp.py`](../tests/appcorpus/952-winscp.py))
