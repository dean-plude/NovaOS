## A program's other threads end before it cleans up

- `ExitProcess` ends the program's other threads first and only then
  tells its DLLs (`DLL_PROCESS_DETACH`), as Windows does
  (`NtTerminateProcess` with no process handle). They ran on during the
  clean-up, and one that used what a DLL had just taken down could crash
  a program that was closing.
- A lock such a thread held is never released: a DLL that waits for it
  then ends the program, as on Windows, rather than hanging it.
- `dlltest` checks both.
