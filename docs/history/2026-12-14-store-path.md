## Programs the App Store puts on the Path

Git Extensions passed its test once and then stopped on the next night's
run with an error box that no key closes: "An error occurred trying to
start process 'git' with working directory 'C:\'.  The system cannot find
the file specified."  It finds the App Store's Git in
`C:\Programs\Git\cmd` by itself (it ran git from there first), but its
Settings dialog then ran plain `git`, and NovaOS had no git on the
`Path`.  On Windows, Git for Windows' installer adds `Git\cmd` to the
system `Path`, so the same call finds it there.

- An App Store catalog entry can now name a `path`: a folder of the
  unpacked program (`Git\cmd`) that the App Store adds to the system
  `Path` in the registry once it has installed it, as the program's own
  installer would.  Programs started from then on find it by name;
  windows already open keep the `Path` they started with, as on Windows.
  It is not added twice, and a `Path` already near the length a new
  program's environment takes is left as it is.
- `winget install` does the same for those programs, and
  `winget uninstall` takes the folder out of the `Path` again.
- The App Store's Git now has `"path": "Git\\cmd"`.

The catalog test checks that `path` stays inside the program's own folder
(no `..`, `;`, `%`, wildcards or a second folder) and is refused for an
installer or system files.  The Git Extensions corpus test runs
`git --version` by name after installing Git.

### A blocked read wakes when the data comes

With git on the `Path`, Git Extensions got one box further: "Error getting
config values", once for every time it asked git for the user's own
settings.  A new user has none, and git says so ("fatal: unable to read
config file '...': No such file or directory", exit code 128); Git
Extensions takes exactly those words as "none yet".  NovaOS gave git the
same words (the corpus test now checks them), but Git Extensions never
read them: it copies a child's error output in the background and reads
the copy when the child ends.  On Windows a thread blocked in `ReadFile`
on a pipe wakes as soon as the writer's bytes are in, so the copy is done
long before the child has ended.  On NovaOS a synchronous pipe read
looked again only every 10 ms, and git and its `cmd\git.exe` wrapper had
both ended before then.

- A synchronous pipe read that finds nothing now waits on an event that
  every change to the pipe sets (a write, a read, a close), so it wakes
  at once, as on Windows.  The 10 ms look is kept as a fallback.
