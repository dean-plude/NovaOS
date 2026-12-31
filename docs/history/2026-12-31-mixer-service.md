## The mixer is a service

- What programs play was mixed by the kernel, which also held their
  streams, converted between sample rates and remembered the volumes.
  `audiodg.exe`, Windows Audio, does that now. The kernel has the sound
  cards' rings and tells the service where each one is.
- A program's stream is memory it shares with the service: queueing sound
  and asking where it is are no system calls any more
  (`userland/include/novasound.h`). `winmm`, `mmdevapi`, `dsound` and
  `xaudio2` play as before, through `ntdll.dll`'s `NovaAudio*`.
- If the service ends, the devices fall silent, `services.exe` starts it
  again, and the programs' sound goes on where it stopped.
