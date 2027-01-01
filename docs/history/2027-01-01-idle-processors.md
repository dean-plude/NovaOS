## Waiting programs let a processor rest

- A service waits for requests on a pipe (`ConnectNamedPipe`), and the
  kernel looked at every tick whether one had come, 100 times a second
  for each. The services that took over the kernel's parts made that so
  common that a second processor often never stopped its timer. A
  blocking read, write or wait for a client now sleeps until the pipe
  changes; so does a console program waiting for a key, and the event
  log's service.
- Waits that look again now and then, in case they missed something, all
  do so at the same tick (`sched_to_look`), one in ten; each had its own.
- A thread in `Sleep` no longer wakes at every tick to see whether its
  program has been ended: ending a program or a thread wakes its waiting
  and sleeping threads (`um_wake_to_end`), which also makes it end sooner.
- Threads that only the first processor may run no longer wake the
  others, and the mixer (`audiodg.exe`), woken at every tick, is one of
  them again (`sched_pin_current`), as it was in the kernel.
- The kernel's log says which thread it is when one keeps a processor's
  timer going.
