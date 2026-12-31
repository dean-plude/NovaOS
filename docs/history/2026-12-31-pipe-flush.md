## No answer lost on a pipe, and windows as large as they ask to be

- `FlushFileBuffers` on a pipe waits until the other end has read
  everything, as on Windows. It returned at once before, so a server that
  answered, flushed and disconnected could throw its answer away before
  the client had read it: programs then asked the update service and the
  firewall service again, or were told the service was not running.
- `Process32First` and `Process32Next` end the program names they give in
  narrow text. `taskkill /im` did not find a program when the memory it
  used for the name was not clear.
- `SM_CXMAXTRACK` and `SM_CYMAXTRACK` grow with the screen's scale, as the
  screen's own size does. Windows of programs drawn at scale 2 could not be
  larger than half the screen, NovaOS's own apps among them.
- A program that shows a window after a while without one no longer takes
  keys for held that were let go meanwhile: after an Alt+Y at User Account
  Control's prompt the next prompt and the lock screen took no typing.
- A new network's question (may this PC be discoverable?) still waits after
  the cable was pulled or the address renewed: before, the network then
  counted as known and the question was lost.
- A driver always gets the whole of what follows its device's name
  (`\\.\WdmTest\sub`): the kernel read it from a stack buffer that was gone
  already, so an interrupt at that moment changed it (as `wdmtest` saw).
- The Terminal copies whole lines to the serial port (`serial on`), so the
  kernel's own lines no longer land in the middle of a program's line.
- The Terminal opens with 25 rows, a console's usual number, instead of 23:
  it grew to 25 when a program first drew on the whole screen, which could
  come between the program's measuring the screen and drawing.
