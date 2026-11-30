/* Native Wi-Fi declarations used by the Settings client. */
#pragma once
#include <windows.h>

_NOVA_BEGIN

typedef struct { ULONG uSSIDLength; UCHAR ucSSID[32]; } DOT11_SSID;

typedef struct {
    GUID  InterfaceGuid;
    WCHAR strInterfaceDescription[256];
    DWORD isState;                                      /* WLAN_INTERFACE_STATE */
} WLAN_INTERFACE_INFO;
typedef struct { DWORD dwNumberOfItems, dwIndex; WLAN_INTERFACE_INFO InterfaceInfo[1]; } WLAN_INTERFACE_INFO_LIST;

typedef struct {
    WCHAR       strProfileName[256];
    DOT11_SSID dot11Ssid;
    DWORD       dot11BssType;
    ULONG       uNumberOfBssids;
    BOOL        bNetworkConnectable;
    DWORD       wlanNotConnectableReason;
    ULONG       uNumberOfPhyTypes;
    DWORD       dot11PhyTypes[8];
    BOOL        bMorePhyTypes;
    ULONG       wlanSignalQuality;
    BOOL        bSecurityEnabled;
    DWORD       dot11DefaultAuthAlgorithm, dot11DefaultCipherAlgorithm;
    DWORD       dwFlags, dwReserved;
} WLAN_AVAILABLE_NETWORK;
typedef struct { DWORD dwNumberOfItems, dwIndex; WLAN_AVAILABLE_NETWORK Network[1]; } WLAN_AVAILABLE_NETWORK_LIST;

typedef struct {
    DOT11_SSID dot11Ssid;
    ULONG       uPhyId;
    UCHAR       dot11Bssid[6];
    DWORD       dot11BssType;
    DWORD       dot11BssPhyType;
    LONG        lRssi;
    ULONG       uLinkQuality;
    BOOLEAN     bInRegDomain;
    USHORT      usBeaconPeriod;
    ULONGLONG   ullTimestamp, ullHostTimestamp;
    USHORT      usCapabilityInformation;
    ULONG       ulChCenterFrequency;
    struct { ULONG uRateSetLength; USHORT usRateSet[126]; } wlanRateSet;
    ULONG       ulIeOffset, ulIeSize;
} WLAN_BSS_ENTRY;
typedef struct { DWORD dwTotalSize, dwNumberOfItems; WLAN_BSS_ENTRY wlanBssEntries[1]; } WLAN_BSS_LIST;

typedef struct {
    DWORD        wlanConnectionMode;
    LPCWSTR      strProfile;
    DOT11_SSID *pDot11Ssid;
    void        *pDesiredBssidList;
    DWORD        dot11BssType;
    DWORD        dwFlags;
} WLAN_CONNECTION_PARAMETERS;

typedef struct {
    DWORD isState, wlanConnectionMode;
    WCHAR strProfileName[256];
    struct {
        DOT11_SSID dot11Ssid;
        DWORD dot11BssType;
        UCHAR dot11Bssid[6];
        DWORD dot11PhyType;
        ULONG uDot11PhyIndex;
        ULONG wlanSignalQuality;
        ULONG ulRxRate, ulTxRate;
    } wlanAssociationAttributes;
    struct {
        BOOL  bSecurityEnabled, bOneXEnabled;
        DWORD dot11AuthAlgorithm, dot11CipherAlgorithm;
    } wlanSecurityAttributes;
} WLAN_CONNECTION_ATTRIBUTES;

typedef struct {
    DWORD NotificationSource, NotificationCode;
    GUID  InterfaceGuid;
    DWORD dwDataSize;
    PVOID pData;
} WLAN_NOTIFICATION_DATA;
typedef void (WINAPI *WLAN_NOTIFICATION_CALLBACK)(WLAN_NOTIFICATION_DATA *, PVOID);

typedef struct {                                        /* WLAN_CONNECTION_NOTIFICATION_DATA */
    DWORD       wlanConnectionMode;
    WCHAR       strProfileName[256];
    DOT11_SSID dot11Ssid;
    DWORD       dot11BssType;
    BOOL        bSecurityEnabled;
    DWORD       wlanReasonCode;
    DWORD       dwFlags;
    WCHAR       strProfileXml[1];
} WLAN_CONNECTION_NOTIFICATION_DATA;

enum {
    WLAN_CLIENT_VERSION_LONGHORN = 2,
    WLAN_PROFILE_USER = 2,
    WLAN_NOTIFICATION_SOURCE_ACM = 8,
    wlan_notification_acm_scan_complete = 7,
    wlan_notification_acm_scan_fail = 8,
    wlan_notification_acm_connection_complete = 10,
    wlan_notification_acm_disconnected = 21,
    wlan_intf_opcode_current_connection = 7,
    wlan_connection_mode_profile = 0,
    wlan_connection_mode_temporary_profile = 1,
    wlan_connection_mode_discovery_unsecure = 3,
    wlan_interface_state_connected = 1,
    DOT11_BSS_TYPE_INFRASTRUCTURE = 1,
    DOT11_BSS_TYPE_ANY = 3,
    DOT11_AUTH_ALGO_80211_OPEN = 1,
    DOT11_AUTH_ALGO_RSNA = 6,
    DOT11_AUTH_ALGO_RSNA_PSK = 7,
    DOT11_AUTH_ALGO_WPA3_SAE = 9,
    DOT11_AUTH_ALGO_WPA3_ENT = 11
};

#define WLANAPI __declspec(dllimport)
WLANAPI DWORD WINAPI WlanOpenHandle(DWORD, PVOID, PDWORD, PHANDLE);
WLANAPI DWORD WINAPI WlanCloseHandle(HANDLE, PVOID);
WLANAPI DWORD WINAPI WlanEnumInterfaces(HANDLE, PVOID, WLAN_INTERFACE_INFO_LIST **);
WLANAPI DWORD WINAPI WlanRegisterNotification(HANDLE, DWORD, BOOL, WLAN_NOTIFICATION_CALLBACK, PVOID, PVOID, PDWORD);
WLANAPI DWORD WINAPI WlanScan(HANDLE, const GUID *, const DOT11_SSID *, const void *, PVOID);
WLANAPI DWORD WINAPI WlanGetAvailableNetworkList(HANDLE, const GUID *, DWORD, PVOID, WLAN_AVAILABLE_NETWORK_LIST **);
WLANAPI DWORD WINAPI WlanGetNetworkBssList(HANDLE, const GUID *, const DOT11_SSID *, DWORD, BOOL, PVOID, WLAN_BSS_LIST **);
WLANAPI DWORD WINAPI WlanQueryInterface(HANDLE, const GUID *, DWORD, PVOID, PDWORD, PVOID *, PDWORD);
WLANAPI DWORD WINAPI WlanConnect(HANDLE, const GUID *, const WLAN_CONNECTION_PARAMETERS *, PVOID);
WLANAPI DWORD WINAPI WlanDisconnect(HANDLE, const GUID *, PVOID);
WLANAPI DWORD WINAPI WlanSetProfile(HANDLE, const GUID *, DWORD, LPCWSTR, LPCWSTR, BOOL, PVOID, PDWORD);
WLANAPI DWORD WINAPI WlanDeleteProfile(HANDLE, const GUID *, LPCWSTR, PVOID);
WLANAPI DWORD WINAPI WlanSetProfileEapXmlUserData(HANDLE, const GUID *, LPCWSTR, DWORD, LPCWSTR, PVOID);
WLANAPI DWORD WINAPI WlanReasonCodeToString(DWORD, DWORD, PWCHAR, PVOID);
WLANAPI VOID WINAPI WlanFreeMemory(PVOID);
#undef WLANAPI

_NOVA_END
