# Compositor suspension during UAC

A consent prompt revokes the compositor's ordinary authority before any protected frame is drawn. The kernel invalidates its control epoch, releases the presenter generation and display exports, and uses its native protected desktop. A healthy compositor with a previously accepted scene can remain resident for the same signed-in session. During consent, its only admitted control request is a wait with the retired epoch. That wait returns no data and sleeps outside the desktop lock.

When the ordinary desktop returns, the same enrolled process can receive a control-only rejoin challenge through that wait. The process must acknowledge the new epoch and challenge sequence before any ordinary broker operation resumes. The kernel rejects stale epochs and challenges from any other process. A second prompt can revoke an outstanding challenge before it is acknowledged. Logon, account switches, process death, underlying hard unavailability, and an expired watchdog retire the process through the existing path. A failed rejoin eventually reaches the watchdog and cold restart.

An ordinary same-mode consent cycle keeps the compositor image and its already allocated frame and wallpaper buffers in memory. The elevated program may continue as soon as consent is answered. Its startup does not race a replacement compositor image load caused by consent.
