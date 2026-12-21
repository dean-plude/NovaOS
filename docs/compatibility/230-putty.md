program: **PuTTY 0.81** (built from the source release with MinGW)
kind: program
rating: Silver
works: Raw connections, and SSH: its command-line client `plink` signs in with a password, checks the server's host key and runs a command, whose output comes back ([history](history/2026-12-21-ssh.md))
problems: An SSH session in PuTTY's own window, key sign-in (Pageant, `.ppk` keys) and port forwarding not checked; `plink` uses the same SSH code
checked: nightly corpus ([`950-putty.py`](../tests/appcorpus/950-putty.py))
