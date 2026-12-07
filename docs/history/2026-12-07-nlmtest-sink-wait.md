## nlmtest waits for a network-events callback in flight

The Network List Manager's watcher thread calls each `INetworkEvents`
sink holding a reference of its own and lets go of it once the whole
round of events has been told. `nlmtest`'s sink sets its event from
inside the callback, so the test thread could wake, `Unadvise` and check
the sink's count while the watcher still held that reference. Since the
scheduler gives a real wake-up its boost (the balance-set change the
same day), the woken test thread runs ahead of the watcher more often,
and "the sink let go" failed on main (nlmtest x86, e1000e). As on
Windows, a call already in flight may still hold the sink for a moment
after `Unadvise`; the test now waits up to a second for it to let go.
