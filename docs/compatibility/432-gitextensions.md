program: **Git Extensions 7.2.1** (App Store)
kind: program
rating: Bronze
works: Once ".NET Runtime 10" and ".NET Desktop Runtime 10" are installed from the App Store, the App Store installs it in `C:\Programs\GitExtensions` and it starts: its first window, the language chooser, draws its flags and labels like on Windows (the blank ar, fa, he and hr flags and the dithered fi and hu ones are drawn that way in Git Extensions' own images)
problems: The App Store does not install the two .NET runtimes it needs by itself; it needs git: install the App Store's Git first, which the App Store adds to the system Path, so Git Extensions finds it by name as on Windows; opening a repository, committing and its other git work not checked
checked: nightly corpus ([`963-gitextensions.py`](../tests/appcorpus/963-gitextensions.py))
