## A held-up machine no longer repeats a typed key

A USB keyboard doesn't repeat keys itself. NovaOS repeats a held key
once it has been down for half a second, as Windows does, and it learns
that a key was let go only when it polls the keyboard. If nothing polled
for half a second, because the poll thread didn't run or the whole
machine was held up, a key let go long before still counted as held, and
it repeated. In CI, where a busy host holds up the virtual machine, this
doubled a typed letter (`NovaRegFileTeest`), or ran an empty command
line after an Enter, and every later step of the core tests was then a
step out.

Time in which nothing polled no longer counts towards the half second.
A key that really is held still repeats after half a second of polling.
