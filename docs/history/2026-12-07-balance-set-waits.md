## The balance set boosts only threads that really starve

A thread waiting on an event or another object looks again every 100 ms
(wait_objects): each recheck put it in a run queue, and behind busier
threads of higher priority it waited there. After 3 s the balance set
counted it as starving and raised it to 15. The boost was meant to last
one quantum, but it only wore off at a tick that found the thread
running. A thread that runs a moment between waits kept priority 15 for
good, ahead of every busy thread up to 15. On Windows such a thread is
still waiting and is never boosted. Two changes:

- **A balance-set boost ends when the thread waits.** It is one turn on
  the processor for a starved thread, and a thread that waits has had it.
- **A real wake-up of a thread queued by its recheck** (or by a timeout
  that came as it was signaled) and not yet run counts as the moment it
  became ready. It gets that wake's boost, and the balance set's 3 s
  start then, not at the recheck.

`prioritytest`'s check that a background process's woken NORMAL thread
waits behind its busy priority-10 threads failed now and then: that
thread answered within 42 to 92 ms instead of waiting for the balance
set.
