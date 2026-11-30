# Settings Sound viewport

Settings Sound shares its device-row, slider, and empty-list drawing with a pure GDI painter. The native input adapter keeps the original slider hit area and uses the live audio device identifiers for volume and default-device changes.

The 2,448-byte full-page snapshot contains the current navigation and scroll layout and up to eight device rows each for output and input, including rows revealed by scrolling. Each row carries its displayed name, native fixed-point volume, default indicator, and muted indicator. The audio device signatures and identifiers stay in the kernel.

An accepted frame can commit the sampled private device signature, its navigation layout, and the scroll geometry via `SettingsCommitSoundPaint`. The eventual broker route can validate the live page and viewport under the desktop lock before presenting and supply the private signature from that validation.
