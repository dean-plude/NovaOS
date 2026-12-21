program: **Git Extensions 7.2.1** (App Store)
kind: program
rating: Bronze
works: One Get in the App Store installs what it needs first (".NET Runtime 10", ".NET Desktop Runtime 10" and Git, whose folder the App Store adds to the system Path so Git Extensions finds git by name as on Windows), then installs it in `C:\Programs\GitExtensions`, and it starts: its first window, the language chooser, draws its flags and labels like on Windows (the blank ar, fa, he and hr flags and the dithered fi and hu ones are drawn that way in Git Extensions' own images) ([its requirements](history/2026-12-20-store-requirements.md))
problems: Opening a repository, committing and its other git work not checked
checked: nightly corpus ([`963-gitextensions.py`](../tests/appcorpus/963-gitextensions.py))
