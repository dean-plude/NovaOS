## A service that ends right after it starts did start

- `StartService` looks every 50 ms whether the service has connected to
  the control manager. One that connected and ended between two looks was
  reported as never started (error 1053), and its failure actions stopped
  there. It counts as started now, and its failure actions go on.
- `svctest` starts one that ends at once, five times.
- The kernel log's line on a processor that never rests counts clock
  ticks, not every time the processor went idle, so it no longer appears
  when a processor is only busy for a moment.
