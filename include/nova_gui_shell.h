#pragma once

/* Private USER32-to-GUI-broker dispatch for the canonical shell HWND APIs. */
#define NOVA_GUI_CTL_SHELL_WINDOW 64
#define NOVA_GUI_SHELL_GET 0
#define NOVA_GUI_SHELL_SET 1
#define NOVA_GUI_SHELL_ADD_DESKTOP 2
/* GuiCreate.flags. USER asks for mode-change capacity before first show. */
#define NOVA_GUI_DESKTOP_BACKING 0x100
