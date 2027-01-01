/*
 * novaconhost.h — novacon.dll: what programs draw on a console, as a
 * terminal draws it, and a terminal's keys, for whoever shows the console
 * (kernel32's CreatePseudoConsole and NovaOS's Terminal)
 *
 * It keeps the console's screen buffers and answers the programs' calls on
 * them, on a thread of its own.  Plain C (no windows.h); any thread may
 * make these calls.
 */
#pragma once

#ifndef NOVACON_API
#define NOVACON_API
#endif

typedef struct ConHost ConHost;
/* The host of @console (CON_PSEUDO_CREATE's handle, still the caller's)
 * until ConHostEnd.  @crlf: programs' line feeds as CR LF, for a terminal
 * that does not return the carriage itself.  NULL: out of memory */
NOVACON_API ConHost *ConHostNew(void *console, int cols, int rows, int crlf);
NOVACON_API void     ConHostEnd(ConHost *h);
/* An event, signaled while there is output to read and after its end */
NOVACON_API void    *ConHostOutput(ConHost *h);
/* Output, UTF-8 and VT sequences: how many bytes.  0: none for now, -1:
 * none any more */
NOVACON_API int      ConHostRead(ConHost *h, char *buf, int cap);
/* What a terminal sends for keys, echoed while the program reads lines */
NOVACON_API void     ConHostInput(ConHost *h, const char *data, int len);
/* A new size (@redraw: the screen is drawn again): an NTSTATUS */
NOVACON_API long     ConHostResize(ConHost *h, int cols, int rows, int redraw);
/* The cursor's height in percent | 0x100 if it shows */
NOVACON_API unsigned ConHostCursor(ConHost *h);
