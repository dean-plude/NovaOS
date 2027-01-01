## A console's screen belongs to the program that shows it

- The screen buffers of a console (`GetConsoleScreenBufferInfo`,
  `ReadConsoleOutput`, `CreateConsoleScreenBuffer` and the rest) are kept by
  its host, the Terminal or whichever program called `CreatePseudoConsole`,
  in the new `novacon.dll`. The kernel passes on what programs write and
  ask, and libvterm is no longer part of it.
- `novacon.dll` also turns what a terminal sends for keys into key records,
  and echoes and edits the line while a program reads one.
- A program resizing its pseudo console no longer waits for its own reading
  of the output.
- When a pseudo console's host stops reading its output, programs on the
  console go on instead of waiting for it.
