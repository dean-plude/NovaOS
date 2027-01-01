## Waiting programs let a processor rest

- A thread that waits looks again ten times a second, in case it missed
  something. Each did so on ticks of its own, and the services that took
  over the kernel's parts brought so many that a second processor found
  one due at every tick and never stopped its timer. They all look at the
  same tick now (`sched_look_again`), one in ten.
- A thread in `Sleep` no longer wakes at every tick to see whether its
  program has been ended: ending a program or a thread wakes its waiting
  and sleeping threads (`um_wake_to_end`), which also makes it end sooner.
- Threads that only the first processor may run no longer wake the
  others, and the mixer (`audiodg.exe`), woken at every tick, is one of
  them again (`sched_pin_current`), as it was in the kernel.
