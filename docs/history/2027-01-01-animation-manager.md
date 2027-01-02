## The Windows Animation Manager

`uianimation.dll` is new: the Windows Animation Manager that Paint.NET and
other programs move their windows' parts with. Its manager keeps animation
variables and the storyboards that move them. It lays a storyboard's
transitions out on keyframes (its start, an offset from another keyframe,
the end of a transition), holds variables, repeats a part, and lets a
storyboard take a variable over from another where it is. Its transition
library makes the standard transitions (instantaneous, constant, discrete,
linear, sinusoidal, accelerate-decelerate, reversal, cubic, smooth stop and
parabolic), and its transition factory makes one from a program's own
interpolator. Its timer tells the time and, given the manager as its update
handler, updates it about 60 times a second while it is busy. Update calls
the variables' change handlers and the manager's event handler. There are
no priority comparisons, so scheduling always succeeds, and no version 2
interfaces yet. `animtest` checks it, 64- and 32-bit.

Paint.NET 5.1 makes an animation manager when it starts and stopped there
before this (`REGDB_E_CLASSNOTREG`). It now goes on to ask Direct2D for an
`ID2D1Factory7`, which NovaOS's Direct2D doesn't have yet (it has
`ID2D1Factory1` and no effects), so it isn't in the App Store yet. The app
corpus can now print a program's own log files when its test fails
(`App(logs=[...])`), which is how Paint.NET's crash log said so.
