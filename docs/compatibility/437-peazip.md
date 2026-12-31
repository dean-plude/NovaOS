program: **PeaZip 11.0** (App Store; Free Pascal, Lazarus LCL on Win32)
kind: program
rating: Silver
works: Installs from the App Store; its bundled 7-Zip tests a zip, and PeaZip opens the zip in its browser, which lists the archive's folder and files with their sizes, dates and methods (it runs 7z.exe and reads its output through a pipe) ([history](history/2026-12-30-peazip.md))
problems: The transparent parts of its toolbar and sidebar icons show black; some menu titles overlap and its address bar's path is cut at the left; extracting, making archives and its other tools not checked yet
checked: nightly corpus ([`875-peazip.py`](../tests/appcorpus/875-peazip.py))
