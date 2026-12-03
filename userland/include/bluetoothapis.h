/* Classic Win32 Bluetooth declarations shared by Settings and bthprops. */
#pragma once

#include <windows.h>

#define BLUETOOTH_MAX_NAME_SIZE 248
#define BLUETOOTH_SERVICE_DISABLE 0
#define BLUETOOTH_SERVICE_ENABLE 1

typedef HANDLE HBLUETOOTH_RADIO_FIND;
typedef HANDLE HBLUETOOTH_DEVICE_FIND;

typedef union _BLUETOOTH_ADDRESS {
    ULONGLONG ullLong;
    BYTE rgBytes[6];
} BLUETOOTH_ADDRESS;

typedef struct _BLUETOOTH_FIND_RADIO_PARAMS {
    DWORD dwSize;
} BLUETOOTH_FIND_RADIO_PARAMS;

typedef struct _BLUETOOTH_RADIO_INFO {
    DWORD dwSize;
    BLUETOOTH_ADDRESS address;
    WCHAR szName[BLUETOOTH_MAX_NAME_SIZE];
    ULONG ulClassofDevice;
    USHORT lmpSubversion, manufacturer;
} BLUETOOTH_RADIO_INFO;

typedef struct _BLUETOOTH_DEVICE_INFO {
    DWORD dwSize;
    BLUETOOTH_ADDRESS Address;
    ULONG ulClassofDevice;
    BOOL fConnected, fRemembered, fAuthenticated;
    SYSTEMTIME stLastSeen, stLastUsed;
    WCHAR szName[BLUETOOTH_MAX_NAME_SIZE];
} BLUETOOTH_DEVICE_INFO;

typedef struct _BLUETOOTH_DEVICE_SEARCH_PARAMS {
    DWORD dwSize;
    BOOL fReturnAuthenticated, fReturnRemembered, fReturnUnknown, fReturnConnected, fIssueInquiry;
    UCHAR cTimeoutMultiplier;
    HANDLE hRadio;
} BLUETOOTH_DEVICE_SEARCH_PARAMS;

typedef enum _BLUETOOTH_AUTHENTICATION_REQUIREMENTS {
    BLUETOOTH_MITM_ProtectionNotRequired = 0,
    BLUETOOTH_MITM_ProtectionRequired,
    BLUETOOTH_MITM_ProtectionNotRequiredBonding,
    BLUETOOTH_MITM_ProtectionRequiredBonding,
    BLUETOOTH_MITM_ProtectionNotRequiredGeneralBonding,
    BLUETOOTH_MITM_ProtectionRequiredGeneralBonding,
    BLUETOOTH_MITM_ProtectionNotDefined = 0xff,
} BLUETOOTH_AUTHENTICATION_REQUIREMENTS;

typedef struct _BLUETOOTH_OOB_DATA_INFO {
    UCHAR C[16], R[16];
} BLUETOOTH_OOB_DATA_INFO;

#ifdef NOVA_BTHPROPS_BUILD
#define BTHAPI __declspec(dllexport)
#else
#define BTHAPI __declspec(dllimport)
#endif

BTHAPI HBLUETOOTH_RADIO_FIND WINAPI BluetoothFindFirstRadio(const BLUETOOTH_FIND_RADIO_PARAMS *, HANDLE *);
BTHAPI BOOL WINAPI BluetoothFindNextRadio(HBLUETOOTH_RADIO_FIND, HANDLE *);
BTHAPI BOOL WINAPI BluetoothFindRadioClose(HBLUETOOTH_RADIO_FIND);
BTHAPI DWORD WINAPI BluetoothGetRadioInfo(HANDLE, BLUETOOTH_RADIO_INFO *);
BTHAPI BOOL WINAPI BluetoothIsDiscoverable(HANDLE);
BTHAPI BOOL WINAPI BluetoothIsConnectable(HANDLE);
BTHAPI BOOL WINAPI BluetoothEnableDiscovery(HANDLE, BOOL);
BTHAPI BOOL WINAPI BluetoothEnableIncomingConnections(HANDLE, BOOL);
BTHAPI HBLUETOOTH_DEVICE_FIND WINAPI BluetoothFindFirstDevice(const BLUETOOTH_DEVICE_SEARCH_PARAMS *,
                                                            BLUETOOTH_DEVICE_INFO *);
BTHAPI BOOL WINAPI BluetoothFindNextDevice(HBLUETOOTH_DEVICE_FIND, BLUETOOTH_DEVICE_INFO *);
BTHAPI BOOL WINAPI BluetoothFindDeviceClose(HBLUETOOTH_DEVICE_FIND);
BTHAPI DWORD WINAPI BluetoothGetDeviceInfo(HANDLE, BLUETOOTH_DEVICE_INFO *);
BTHAPI DWORD WINAPI BluetoothRemoveDevice(const BLUETOOTH_ADDRESS *);
BTHAPI DWORD WINAPI BluetoothAuthenticateDeviceEx(HWND, HANDLE, BLUETOOTH_DEVICE_INFO *,
                                                  BLUETOOTH_OOB_DATA_INFO *, BLUETOOTH_AUTHENTICATION_REQUIREMENTS);
BTHAPI DWORD WINAPI BluetoothAuthenticateDevice(HWND, HANDLE, BLUETOOTH_DEVICE_INFO *, const WCHAR *, ULONG);
BTHAPI DWORD WINAPI BluetoothEnumerateInstalledServices(HANDLE, const BLUETOOTH_DEVICE_INFO *, DWORD *, GUID *);
BTHAPI DWORD WINAPI BluetoothSetServiceState(HANDLE, const BLUETOOTH_DEVICE_INFO *, const GUID *, DWORD);
