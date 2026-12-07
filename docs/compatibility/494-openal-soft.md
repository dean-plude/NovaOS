program: **OpenAL Soft 1.23.1** (App Store, Runtimes)
kind: runtime
rating: Gold
works: The App Store installs it as `OpenAL32.dll` in System32 and SysWOW64; 64- and 32-bit programs open the default device and play a sound to its end, mixed by OpenAL Soft and heard in NovaOS's sound output
problems: Checked with `soundtest openal` only, not yet with a game that uses OpenAL
checked: nightly corpus ([`096-openal-soft.py`](../tests/appcorpus/096-openal-soft.py))
