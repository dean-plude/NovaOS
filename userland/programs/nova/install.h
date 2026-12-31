/* nova.exe's "install" (install.c).  Plain C: setupapi.h and windows.h do
 * not go together */
#pragma once
int NovaInstall(int argc, char **argv);
