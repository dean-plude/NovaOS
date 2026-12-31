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
- A program that plays right after the sign-in waits until the services have
  been started (up to half a minute) instead of finding no sound device.
  Windows Audio, Wi-Fi sign-in, the firewall and the updater start before
  the other services now, and the event `SC_AutoStartComplete` says when all
  are started, as on Windows.
- `NtCreateFile` opens a named pipe as `\??\pipe\NAME` too, not only as
  `\Device\NamedPipe\NAME`.
- NovaOS started from the disc or the USB stick runs those four services
  too. It ran none, so since they left the kernel the live system could not
  join a Wi-Fi network that uses WPA3 or 802.1X.
- A program's windows are gone before whoever waits for it learns that it
  ended, as on Windows. They went a moment later, and a key typed in the
  Terminal in that moment was lost.
