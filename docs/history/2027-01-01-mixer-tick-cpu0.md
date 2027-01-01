## Idle services let the other processors rest

- Since the mixer left the kernel, `audiodg.exe`'s thread slept until the
  next 10 ms tick on whichever processor it last ran on, so that
  processor's tick never stopped while the machine was idle (the devices
  suite's `idletest 1`: "CPU 1 stopped its tick while idle"). The tick is
  now waited for on the first processor, whose tick runs anyway, by a
  small kernel thread that wakes the mixer, as the kernel's own mixer
  thread did (`kernel/drivers/audio.c`).
- When a processor other than the first has not stopped its tick since a
  program last asked for the processors' idle times, the kernel log says
  what kept it going (`[IDLE] CPU n has not stopped its tick ...`: the
  sleeping thread due soonest, or a timer), so `idletest` failures name
  their cause.
- A service waiting for a client in `ConnectNamedPipe` looked again at
  every tick, so the firewall's and the mixer's four pipe threads each
  kept whichever processor they slept on from stopping its tick (the
  kernel log above named `mpssvc.exe`). A synchronous listen now sleeps on
  the pipe's change event, which a connecting client sets
  (`kernel/um/um_pipe.c`).
