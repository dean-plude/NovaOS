## A lock in use never looks like one that isn't set up

FFmpeg stopped in the middle of an encode in one of some thirty app test
runs, and HandBrake had done the same twice. Both encode with x264, which
compares a critical section with zeros before each lock and sets it up if
they match. On Windows a critical section that is set up has -1 in its
`DebugInfo`, so it never matches. NovaOS left `DebugInfo` at zero, and a
section that no thread had waited for yet was then all zeros for a moment
each time it was entered or left. A thread that looked right then set the
section up again under the one using it, and whoever waited for it slept
for good.

`RtlInitializeCriticalSection` now puts -1 there and
`RtlDeleteCriticalSection` takes it out. A host test looks at a section at
each step of entering and leaving it, and failed before. `smpstress`
locks the way x264 does from every thread at once.
