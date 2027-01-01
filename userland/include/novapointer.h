/*
 * novapointer.h — the system pointers (IDC_* / OCR_* shapes), drawn from
 * outlines so they are sharp at every display scale (user32/pointers.c)
 *
 * dwm.exe draws each once for the kernel, which shows them (novadwm.h's
 * DWM_POINTER); programs that ask for a pointer's image (LoadCursor,
 * GetIconInfo) get the same outlines.  Plain C: the kernel includes this
 * too.
 */
#pragma once

/* Windows' OCR_* numbers, the same as IDC_* */
#define OCR_NORMAL      32512
#define OCR_IBEAM       32513
#define OCR_WAIT        32514
#define OCR_CROSS       32515
#define OCR_UP          32516
#define OCR_SIZE        32640       /* obsolete: SIZEALL */
#define OCR_ICON        32641       /* obsolete: the arrow */
#define OCR_SIZENWSE    32642
#define OCR_SIZENESW    32643
#define OCR_SIZEWE      32644
#define OCR_SIZENS      32645
#define OCR_SIZEALL     32646
#define OCR_NO          32648
#define OCR_HAND        32649
#define OCR_APPSTARTING 32650
#define OCR_HELP        32651
#define OCR_PIN         32671
#define OCR_PERSON      32672

/* Every shape fits a box of NOVA_POINTER_BOX logical pixels a side */
#define NOVA_POINTER_BOX    32
/* Animated shapes (the busy ring) have this many phases per turn */
#define NOVA_POINTER_PHASES 64

/* The @i-th shape's number, 0 past the last; *@phases: how many it has */
int NovaPointerAt(int i, int *phases);
/* The shape that @id shows (OCR_SIZE is OCR_SIZEALL), 0: none */
int NovaPointerCanon(int id);
/* Draws pointer @id into @argb: NOVA_POINTER_BOX * @scale pixels a side,
 * 0xAARRGGBB, not premultiplied.  @phase turns the busy ring; @shadow adds
 * the soft drop shadow it has on the screen.  The hot spot, in pixels of
 * @argb, goes to *@hx, *@hy. */
void NovaPointerDraw(int id, int scale, int phase, int shadow, unsigned *argb, int *hx, int *hy);
