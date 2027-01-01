/*
 * novahidpad.h — every game controller, for DirectInput and winmm
 *
 * An Xbox controller is in a slot of the kernel's (novapad.h); a HID game
 * pad or joystick is a collection of the HID class driver, which hidpad.c
 * opens and reads as any program may, as Windows' DirectInput does through
 * hid.dll.  Slots 0 to NOVA_PAD_SLOTS - 1 here are the kernel's and those
 * after them this process's, one for each HID controller it has found: a
 * controller that goes leaves its slot empty and gets it back when it is
 * plugged in again.  Any thread may call these.
 */
#pragma once
#include <novapad.h>

#define HIDPAD_MAX 8
#define PADS_MAX   (NOVA_PAD_SLOTS + HIDPAD_MAX)

/* bit n: slot n holds a controller */
DWORD PadsPresent(void);
/* What slot @slot's controller is, and its state now; FALSE when the slot
 * is empty */
BOOL PadsInfo(int slot, NovaPadInfo *i);
BOOL PadsState(int slot, NovaPadState *st);
