/*
 * http.h — the HTTP Server API (httpapi.dll), the part NovaOS implements:
 * server sessions, URL groups and request queues (version 2.0), the
 * version 1.0 handle calls, receiving requests and their bodies, and
 * sending responses.  The structures have the Windows SDK's layout.
 */
#ifndef _HTTP_H_
#define _HTTP_H_

#include <windows.h>

#ifndef NO_ERROR
#define NO_ERROR 0L
#endif

#ifndef HTTPAPI_LINKAGE
#define HTTPAPI_LINKAGE __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef ULONGLONG HTTP_OPAQUE_ID, *PHTTP_OPAQUE_ID;
typedef HTTP_OPAQUE_ID HTTP_REQUEST_ID, *PHTTP_REQUEST_ID;
typedef HTTP_OPAQUE_ID HTTP_CONNECTION_ID, *PHTTP_CONNECTION_ID;
typedef HTTP_OPAQUE_ID HTTP_RAW_CONNECTION_ID, *PHTTP_RAW_CONNECTION_ID;
typedef HTTP_OPAQUE_ID HTTP_URL_GROUP_ID, *PHTTP_URL_GROUP_ID;
typedef HTTP_OPAQUE_ID HTTP_SERVER_SESSION_ID, *PHTTP_SERVER_SESSION_ID;
typedef ULONGLONG HTTP_URL_CONTEXT;
#define HTTP_NULL_ID 0ull

typedef struct _HTTPAPI_VERSION { USHORT HttpApiMajorVersion; USHORT HttpApiMinorVersion; } HTTPAPI_VERSION, *PHTTPAPI_VERSION;
#define HTTPAPI_VERSION_1 { 1, 0 }
#define HTTPAPI_VERSION_2 { 2, 0 }

#define HTTP_INITIALIZE_SERVER 0x00000001
#define HTTP_INITIALIZE_CONFIG 0x00000002

#define HTTP_RECEIVE_REQUEST_FLAG_COPY_BODY  0x00000001
#define HTTP_RECEIVE_REQUEST_FLAG_FLUSH_BODY 0x00000002

#define HTTP_REQUEST_FLAG_MORE_ENTITY_BODY_EXISTS 0x00000001
#define HTTP_REQUEST_FLAG_IP_ROUTED               0x00000002

#define HTTP_SEND_RESPONSE_FLAG_DISCONNECT  0x00000001
#define HTTP_SEND_RESPONSE_FLAG_MORE_DATA   0x00000002
#define HTTP_SEND_RESPONSE_FLAG_BUFFER_DATA 0x00000004
#define HTTP_SEND_RESPONSE_FLAG_OPAQUE      0x00000040

#define HTTP_URL_FLAG_REMOVE_ALL 0x00000001
#define HTTP_CREATE_REQUEST_QUEUE_FLAG_OPEN_EXISTING 0x00000001
#define HTTP_CREATE_REQUEST_QUEUE_FLAG_CONTROLLER    0x00000002

typedef struct _HTTP_PROPERTY_FLAGS { ULONG Present:1; } HTTP_PROPERTY_FLAGS, *PHTTP_PROPERTY_FLAGS;
#define HTTP_PROPERTY_FLAG_PRESENT 0x00000001

typedef enum _HTTP_SERVER_PROPERTY {
    HttpServerAuthenticationProperty, HttpServerLoggingProperty, HttpServerQosProperty,
    HttpServerTimeoutsProperty, HttpServerQueueLengthProperty, HttpServerStateProperty,
    HttpServer503VerbosityProperty, HttpServerBindingProperty, HttpServerExtendedAuthenticationProperty,
    HttpServerListenEndpointProperty, HttpServerChannelBindProperty, HttpServerProtectionLevelProperty
} HTTP_SERVER_PROPERTY, *PHTTP_SERVER_PROPERTY;

typedef struct _HTTP_BINDING_INFO { HTTP_PROPERTY_FLAGS Flags; HANDLE RequestQueueHandle; } HTTP_BINDING_INFO, *PHTTP_BINDING_INFO;

typedef struct _HTTP_VERSION { USHORT MajorVersion; USHORT MinorVersion; } HTTP_VERSION, *PHTTP_VERSION;

typedef enum _HTTP_VERB {
    HttpVerbUnparsed, HttpVerbUnknown, HttpVerbInvalid, HttpVerbOPTIONS, HttpVerbGET, HttpVerbHEAD,
    HttpVerbPOST, HttpVerbPUT, HttpVerbDELETE, HttpVerbTRACE, HttpVerbCONNECT, HttpVerbTRACK,
    HttpVerbMOVE, HttpVerbCOPY, HttpVerbPROPFIND, HttpVerbPROPPATCH, HttpVerbMKCOL, HttpVerbLOCK,
    HttpVerbUNLOCK, HttpVerbSEARCH, HttpVerbMaximum
} HTTP_VERB, *PHTTP_VERB;

typedef enum _HTTP_HEADER_ID {
    HttpHeaderCacheControl, HttpHeaderConnection, HttpHeaderDate, HttpHeaderKeepAlive, HttpHeaderPragma,
    HttpHeaderTrailer, HttpHeaderTransferEncoding, HttpHeaderUpgrade, HttpHeaderVia, HttpHeaderWarning,
    HttpHeaderAllow, HttpHeaderContentLength, HttpHeaderContentType, HttpHeaderContentEncoding,
    HttpHeaderContentLanguage, HttpHeaderContentLocation, HttpHeaderContentMd5, HttpHeaderContentRange,
    HttpHeaderExpires, HttpHeaderLastModified,
    HttpHeaderAccept = 20, HttpHeaderAcceptCharset, HttpHeaderAcceptEncoding, HttpHeaderAcceptLanguage,
    HttpHeaderAuthorization, HttpHeaderCookie, HttpHeaderExpect, HttpHeaderFrom, HttpHeaderHost,
    HttpHeaderIfMatch, HttpHeaderIfModifiedSince, HttpHeaderIfNoneMatch, HttpHeaderIfRange,
    HttpHeaderIfUnmodifiedSince, HttpHeaderMaxForwards, HttpHeaderProxyAuthorization, HttpHeaderReferer,
    HttpHeaderRange, HttpHeaderTe, HttpHeaderTranslate, HttpHeaderUserAgent, HttpHeaderRequestMaximum,
    HttpHeaderAcceptRanges = 20, HttpHeaderAge, HttpHeaderEtag, HttpHeaderLocation, HttpHeaderProxyAuthenticate,
    HttpHeaderRetryAfter, HttpHeaderServer, HttpHeaderSetCookie, HttpHeaderVary, HttpHeaderWwwAuthenticate,
    HttpHeaderResponseMaximum,
    HttpHeaderMaximum = 41
} HTTP_HEADER_ID, *PHTTP_HEADER_ID;

typedef struct _HTTP_KNOWN_HEADER { USHORT RawValueLength; const char * pRawValue; } HTTP_KNOWN_HEADER, *PHTTP_KNOWN_HEADER;
typedef struct _HTTP_UNKNOWN_HEADER { USHORT NameLength; USHORT RawValueLength; const char * pName; const char * pRawValue; } HTTP_UNKNOWN_HEADER, *PHTTP_UNKNOWN_HEADER;

typedef enum _HTTP_DATA_CHUNK_TYPE {
    HttpDataChunkFromMemory, HttpDataChunkFromFileHandle, HttpDataChunkFromFragmentCache,
    HttpDataChunkFromFragmentCacheEx, HttpDataChunkMaximum
} HTTP_DATA_CHUNK_TYPE, *PHTTP_DATA_CHUNK_TYPE;

typedef struct _HTTP_BYTE_RANGE { ULARGE_INTEGER StartingOffset; ULARGE_INTEGER Length; } HTTP_BYTE_RANGE, *PHTTP_BYTE_RANGE;
#define HTTP_BYTE_RANGE_TO_EOF ((ULONGLONG)-1)

typedef struct _HTTP_DATA_CHUNK {
    HTTP_DATA_CHUNK_TYPE DataChunkType;
    union {
        struct { PVOID pBuffer; ULONG BufferLength; } FromMemory;
        struct { HTTP_BYTE_RANGE ByteRange; HANDLE FileHandle; } FromFileHandle;
        struct { USHORT FragmentNameLength; PCWSTR pFragmentName; } FromFragmentCache;
    };
} HTTP_DATA_CHUNK, *PHTTP_DATA_CHUNK;

typedef struct _HTTP_REQUEST_HEADERS {
    USHORT UnknownHeaderCount;
    PHTTP_UNKNOWN_HEADER pUnknownHeaders;
    USHORT TrailerCount;
    PHTTP_UNKNOWN_HEADER pTrailers;
    HTTP_KNOWN_HEADER KnownHeaders[HttpHeaderRequestMaximum];
} HTTP_REQUEST_HEADERS, *PHTTP_REQUEST_HEADERS;

typedef struct _HTTP_RESPONSE_HEADERS {
    USHORT UnknownHeaderCount;
    PHTTP_UNKNOWN_HEADER pUnknownHeaders;
    USHORT TrailerCount;
    PHTTP_UNKNOWN_HEADER pTrailers;
    HTTP_KNOWN_HEADER KnownHeaders[HttpHeaderResponseMaximum];
} HTTP_RESPONSE_HEADERS, *PHTTP_RESPONSE_HEADERS;

typedef struct _HTTP_COOKED_URL {
    USHORT FullUrlLength, HostLength, AbsPathLength, QueryStringLength;
    PCWSTR pFullUrl, pHost, pAbsPath, pQueryString;
} HTTP_COOKED_URL, *PHTTP_COOKED_URL;

typedef struct _HTTP_TRANSPORT_ADDRESS { struct sockaddr *pRemoteAddress; struct sockaddr *pLocalAddress; } HTTP_TRANSPORT_ADDRESS, *PHTTP_TRANSPORT_ADDRESS;

typedef struct _HTTP_SSL_INFO HTTP_SSL_INFO, *PHTTP_SSL_INFO;

typedef enum _HTTP_REQUEST_INFO_TYPE { HttpRequestInfoTypeAuth } HTTP_REQUEST_INFO_TYPE;
typedef struct _HTTP_REQUEST_INFO { HTTP_REQUEST_INFO_TYPE InfoType; ULONG InfoLength; PVOID pInfo; } HTTP_REQUEST_INFO, *PHTTP_REQUEST_INFO;

typedef struct _HTTP_REQUEST_V1 {
    ULONG Flags;
    HTTP_CONNECTION_ID ConnectionId;
    HTTP_REQUEST_ID RequestId;
    HTTP_URL_CONTEXT UrlContext;
    HTTP_VERSION Version;
    HTTP_VERB Verb;
    USHORT UnknownVerbLength;
    USHORT RawUrlLength;
    const char * pUnknownVerb;
    const char * pRawUrl;
    HTTP_COOKED_URL CookedUrl;
    HTTP_TRANSPORT_ADDRESS Address;
    HTTP_REQUEST_HEADERS Headers;
    ULONGLONG BytesReceived;
    USHORT EntityChunkCount;
    PHTTP_DATA_CHUNK pEntityChunks;
    HTTP_RAW_CONNECTION_ID RawConnectionId;
    PHTTP_SSL_INFO pSslInfo;
} HTTP_REQUEST_V1, *PHTTP_REQUEST_V1;

typedef struct _HTTP_REQUEST_V2 {
    HTTP_REQUEST_V1 v1;                     /* (the SDK's C struct inherits these unnamed in C++) */
    USHORT RequestInfoCount;
    PHTTP_REQUEST_INFO pRequestInfo;
} HTTP_REQUEST_V2, *PHTTP_REQUEST_V2;

typedef HTTP_REQUEST_V1 HTTP_REQUEST, *PHTTP_REQUEST;

typedef enum _HTTP_RESPONSE_INFO_TYPE { HttpResponseInfoTypeMultipleKnownHeaders } HTTP_RESPONSE_INFO_TYPE;
typedef struct _HTTP_RESPONSE_INFO { HTTP_RESPONSE_INFO_TYPE Type; ULONG Length; PVOID pInfo; } HTTP_RESPONSE_INFO, *PHTTP_RESPONSE_INFO;

typedef struct _HTTP_RESPONSE_V1 {
    ULONG Flags;
    HTTP_VERSION Version;
    USHORT StatusCode;
    USHORT ReasonLength;
    const char * pReason;
    HTTP_RESPONSE_HEADERS Headers;
    USHORT EntityChunkCount;
    PHTTP_DATA_CHUNK pEntityChunks;
} HTTP_RESPONSE_V1, *PHTTP_RESPONSE_V1;

typedef struct _HTTP_RESPONSE_V2 {
    HTTP_RESPONSE_V1 v1;
    USHORT ResponseInfoCount;
    PHTTP_RESPONSE_INFO pResponseInfo;
} HTTP_RESPONSE_V2, *PHTTP_RESPONSE_V2;

typedef HTTP_RESPONSE_V1 HTTP_RESPONSE, *PHTTP_RESPONSE;

HTTPAPI_LINKAGE ULONG WINAPI HttpInitialize(HTTPAPI_VERSION version, ULONG flags, PVOID reserved);
HTTPAPI_LINKAGE ULONG WINAPI HttpTerminate(ULONG flags, PVOID reserved);
HTTPAPI_LINKAGE ULONG WINAPI HttpCreateServerSession(HTTPAPI_VERSION version, PHTTP_SERVER_SESSION_ID id, ULONG reserved);
HTTPAPI_LINKAGE ULONG WINAPI HttpCloseServerSession(HTTP_SERVER_SESSION_ID id);
HTTPAPI_LINKAGE ULONG WINAPI HttpCreateUrlGroup(HTTP_SERVER_SESSION_ID session, PHTTP_URL_GROUP_ID id, ULONG reserved);
HTTPAPI_LINKAGE ULONG WINAPI HttpCloseUrlGroup(HTTP_URL_GROUP_ID id);
HTTPAPI_LINKAGE ULONG WINAPI HttpAddUrlToUrlGroup(HTTP_URL_GROUP_ID id, PCWSTR url, HTTP_URL_CONTEXT context, ULONG reserved);
HTTPAPI_LINKAGE ULONG WINAPI HttpRemoveUrlFromUrlGroup(HTTP_URL_GROUP_ID id, PCWSTR url, ULONG flags);
HTTPAPI_LINKAGE ULONG WINAPI HttpSetUrlGroupProperty(HTTP_URL_GROUP_ID id, HTTP_SERVER_PROPERTY property, PVOID info, ULONG length);
HTTPAPI_LINKAGE ULONG WINAPI HttpCreateRequestQueue(HTTPAPI_VERSION version, PCWSTR name, LPSECURITY_ATTRIBUTES sa, ULONG flags, PHANDLE queue);
HTTPAPI_LINKAGE ULONG WINAPI HttpCloseRequestQueue(HANDLE queue);
HTTPAPI_LINKAGE ULONG WINAPI HttpShutdownRequestQueue(HANDLE queue);
HTTPAPI_LINKAGE ULONG WINAPI HttpCreateHttpHandle(PHANDLE queue, ULONG reserved);
HTTPAPI_LINKAGE ULONG WINAPI HttpAddUrl(HANDLE queue, PCWSTR url, PVOID reserved);
HTTPAPI_LINKAGE ULONG WINAPI HttpRemoveUrl(HANDLE queue, PCWSTR url);
HTTPAPI_LINKAGE ULONG WINAPI HttpReceiveHttpRequest(HANDLE queue, HTTP_REQUEST_ID id, ULONG flags, PHTTP_REQUEST request,
                                                    ULONG length, PULONG bytes, LPOVERLAPPED ov);
HTTPAPI_LINKAGE ULONG WINAPI HttpReceiveRequestEntityBody(HANDLE queue, HTTP_REQUEST_ID id, ULONG flags, PVOID buffer,
                                                          ULONG length, PULONG bytes, LPOVERLAPPED ov);
HTTPAPI_LINKAGE ULONG WINAPI HttpSendHttpResponse(HANDLE queue, HTTP_REQUEST_ID id, ULONG flags, PHTTP_RESPONSE response,
                                                  PVOID cache_policy, PULONG bytes, PVOID reserved1, ULONG reserved2,
                                                  LPOVERLAPPED ov, PVOID log);
HTTPAPI_LINKAGE ULONG WINAPI HttpSendResponseEntityBody(HANDLE queue, HTTP_REQUEST_ID id, ULONG flags, USHORT count,
                                                        PHTTP_DATA_CHUNK chunks, PULONG bytes, PVOID reserved1,
                                                        ULONG reserved2, LPOVERLAPPED ov, PVOID log);
HTTPAPI_LINKAGE ULONG WINAPI HttpCancelHttpRequest(HANDLE queue, HTTP_REQUEST_ID id, LPOVERLAPPED ov);
HTTPAPI_LINKAGE ULONG WINAPI HttpWaitForDisconnect(HANDLE queue, HTTP_CONNECTION_ID id, LPOVERLAPPED ov);

#ifdef __cplusplus
}
#endif

#endif
