## OpenAL Soft installs where games look for it

The App Store's OpenAL Soft runtime unpacked its archive into
`C:\Programs\OpenAL` and then looked for `C:\Windows\System32\OpenAL32.dll`,
which nothing had put there, so the install failed. The Store now unpacks
only its two `soft_oal.dll` files and installs them as `OpenAL32.dll`:
the 64-bit one in System32 and the 32-bit one (`bin\Win32`) in SysWOW64,
where a game's own OpenAL installer puts them. The Store now treats a
`Win32` folder in an archive as 32-bit, like `x86`.

- `soundtest openal [HZ] [MS]` loads `OpenAL32.dll` the way games do,
  opens the default device and plays a sine on one source to its end.
- The nightly corpus (`tests/appcorpus/096-openal-soft.py`) installs
  OpenAL Soft with the Store's button, then has the 64- and 32-bit
  soundtest play a 440 Hz tone through it. The tone must be in the sound
  NovaOS played.
