## A plan for a small kernel

The window manager, the built-in apps and many services run inside the
kernel, so a fault in Calendar stops the machine.
[A small kernel and separate parts](design/small-kernel.md) maps what is
in there, with sizes and callers, says what leaves, what stays and why,
defines the four ways a part connects (app, service, desktop host, driver
host) and gives the order. Calendar is first.
