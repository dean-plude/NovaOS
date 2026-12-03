#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* Give the writer stdout without creating a Terminal window on its output. */
int main(void)
{
    SECURITY_ATTRIBUTES inherit = {.nLength = sizeof(inherit), .bInheritHandle = TRUE};
    HANDLE reader, writer;
    if (!CreatePipe(&reader, &writer, &inherit, 0)) return 1;
    SetHandleInformation(reader, HANDLE_FLAG_INHERIT, 0);
    HANDLE input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ, &inherit, OPEN_EXISTING, 0, NULL);
    STARTUPINFOW startup = {
        .cb = sizeof(startup), .dwFlags = STARTF_USESTDHANDLES,
        .hStdInput = input, .hStdOutput = writer, .hStdError = writer,
    };
    WCHAR command[] = L"C:\\Tests\\glwriter.exe writer";
    PROCESS_INFORMATION child;
    BOOL started = input != INVALID_HANDLE_VALUE &&
                   CreateProcessW(NULL, command, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &startup, &child);
    CloseHandle(writer);
    if (input != INVALID_HANDLE_VALUE) CloseHandle(input);
    if (!started) { CloseHandle(reader); return 1; }
    CloseHandle(child.hThread);

    char line[220];
    DWORD count, status = 1;
    while (ReadFile(reader, line, sizeof(line) - 1, &count, NULL) && count) {
        line[count] = 0;
        OutputDebugStringA(line);
    }
    CloseHandle(reader);
    if (WaitForSingleObject(child.hProcess, 10000) == WAIT_OBJECT_0)
        GetExitCodeProcess(child.hProcess, &status);
    CloseHandle(child.hProcess);
    return (int)status;
}
