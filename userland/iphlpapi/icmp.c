#define NOVA_BUILD_IPHLPAPI
#include <icmpapi.h>
#include <stddef.h>
#include "../../include/nova_tcpip_config.h"

void *memcpy(void *dst, const void *src, size_t count);
void *memset(void *dst, int value, size_t count);
int memcmp(const void *left, const void *right, size_t count);

_Static_assert(sizeof(ICMP_ECHO_REPLY) == (sizeof(void *) == 8 ? 40 : 28), "ICMP echo reply ABI");
_Static_assert(sizeof(ICMPV6_ECHO_REPLY) == 36, "ICMPv6 echo reply ABI");

HANDLE WINAPI IcmpCreateFile(void)
{
    return CreateFileW(NOVA_TCPIP_DEVICE, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL, OPEN_EXISTING, 0, NULL);
}

HANDLE WINAPI Icmp6CreateFile(void)
{
    return IcmpCreateFile();
}

BOOL WINAPI IcmpCloseHandle(HANDLE icmp)
{
    return CloseHandle(icmp);
}

static DWORD echo_error(DWORD error)
{
    SetLastError(error);
    return 0;
}

static DWORD echo_request(HANDLE icmp, NovaTcpipEchoRequest *request, const void *data, WORD length,
                          PIP_OPTION_INFORMATION options, DWORD timeout, NovaTcpipEchoReply *reply)
{
    if ((!data && length) || length > NOVA_ICMP_PAYLOAD_MAX || timeout > NOVA_ICMP_TIMEOUT_MAX)
        return ERROR_INVALID_PARAMETER;
    if (options && (options->Flags || options->OptionsSize)) return ERROR_NOT_SUPPORTED;

    request->timeout_ms = timeout ? timeout : 1;
    request->size = length;
    if (options) { request->ttl = options->Ttl; request->tos = options->Tos; }
    if (length) memcpy(request->payload, data, length);

    DWORD done;
    if (!DeviceIoControl(icmp, NOVA_TCPIP_ICMP_ECHO, request,
                         (DWORD)offsetof(NovaTcpipEchoRequest, payload) + length,
                         reply, sizeof(*reply), &done, NULL)) return GetLastError();
    if (done != sizeof(*reply) || reply->size > length) return ERROR_INVALID_DATA;
    if (reply->status == NOVA_ICMP_TIMED_OUT) return IP_REQ_TIMED_OUT;
    return reply->status == NOVA_ICMP_SUCCESS ? ERROR_SUCCESS : IP_GENERAL_FAILURE;
}

DWORD WINAPI IcmpSendEcho(HANDLE icmp, IPAddr destination, LPVOID data, WORD length,
                         PIP_OPTION_INFORMATION options, LPVOID buffer, DWORD capacity, DWORD timeout)
{
    if (!buffer) return echo_error(ERROR_INVALID_PARAMETER);
    if (capacity < sizeof(ICMP_ECHO_REPLY)) return echo_error(ERROR_INSUFFICIENT_BUFFER);
    if (capacity - sizeof(ICMP_ECHO_REPLY) < length) return echo_error(IP_BUF_TOO_SMALL);
    NovaTcpipEchoRequest request = { .family = 4 };
    memcpy(request.address, &destination, sizeof(destination));
    NovaTcpipEchoReply reply;
    DWORD error = echo_request(icmp, &request, data, length, options, timeout, &reply);
    if (error) return echo_error(error);

    ICMP_ECHO_REPLY *entry = buffer;
    memset(entry, 0, sizeof(*entry));
    entry->Address = destination;
    entry->Status = IP_SUCCESS;
    entry->RoundTripTime = reply.round_trip_ms;
    entry->DataSize = (USHORT)reply.size;
    entry->Options.Ttl = (UCHAR)reply.ttl;
    if (reply.size) {
        entry->Data = entry + 1;
        memcpy(entry->Data, reply.payload, reply.size);
    }
    return 1;
}

DWORD WINAPI Icmp6SendEcho2(HANDLE icmp, HANDLE event, FARPROC apc, PVOID context,
                           SOCKADDR_IN6 *source, SOCKADDR_IN6 *destination, LPVOID data, WORD length,
                           PIP_OPTION_INFORMATION options, LPVOID buffer, DWORD capacity, DWORD timeout)
{
    (void)context;
    if (event || apc) return echo_error(ERROR_NOT_SUPPORTED);
    if (!source || !destination || source->sin6_family != AF_INET6 || destination->sin6_family != AF_INET6 ||
        !buffer) return echo_error(ERROR_INVALID_PARAMETER);
    if (memcmp(&source->sin6_addr, &in6addr_any, sizeof(source->sin6_addr)))
        return echo_error(ERROR_NOT_SUPPORTED);
    if (capacity < sizeof(ICMPV6_ECHO_REPLY)) return echo_error(ERROR_INSUFFICIENT_BUFFER);
    if (capacity - sizeof(ICMPV6_ECHO_REPLY) < length) return echo_error(IP_BUF_TOO_SMALL);

    NovaTcpipEchoRequest request = { .family = 6, .scope = destination->sin6_scope_id };
    memcpy(request.address, destination->sin6_addr.s6_addr, sizeof(request.address));
    NovaTcpipEchoReply reply;
    DWORD error = echo_request(icmp, &request, data, length, options, timeout, &reply);
    if (error) return echo_error(error);

    ICMPV6_ECHO_REPLY *entry = buffer;
    memset(entry, 0, sizeof(*entry));
    memcpy(entry->Address.sin6_addr, request.address, sizeof(request.address));
    entry->Address.sin6_scope_id = destination->sin6_scope_id;
    entry->Status = IP_SUCCESS;
    entry->RoundTripTime = reply.round_trip_ms;
    if (reply.size) memcpy(entry + 1, reply.payload, reply.size);
    return 1;
}
