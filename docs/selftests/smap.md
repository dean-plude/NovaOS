# SMAP self-test

`tests/selftest/core/027-smap.py` checks that the processor enables SMEP and
SMAP and that `sectest` can still exercise the system's user-memory paths.
The kernel logs each remaining direct access to a user page once, with its
call stack, and retries it during this migration stage.
