#pragma once

#include "../include/types.h"
#include "ndis.h"

#define NDIS_MEDIUM_NATIVE_80211       16
#define NDIS_IF_TYPE_IEEE80211         71
#define OID_DOT11_CURRENT_OPERATION_MODE 0x0D010308u
#define OID_DOT11_SCAN_REQUEST           0x0D01030Bu
#define OID_DOT11_NIC_POWER_STATE        0x0D010311u
#define OID_DOT11_COUNTRY_STRING         0x0D01034Cu
#define DOT11_COUNTRY_LENGTH             3u
#define OID_DOT11_ENUM_BSS_LIST          0x0E010179u
#define OID_DOT11_FLUSH_BSS_LIST         0x0E01017Au
#define OID_DOT11_DESIRED_SSID_LIST      0x0E01017Cu
#define OID_DOT11_DESIRED_BSSID_LIST     0x0E01017Eu
#define OID_DOT11_DESIRED_BSS_TYPE       0x0E01017Fu
#define OID_DOT11_CONNECT_REQUEST        0x0E010181u
#define OID_DOT11_EXCLUDE_UNENCRYPTED    0x0E010182u
#define OID_DOT11_PRIVACY_EXEMPTION_LIST 0x0E010184u
#define OID_DOT11_ENABLED_AUTH_ALGO      0x0E010185u
#define OID_DOT11_ENABLED_UNICAST_CIPHER 0x0E010187u
#define OID_DOT11_ENABLED_MULTICAST_CIPHER 0x0E010189u
#define OID_DOT11_CIPHER_DEFAULT_KEY     0x0E01018Bu
#define OID_DOT11_CIPHER_KEY_MAPPING_KEY 0x0E01018Cu
#define OID_DOT11_DISCONNECT_REQUEST     0x0E01018Eu
#define OID_DOT11_PORT_STATE_NOTIFICATION 0x0E01029Au
#define NDIS_STATUS_DOT11_SCAN_CONFIRM   0x40030000u
#define NDIS_STATUS_DOT11_ASSOC_COMPLETE 0x40030003u
#define NDIS_STATUS_DOT11_CONN_COMPLETE  0x40030005u
#define NDIS_STATUS_DOT11_DISASSOC       0x40030008u
#define DOT11_BSS_INFRASTRUCTURE        1u
#define DOT11_BSS_ANY                    3u
#define DOT11_PHY_ID_ANY                 0xffffffffu
#define DOT11_SCAN_AUTO                  3u
#define DOT11_MODE_EXT_STA               4u
#define DOT11_AUTH_OPEN                  1u
#define DOT11_AUTH_RSNA_PSK              7u
#define DOT11_CIPHER_OPEN                0u
#define DOT11_CIPHER_CCMP                4u
#define DOT11_NBL_MEDIA_INFO             7
#define DOT11_BYTE_ARRAY_HEADER_SIZE     16u

typedef struct {
    UINT32 length;
    UINT8 bytes[32];
} Dot11Ssid;

typedef struct {
    UINT32 bss_type;
    UINT8 bssid[6];
    UINT32 scan_type;
    UINT8 restricted;
    UINT32 ssids_offset, ssid_count;
    UINT8 use_request_ie;
    UINT32 request_ids_offset, request_id_count;
    UINT32 phys_offset, phy_count;
    UINT32 ies_offset, ies_length;
    Dot11Ssid ssid;
} Dot11ScanRequest;

typedef struct {
    NDIS_OBJECT_HEADER header;
    UINT32 bytes, total;
    UINT8 data[];
} Dot11ByteArray;

typedef struct {
    UINT32 phy, phy_info[3];
    UINT8 bssid[6];
    UINT32 bss_type;
    INT32 rssi;
    UINT32 quality;
    UINT8 in_domain;
    UINT16 beacon_period;
    UINT64 timestamp, host_timestamp;
    UINT16 capability;
    UINT32 ie_length;
    UINT8 ies[];
} Dot11BssEntry;

typedef struct {
    NDIS_OBJECT_HEADER header;
    UINT8 peer[6];
    UINT32 status;
    UINT8 reassociate_req, reassociate_resp;
    UINT32 request_offset, request_size;
    UINT32 response_offset, response_size, beacon_offset, beacon_size, ihv_offset, ihv_size;
    UINT32 auth, unicast_cipher, multicast_cipher;
    UINT32 phy_offset, phy_size;
} Dot11AssocComplete;

typedef struct {
    NDIS_OBJECT_HEADER header;
    UINT16 exemption;
    UINT32 phy, delayed_sleep;
    void *media_info;
    UINT32 flags;
} Dot11SendContext;

typedef struct {
    UINT8 rsc[6];
    UINT32 length;
    UINT8 key[16];
} Dot11CcmpKey;

_Static_assert(NDIS_OFFSET(Dot11ScanRequest, ssid) == 56, "DOT11_SCAN_REQUEST_V2");
_Static_assert(NDIS_OFFSET(Dot11ByteArray, data) == 12, "DOT11_BYTE_ARRAY");
_Static_assert(NDIS_OFFSET(Dot11BssEntry, ies) == 64, "DOT11_BSS_ENTRY");
_Static_assert(NDIS_OFFSET(Dot11AssocComplete, request_offset) == 20, "DOT11_ASSOCIATION_COMPLETION_PARAMETERS");
_Static_assert(NDIS_OFFSET(Dot11SendContext, flags) == 24, "DOT11_EXTSTA_SEND_CONTEXT");
_Static_assert(sizeof(Dot11CcmpKey) == 28, "DOT11_KEY_ALGO_CCMP");
