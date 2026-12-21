## Thread dumps name system DLL functions

When a program hangs, the thread dump in the serial log lists the return
addresses on each thread's stack as a module and an offset, such as
`kernel32.dll+0x3c2d9`. For NovaOS's own DLLs, that offset meant nothing
without the exact build that made it, and CI's builds can't be
downloaded. So a hang in a lock or a wait couldn't be read from the log.

Each address in one of a program's DLLs now also carries the nearest
export at or below it, such as `kernel32.dll+0x3c2d9
(SleepConditionVariableSRW+0x29)`. The dump reads the DLL's export table
from the process, in three pieces for each address. The first use is
FFmpeg's intermittent hang while encoding to MP4: its dump shows every
thread asleep, and one waits on a lock or condition variable that
nobody wakes.
