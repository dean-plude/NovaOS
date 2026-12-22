program: **Git Extensions 7.2.1** (App Store)
kind: program
rating: Silver
works: One Get in the App Store installs what it needs first (".NET Runtime 10", ".NET Desktop Runtime 10" and Git, whose folder the App Store adds to the system Path so Git Extensions finds git by name as on Windows), then installs it in `C:\Programs\GitExtensions`, and it starts: its first window, the language chooser, draws its flags and labels like on Windows (the blank ar, fa, he and hr flags and the dithered fi and hu ones are drawn that way in Git Extensions' own images) ([its requirements](history/2026-12-20-store-requirements.md)); opens a repository that git cloned and committed to, and lists its branches, its remote and its commits with their authors ([history](history/2026-12-21-gitextensions-repository.md))
problems: Committing, pulling and pushing from Git Extensions' own windows not checked (git does the commit in the test); its Settings checklist asks for a merge tool, a diff tool and its shell extension
checked: nightly corpus ([`963-gitextensions.py`](../tests/appcorpus/963-gitextensions.py))
