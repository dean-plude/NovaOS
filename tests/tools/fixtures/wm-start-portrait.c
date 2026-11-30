#include <windows.h>
#include <stdio.h>

int main(void)
{
    LPCWSTR path = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AccountPicture\\Users\\S-1-5-21-1000-2000-3000-1001";
    const WCHAR image[] = L"C:\\Pictures\\Sunset.png";
    HKEY key;
    LSTATUS status = RegCreateKeyExW(HKEY_LOCAL_MACHINE, path, 0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL);
    if (status == ERROR_SUCCESS) {
        status = RegSetValueExW(key, L"Image192", 0, REG_SZ, (const BYTE *)image, sizeof(image));
        RegCloseKey(key);
    }
    printf("portrait registry result: %ld\n", status);
    return status ? 1 : 0;
}
