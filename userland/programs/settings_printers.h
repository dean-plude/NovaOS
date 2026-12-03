/* Printers goes through the Win32 spooler API. */
#pragma once

LPWSTR *WINAPI CommandLineToArgvW(LPCWSTR command, int *count);

#define SETTINGS_PRINTER_BUTTON(rect, label, primary) printer_button(rect, label, primary)
#define SETTINGS_PRINTER_ERROR RGB(224, 96, 96)

static void printer_button(GdiRect rect, const char *label, bool primary)
{
    if (!primary) { recovery_button(rect, label, true); return; }
    GdiRoundRect(rect, 6, UI_ACCENT, GDI_TRANSPARENT);
    GdiTextCenter(rect.x, rect.y + (rect.h - GDI_FONT_H) / 2, rect.w, label, RGB(0, 0, 0));
}

#include "../../kernel/apps/settings_printers.inc"
#undef SETTINGS_PRINTER_BUTTON
#undef SETTINGS_PRINTER_ERROR

static NovaWmSettingsPrinterInfo printers;
static WCHAR printer_names[NOVA_WM_SETTINGS_PRINTER_ROWS][MAX_PATH];
static HANDLE printer_worker;

static PRINTER_INFO_2W *printer_list(DWORD *count)
{
    DWORD flags = PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS;
    DWORD bytes = 0;
    *count = 0;
    if (EnumPrintersW(flags, NULL, 2, NULL, 0, &bytes, count) || !bytes) return NULL;
    PRINTER_INFO_2W *list = HeapAlloc(GetProcessHeap(), 0, bytes);
    if (!list) return NULL;
    if (!EnumPrintersW(flags, NULL, 2, (BYTE *)list, bytes, &bytes, count)) {
        HeapFree(GetProcessHeap(), 0, list);
        *count = 0;
        return NULL;
    }
    return list;
}

static void printer_text(LPCWSTR text, char *out, unsigned capacity)
{
    out[0] = 0;
    if (text) WideCharToMultiByte(CP_UTF8, 0, text, -1, out, capacity, NULL, NULL);
}

static void refresh_printers(void)
{
    DWORD count;
    PRINTER_INFO_2W *list = printer_list(&count);
    printers.count = count > NOVA_WM_SETTINGS_PRINTER_MAX ? NOVA_WM_SETTINGS_PRINTER_MAX : count;
    if (!list) return;
    WCHAR current[MAX_PATH] = L"";
    DWORD capacity = MAX_PATH;
    GetDefaultPrinterW(current, &capacity);
    if (count > NOVA_WM_SETTINGS_PRINTER_ROWS)
        snprintf(printers.more, sizeof(printers.more), "and %lu more", count - NOVA_WM_SETTINGS_PRINTER_ROWS);
    for (DWORD i = 0; i < count && i < NOVA_WM_SETTINGS_PRINTER_ROWS; ++i) {
        const PRINTER_INFO_2W *item = &list[i];
        NovaWmSettingsPrinterRow *row = &printers.rows[i];
        lstrcpynW(printer_names[i], item->pPrinterName, MAX_PATH);
        row->primary = !lstrcmpiW(current, item->pPrinterName);
        printer_text(item->pPrinterName, row->name, sizeof(row->name));
        char where[220];
        LPCWSTR location = item->pLocation;
        if ((!location || !*location) && item->pPortName && lstrcmpiW(item->pPortName, L"PORTPROMPT:"))
            location = item->pPortName;
        printer_text(location, where, sizeof(where));
        const char *status = item->Status & PRINTER_STATUS_INITIALIZING ? "Setting up..." :
                             item->Status & PRINTER_STATUS_OFFLINE ? "Offline" :
                             item->Status & PRINTER_STATUS_PAUSED ? "Paused" : "Ready";
        snprintf(row->status, sizeof(row->status), "%s%s%s%s", row->primary ? "Default  -  " : "",
                 status, where[0] ? "  -  " : "", where);
    }
    HeapFree(GetProcessHeap(), 0, list);
}

static bool printer_url(const char *address, char url[200], char host[96])
{
    if (!*address) { strcpy(printers.error, "Type the printer's address."); return false; }
    const char *scheme = strstr(address, "://");
    if (scheme && strnicmp(address, "ipp://", 6) && strnicmp(address, "ipps://", 7) &&
        strnicmp(address, "http://", 7) && strnicmp(address, "https://", 8)) {
        strcpy(printers.error, "The address must start with ipp://, ipps://, http:// or https://.");
        return false;
    }
    int length = snprintf(url, 200, scheme ? "%s" : strchr(address, '/') ? "ipp://%s" : "ipp://%s/ipp/print", address);
    if (length < 0 || length >= 200) return false;
    for (const char *p = url; *p; ++p) {
        if (*p > ' ' && *p <= '~' && *p != '\\' && *p != ',' && *p != '"') continue;
        strcpy(printers.error, "The address cannot have spaces, commas or backslashes.");
        return false;
    }
    LPCSTR start = strstr(url, "://") + 3;
    LPCSTR tail = start;
    while (*tail && *tail != '/' && *tail != ':' && tail - start < 95) ++tail;
    if (start == tail) { strcpy(printers.error, "The address has no host name."); return false; }
    memcpy(host, start, (size_t)(tail - start));
    host[tail - start] = 0;
    return true;
}

static bool printer_exists(LPCWSTR port)
{
    DWORD count;
    PRINTER_INFO_2W *list = printer_list(&count);
    bool found = false;
    for (DWORD i = 0; i < count && !found; ++i)
        if (list[i].pPortName && !lstrcmpiW(port, list[i].pPortName)) found = true;
    if (list) HeapFree(GetProcessHeap(), 0, list);
    return found;
}

static DWORD add_printer(const char *input)
{
    char url[200], host[96];
    if (!printer_url(input, url, host)) return ERROR_INVALID_PARAMETER;
    WCHAR address[200];
    if (!MultiByteToWideChar(CP_UTF8, 0, url, -1, address, 200)) return ERROR_INVALID_PARAMETER;
    for (int i = 1; i <= 9; ++i) {
        if (printer_exists(address)) return ERROR_ALREADY_EXISTS;
        char label[128];
        if (i == 1) snprintf(label, sizeof(label), "Printer at %s", host);
        else snprintf(label, sizeof(label), "Printer at %s (%d)", host, i);
        WCHAR name[128];
        if (!MultiByteToWideChar(CP_UTF8, 0, label, -1, name, 128)) return ERROR_INVALID_PARAMETER;
        PRINTER_INFO_2W info = {.pPrinterName = name, .pPortName = address, .pDriverName = L"Microsoft IPP Class Driver",
                               .pPrintProcessor = L"winprint", .pDatatype = L"RAW", .Attributes = PRINTER_ATTRIBUTE_NETWORK,
                               .Priority = 1};
        HANDLE printer = AddPrinterW(NULL, 2, (BYTE *)&info);
        if (printer) { ClosePrinter(printer); return ERROR_SUCCESS; }
        DWORD error = GetLastError();
        if (error != ERROR_PRINTER_ALREADY_EXISTS) return error;
    }
    return ERROR_PRINTER_ALREADY_EXISTS;
}

static DWORD remove_printer(void)
{
    int count;
    LPWSTR *args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args || count != 3) { if (args) LocalFree(args); return ERROR_INVALID_PARAMETER; }
    HANDLE printer = NULL;
    PRINTER_DEFAULTSW attributes = {.DesiredAccess = PRINTER_ACCESS_ADMINISTER};
    DWORD error = OpenPrinterW(args[2], &printer, &attributes) && DeletePrinter(printer)
                ? ERROR_SUCCESS : GetLastError();
    if (printer) ClosePrinter(printer);
    LocalFree(args);
    return error;
}

static void printer_request(HWND w, LPCWSTR operation, LPCWSTR input)
{
    WCHAR path[MAX_PATH], args[2 * MAX_PATH + 24];
    DWORD length = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (printer_worker || !length || length >= MAX_PATH) return;
    lstrcpyW(args, operation);
    lstrcatW(args, L" \"");
    WCHAR *out = args + lstrlenW(args);
    for (LPCWSTR p = input; ; ) {
        LPCWSTR first = p;
        while (*p == L'\\') ++p;
        for (LPCWSTR slash = first; slash < p; ++slash) {
            *out++ = L'\\';
            if (!*p || *p == L'"') *out++ = L'\\';
        }
        if (!*p) break;
        if (*p == L'"') *out++ = L'\\';
        *out++ = *p++;
    }
    *out++ = L'"';
    *out = 0;
    SHELLEXECUTEINFOW request = {.cbSize = sizeof(request), .fMask = SEE_MASK_NOCLOSEPROCESS, .hwnd = w,
                                .lpVerb = L"runas", .lpFile = path, .lpParameters = args, .nShow = SW_HIDE};
    printers.error[0] = 0;
    if (ShellExecuteExW(&request) && request.hProcess) printer_worker = request.hProcess;
    else if (GetLastError() != ERROR_CANCELLED) strcpy(printers.error, "The printer settings could not be changed.");
}

static void printer_add_clicked(HWND w)
{
    char url[200], host[96];
    printers.error[0] = 0;
    if (!printer_url(printers.address, url, host)) return;
    WCHAR address[200];
    if (MultiByteToWideChar(CP_UTF8, 0, url, -1, address, 200))
        printer_request(w, L"--printer-add", address);
}

static void printer_poll(void)
{
    if (!printer_worker || WaitForSingleObject(printer_worker, 0) == WAIT_TIMEOUT) return;
    DWORD error = ERROR_INVALID_FUNCTION;
    GetExitCodeProcess(printer_worker, &error);
    CloseHandle(printer_worker);
    printer_worker = NULL;
    if (!error) { printers.address[0] = 0; printers.focused = 0; }
    else strcpy(printers.error, error == ERROR_ALREADY_EXISTS ? "That printer is already added." :
                "The printer settings could not be changed.");
}

static void printers_click(HWND w, int left, int top, int width, int x, int y)
{
    if (printer_worker) return;
    int form = SettingsPrinterFormY(top, printers.count);
    printers.focused = inside(SettingsPrinterAddress(left, form, width), x, y);
    if (inside(SettingsPrinterAdd(left, form, width), x, y)) { printer_add_clicked(w); return; }
    for (unsigned i = 0; i < printers.count && i < NOVA_WM_SETTINGS_PRINTER_ROWS; ++i) {
        if (inside(SettingsPrinterRemove(left, top, width, i), x, y)) {
            printer_request(w, L"--printer-remove", printer_names[i]);
            return;
        }
        if (!printers.rows[i].primary && inside(SettingsPrinterDefault(left, top, width, i), x, y)) {
            if (!SetDefaultPrinterW(printer_names[i])) strcpy(printers.error, "The default printer could not be changed.");
            return;
        }
    }
}

static bool printers_char(HWND w, WPARAM key)
{
    if (!printers.focused || printer_worker) return false;
    unsigned length = (unsigned)strlen(printers.address);
    if (key == VK_ESCAPE) printers.focused = 0;
    else if (key == VK_RETURN) printer_add_clicked(w);
    else if (key == VK_BACK && length) printers.address[length - 1] = 0;
    else if (key > ' ' && key < 0x7f && length + 1 < sizeof(printers.address)) {
        printers.address[length] = (char)key;
        printers.address[length + 1] = 0;
    }
    return true;
}
