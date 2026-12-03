/* System and About data from the Win32 APIs available to Settings. */
#pragma once

typedef struct GpPath GpPath;
__declspec(dllimport) INT WINAPI GdipCreatePath(INT, GpPath **);
__declspec(dllimport) INT WINAPI GdipDeletePath(GpPath *);
__declspec(dllimport) INT WINAPI GdipAddPathArcI(GpPath *, INT, INT, INT, INT, float, float);
__declspec(dllimport) INT WINAPI GdipClosePathFigure(GpPath *);
__declspec(dllimport) INT WINAPI GdipFillPath(GpGraphics *, GpBrush *, GpPath *);
__declspec(dllimport) BOOL WINAPI GetPhysicallyInstalledSystemMemory(PULONGLONG);

static struct {
    char device[64], processor[128], type[80], release[40], abi[80];
} system_info;
static bool advanced_startup_failed;
static bool reset_confirm;
static HANDLE reset_worker;
static DWORD reset_error;

static void read_system_strings(void)
{
    static const char version_key[] = "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    DWORD length = sizeof(system_info.release);
    if (RegGetValueA(HKEY_LOCAL_MACHINE, version_key, "DisplayVersion", RRF_RT_REG_SZ,
                     NULL, system_info.release, &length) != ERROR_SUCCESS)
        system_info.release[0] = 0;
    length = sizeof(system_info.device);
    WCHAR name[64];
    if (!GetComputerNameW(name, &length) ||
        !WideCharToMultiByte(CP_UTF8, 0, name, -1, system_info.device, sizeof(system_info.device), NULL, NULL))
        strcpy(system_info.device, "This PC");

    length = sizeof(system_info.processor);
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                     "ProcessorNameString", RRF_RT_REG_SZ, NULL,
                     system_info.processor, &length) != ERROR_SUCCESS)
        strcpy(system_info.processor, "Unavailable");

    OSVERSIONINFOA version = {.dwOSVersionInfoSize = sizeof(version)};
    if (GetVersionExA(&version))
        snprintf(system_info.abi, sizeof(system_info.abi), "Nova, Win32 ABI %lu.%lu.%lu",
                 version.dwMajorVersion, version.dwMinorVersion, version.dwBuildNumber);
    else strcpy(system_info.abi, "Nova, NT-style syscalls");

    SYSTEM_INFO native;
    GetNativeSystemInfo(&native);
    switch (native.wProcessorArchitecture) {
    case 9: strcpy(system_info.type, "64-bit operating system, x64 processor"); break;
    case 12: strcpy(system_info.type, "64-bit operating system, ARM64 processor"); break;
    case 0: strcpy(system_info.type, "32-bit operating system, x86 processor"); break;
    default: strcpy(system_info.type, "Architecture unavailable"); break;
    }
}

static void read_system_memory(char text[64])
{
    MEMORYSTATUSEX memory = {.dwLength = sizeof(memory)};
    ULONGLONG installed = 0;
    bool used_known = GlobalMemoryStatusEx(&memory) && memory.ullAvailPhys <= memory.ullTotalPhys;
    if (!GetPhysicallyInstalledSystemMemory(&installed)) installed = memory.ullTotalPhys / 1024;
    if (used_known && installed)
        snprintf(text, 64, "%llu MB (%llu MB in use)", installed / 1024,
                 (memory.ullTotalPhys - memory.ullAvailPhys) / (1024 * 1024));
    else if (installed) snprintf(text, 64, "%llu MB", installed / 1024);
    else strcpy(text, "Unavailable");
}

static void read_system_uptime(char text[40])
{
    ULONGLONG seconds = GetTickCount64() / 1000, hours = seconds / 3600;
    unsigned minutes = (unsigned)(seconds / 60 % 60), remainder = (unsigned)(seconds % 60);
    if (hours) snprintf(text, 40, "%lluh %02um %02us", hours, minutes, remainder);
    else snprintf(text, 40, "%um %02us", minutes, remainder);
}

static void system_art(GdiRect r)
{
    GdiRoundRect(r, 6, RGB(58, 138, 240), GDI_TRANSPARENT);
    if (!gdiplus) {
        const GdiplusStartupInput input = {.version = 1};
        if (GdiplusStartup(&gdiplus, &input, NULL)) return;
    }
    GpGraphics *graphics = NULL;
    GpPath *path = NULL;
    GpBrush *gradient = NULL;
    RECT area = bounds(r), clip = bounds(active_clip);
    if (!IntersectRect(&clip, &clip, &area) || !IntersectRect(&clip, &clip, &update)) return;
    GpRect box = {area.left, area.top, area.right - area.left, area.bottom - area.top};
    int side = px(12);
    if (!GdipCreateFromHDC(dc, &graphics) &&
        !GdipSetClipRectI(graphics, clip.left, clip.top, clip.right - clip.left, clip.bottom - clip.top, GDIP_CLIP_REPLACE) &&
        !GdipCreatePath(GDIP_FILL_ALTERNATE, &path) &&
        !GdipAddPathArcI(path, area.right - side, area.top, side, side, 270, 90) &&
        !GdipAddPathArcI(path, area.right - side, area.bottom - side, side, side, 0, 90) &&
        !GdipAddPathArcI(path, area.left, area.bottom - side, side, side, 90, 90) &&
        !GdipAddPathArcI(path, area.left, area.top, side, side, 180, 90) && !GdipClosePathFigure(path) &&
        !GdipCreateLineBrushFromRectI(&box, 0xff3a8af0, 0xff2ac8c8, GDIP_LINEAR_VERTICAL, GDIP_WRAP_TILE, &gradient))
        GdipFillPath(graphics, gradient, path);
    if (gradient) GdipDeleteBrush(gradient);
    if (path) GdipDeletePath(path);
    if (graphics) GdipDeleteGraphics(graphics);
}

static void system_value(int x, int y, int w, const char *label, const char *value)
{
    GdiRoundRect(SETTINGS_RECT(x, y, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
    int label_width = GdiTextW(label);
    GdiTextT(x + 16, y + 14, label, UI_TEXT);
    int left = x + label_width + 32;
    if (left < x + w - 16)
        settings_draw_column(SETTINGS_RECT(left, y + 14, x + w - 16 - left, 22), value, UI_TEXT2, DT_RIGHT);
}

static void recovery_button(GdiRect button, const char *label, bool enabled)
{
    GdiRoundRect(button, 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundBorderAlpha(button, 6, GDI_WHITE, 18);
    GdiTextCenter(button.x, button.y + (button.h - GDI_FONT_H) / 2, button.w, label, enabled ? UI_TEXT : UI_TEXT3);
}

static void poll_reset(void)
{
    if (!reset_worker || WaitForSingleObject(reset_worker, 0) == WAIT_TIMEOUT) return;
    if (!GetExitCodeProcess(reset_worker, &reset_error)) reset_error = GetLastError();
    CloseHandle(reset_worker);
    reset_worker = NULL;
}

static void system_recovery_row(int x, int y, int w, GdiRect button,
                                const char *label, const char *description, const char *action, bool enabled)
{
    GdiRoundRect(SETTINGS_RECT(x, y, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(x + 16, y + 14, label, UI_TEXT);
    int detail = x + 32 + GdiTextW(label);
    if (detail + GdiTextW(description) < button.x - 8)
        GdiTextT(detail, y + 14, description, UI_TEXT2);
    recovery_button(button, action, enabled);
}

static void paint_system(int x, int y, int w)
{
    char memory[64], uptime[40], version[80];
    read_system_memory(memory);
    read_system_uptime(uptime);
    if (system_info.release[0]) snprintf(version, sizeof(version), "NovaOS %s  -  desktop", system_info.release);
    else strcpy(version, "NovaOS desktop");
    GdiRoundRect(SETTINGS_RECT(x, y, w, 96), 8, UI_CARD, GDI_TRANSPARENT);
    system_art(SETTINGS_RECT(x + 20, y + 20, 88, 56));
    GdiTextLarge(x + 128, y + 20, system_info.device, UI_TEXT);
    GdiTextT(x + 128, y + 54, version, UI_TEXT2);
    system_value(x, y + 112, w, "Processor", system_info.processor);
    system_value(x, y + 162, w, "Installed memory", memory);
    system_value(x, y + 212, w, "System type", system_info.type);
    system_value(x, y + 262, w, "Uptime", uptime);

    int recovery = y + SETTINGS_REC_DY;
    GdiTextT(x, recovery, "Recovery", UI_TEXT);
    GdiRect reset = r_rec_reset(x, y, w);
    if (reset_confirm) {
        GdiRect cancel = r_rec_cancel(x, y, w);
        system_recovery_row(x, recovery + 28, w, cancel, "Reset this PC?",
                            "Apps and settings are removed; your files and accounts stay.", "Cancel", true);
        GdiRoundRect(reset, 6, UI_ACCENT, GDI_TRANSPARENT);
        GdiTextCenter(reset.x, reset.y + (reset.h - GDI_FONT_H) / 2, reset.w, "Reset", RGB(0, 0, 0));
    } else {
        system_recovery_row(x, recovery + 28, w, reset, "Reset this PC",
                            "Remove apps and settings, keep your files", "Reset PC", !reset_worker);
    }
    system_recovery_row(x, recovery + 78, w, r_rec_restart(x, y, w),
                        "Advanced startup", "Restart into safe mode, startup repair or the previous version",
                        "Restart now", true);
    if (advanced_startup_failed)
        GdiTextT(x, recovery + 132, "Advanced startup could not be scheduled.", UI_TEXT2);
    else if (reset_error && reset_error != ERROR_CANCELLED)
        GdiTextT(x, recovery + 132, reset_error == ERROR_NOT_SUPPORTED
                 ? "Drive C: is not kept on a disk: there is nothing to reset."
                 : "Reset this PC could not be scheduled.", UI_TEXT2);
}

static void paint_about(int x, int y, int w)
{
    char version[96];
    if (system_info.release[0])
        snprintf(version, sizeof(version), "Version %s  -  a Windows-compatible OS research project", system_info.release);
    else strcpy(version, "A Windows-compatible OS research project");
    GdiTextLarge(x, y, "NovaOS", UI_TEXT);
    GdiTextT(x, y + 40, version, UI_TEXT2);
    system_value(x, y + 74, w, "Kernel", system_info.abi);
    system_value(x, y + 124, w, "Desktop", "Nova desktop and Win32 window manager");
    system_value(x, y + 174, w, "UI font", "Inter 4.1 (SIL OFL 1.1)");
    system_value(x, y + 224, w, "Monospace font", "Cascadia Mono (SIL OFL 1.1)");
}

static void system_click(HWND window, const SettingsFrame *frame, int x, int y)
{
    int top = frame->py - content_scroll;
    if (reset_confirm && inside(r_rec_cancel(frame->px, top, frame->pw), x, y)) {
        reset_confirm = false;
        return;
    }
    if (inside(r_rec_reset(frame->px, top, frame->pw), x, y)) {
        if (reset_worker) return;
        reset_confirm = !reset_confirm;
        reset_error = ERROR_SUCCESS;
        if (reset_confirm) return;
        WCHAR image[MAX_PATH];
        DWORD length = GetModuleFileNameW(NULL, image, MAX_PATH);
        if (!length || length >= MAX_PATH) { reset_error = ERROR_FILE_NOT_FOUND; return; }
        SHELLEXECUTEINFOW launch = {
            .cbSize = sizeof(launch), .fMask = SEE_MASK_NOCLOSEPROCESS, .hwnd = window,
            .lpVerb = L"runas", .lpFile = image, .lpParameters = L"--reset-keep-files", .nShow = SW_HIDE,
        };
        if (ShellExecuteExW(&launch)) {
            reset_worker = launch.hProcess;
            if (!reset_worker) reset_error = ERROR_INVALID_HANDLE;
        }
        else reset_error = GetLastError();
        return;
    }
    if (!inside(r_rec_restart(frame->px, top, frame->pw), x, y)) return;
    reset_confirm = false;
    if (MessageBoxW(window, L"Restart now and open Advanced startup? Save your work before restarting.",
                    L"Advanced startup", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES)
        advanced_startup_failed = InitiateShutdownW(NULL, NULL, 0,
                                    SHUTDOWN_RESTART | SHUTDOWN_RESTART_BOOTOPTIONS, 0) != ERROR_SUCCESS;
}
