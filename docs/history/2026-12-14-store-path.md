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
