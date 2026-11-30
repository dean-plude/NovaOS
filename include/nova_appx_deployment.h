#ifndef NOVA_APPX_DEPLOYMENT_H
#define NOVA_APPX_DEPLOYMENT_H

/* An exclusive open serializes AppX deployment across sessions. The broker
 * can retire only the caller's own protected registration after unregister. */
#define NOVA_APPX_DEVICE_W L"\\\\.\\NovaAppxDeployment"
#define NOVA_APPX_RETIRE_OWNER 0x00222000u /* FILE_DEVICE_UNKNOWN, METHOD_BUFFERED */
#define NOVA_APPX_QUARANTINE_STAGE 0x00222004u
#define NOVA_APPX_FULL_CAP 300
#define NOVA_APPX_STAGE_ROOT "C:\\Programs\\WindowsApps"
#define NOVA_APPX_STAGE_ROOT_W L"C:\\Programs\\WindowsApps"
#define NOVA_APPX_QUARANTINE ".reclaimed"
#define NOVA_APPX_QUARANTINE_W L".reclaimed"

#define NOVA_APPX_MACHINE_REPO "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AppModel\\PackageRepository"
#define NOVA_APPX_USER_REPO "Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository"

typedef struct {
    char full[NOVA_APPX_FULL_CAP];
} NovaAppxIdentity;

#endif
