program: **Git Extensions 7.2.1** (App Store)
kind: program
rating: Bronze
works: Once ".NET Runtime 10" and ".NET Desktop Runtime 10" are installed from the App Store, the App Store installs it in `C:\Programs\GitExtensions` and it starts: its first window, the language chooser, draws its flags and labels like on Windows (the blank ar, fa, he and hr flags and the dithered fi and hu ones are drawn that way in Git Extensions' own images). With the App Store's Git installed it finds git.exe by itself and goes on through its usage-data question, its Settings dialog and its main window, and it ends cleanly when those are closed
problems: The App Store does not install the two .NET runtimes or Git that it needs by itself; only its first window is compared with a picture (the later windows are only closed); opening a repository, committing and its other git work not checked
checked: nightly corpus ([`963-gitextensions.py`](../tests/appcorpus/963-gitextensions.py))
