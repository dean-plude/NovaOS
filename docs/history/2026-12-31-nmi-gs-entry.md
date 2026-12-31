## An NMI on the first instruction of a fault no longer stops sleep

Going to sleep stops the other CPUs with an NMI. When that NMI arrived on
the very first instruction of another interrupt's entry, before it had
switched GS from the program's to the kernel's, the NMI handler took it
for a broken `swapgs` pairing (`GS MISMATCH`), halted that CPU and sleep
failed ("0 of 1 CPUs stopped"). The user-mode Terminal's page faults made
it likely in the network tests' `sleep e1000e`.

- NMI, machine check, debug trap and double fault now look at the GS base
  itself on entry from ring 0, swap to the kernel's if it is a program's,
  and swap back before returning (`kernel/arch/x86_64/isr_stubs.asm`).
- Other interrupts still report a real mismatch.
