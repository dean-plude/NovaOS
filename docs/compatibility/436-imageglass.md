program: **ImageGlass 9.3** (App Store; .NET 9, Windows Forms, Direct2D, WebView2)
kind: program
rating: Silver
works: Installs from the App Store, whose Get installs the WebView2 runtime first; its quick setup on the first start shows its WebView2 page and takes a click on "Skip this and launch ImageGlass"; ImageGlass then shows its welcome picture, drawn with Direct2D, with its toolbar, and its title bar shows its separators and "×" as "|" and "x" ([history](history/2026-12-30-imageglass.md), [title](history/2027-01-01-title-bar-symbols.md))
problems: Its window opens larger than the screen; opening a file of your own, its settings and its other WebView2 pages not checked yet
checked: nightly corpus ([`874-imageglass.py`](../tests/appcorpus/874-imageglass.py))
