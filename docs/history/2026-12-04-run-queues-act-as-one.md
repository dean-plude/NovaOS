## Run queues act as one: the prioritytest foreground-boost flake

`prioritytest x64` failed now and then in the core self-tests (main runs
1574 and 1579, then 1680): with a background process's busy priority-10
thread on every CPU, that process's woken priority-9 thread ran after
33 ms, where it must wait for the balance set (seconds).

Each CPU picked the next thread from its own queue only, and took work
from another CPU's only when its own was empty.  So when one busy
thread ended up queued on another CPU (behind a preemption there, or
switched out holding a handle-slot lock the other busy thread spun for
and then yielded on), the priority-9 thread queued here ran at once
while a priority-10 thread waited elsewhere.

The scheduler now treats the queues as one, as Windows' shared ready
queue does: a CPU about to switch takes a thread from another CPU's
queue first when it outranks the best one in its own (and, when the
running thread only gives way, a yield or its slice over, when it is of
that thread's priority or above).  Each queue keeps the priority of its
first thread another CPU may take as a hint, so the others look at it
without taking its lock.  The test is unchanged.
