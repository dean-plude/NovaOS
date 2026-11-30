/* Local account management (Netapi32). */
#pragma once
#include <windows.h>

_NOVA_BEGIN

typedef DWORD NET_API_STATUS;

typedef struct _USER_INFO_1 {
    LPWSTR usri1_name, usri1_password;
    DWORD usri1_password_age, usri1_priv;
    LPWSTR usri1_home_dir, usri1_comment;
    DWORD usri1_flags;
    LPWSTR usri1_script_path;
} USER_INFO_1;

typedef struct _USER_INFO_20 {
    LPWSTR usri20_name, usri20_full_name, usri20_comment;
    DWORD usri20_flags, usri20_user_id;
} USER_INFO_20;

typedef struct _LOCALGROUP_USERS_INFO_0 {
    LPWSTR lgrui0_name;
} LOCALGROUP_USERS_INFO_0;

typedef struct _LOCALGROUP_MEMBERS_INFO_3 {
    LPWSTR lgrmi3_domainandname;
} LOCALGROUP_MEMBERS_INFO_3;

#define USER_PRIV_USER 1
#define USER_PRIV_ADMIN 2
#define UF_ACCOUNTDISABLE 0x0002
#define UF_NORMAL_ACCOUNT 0x0200
#define MAX_PREFERRED_LENGTH ((DWORD)-1)

#define NERR_BadUsername 2202
#define NERR_UserNotFound 2221
#define NERR_UserExists 2224
#define NERR_PasswordTooShort 2245
#define NERR_LastAdmin 2452

#define NETAPI __declspec(dllimport)
NETAPI NET_API_STATUS WINAPI NetApiBufferFree(LPVOID buffer);
NETAPI NET_API_STATUS WINAPI NetUserEnum(LPCWSTR server, DWORD level, DWORD filter, LPBYTE *buffer,
                                        DWORD preferred, LPDWORD read, LPDWORD total, LPDWORD resume);
NETAPI NET_API_STATUS WINAPI NetUserGetLocalGroups(LPCWSTR server, LPCWSTR user, DWORD level, DWORD flags,
                                                  LPBYTE *buffer, DWORD preferred, LPDWORD read, LPDWORD total);
NETAPI NET_API_STATUS WINAPI NetUserAdd(LPCWSTR server, DWORD level, LPBYTE buffer, LPDWORD parameter_error);
NETAPI NET_API_STATUS WINAPI NetUserDel(LPCWSTR server, LPCWSTR user);
NETAPI NET_API_STATUS WINAPI NetUserChangePassword(LPCWSTR domain, LPCWSTR user, LPCWSTR current, LPCWSTR replacement);
NETAPI NET_API_STATUS WINAPI NetLocalGroupAddMembers(LPCWSTR server, LPCWSTR group, DWORD level, LPBYTE buffer, DWORD count);
NETAPI NET_API_STATUS WINAPI NetLocalGroupDelMembers(LPCWSTR server, LPCWSTR group, DWORD level, LPBYTE buffer, DWORD count);
#undef NETAPI

_NOVA_END
