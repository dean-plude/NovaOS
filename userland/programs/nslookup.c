/*
 * nslookup.exe: a name's addresses, from the DNS servers in use
 *
 *   nslookup [-4 | -6] host
 *
 * The question goes through the system's resolver (ws2_32), so asking a
 * server by name, other record types and the interactive mode are not
 * here; it says so rather than answering something else.
 */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winternl.h>
#include <novanet.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    int family = AF_UNSPEC;
    const char *host = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-4")) family = AF_INET;
        else if (!strcmp(argv[i], "-6")) family = AF_INET6;
        else if (argv[i][0] == '-' || host) {
            printf("*** NovaOS's nslookup only looks up addresses from the network's own DNS server: %s is not supported.\n", argv[i]);
            return 1;
        } else host = argv[i];
    }
    if (!host) { puts("Usage: nslookup [-4 | -6] <host>"); return 1; }

    NovaAdapter a;
    char server[64] = "(none)";
    memset(&a, 0, sizeof(a));
    if (NtNovaSockCtl(0, NOVANET_ADAPTER, 0, &a) == (LONG_PTR)sizeof(a) && a.dns_count)
        inet_ntop(a.dns_v6[0] ? AF_INET6 : AF_INET, a.dns[0], server, sizeof(server));
    printf("Server:  UnKnown\nAddress:  %s\n\n", server);

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    struct addrinfo hints = { 0 }, *list;
    hints.ai_family = family;
    hints.ai_socktype = SOCK_STREAM;                    /* (each address once) */
    if (getaddrinfo(host, NULL, &hints, &list) || !list) {
        printf("*** UnKnown can't find %s: Non-existent domain\n", host);
        return 1;
    }
    printf("Name:    %s\n", host);
    const char *label = list->ai_next ? "Addresses:  " : "Address:  ";
    for (struct addrinfo *p = list; p; p = p->ai_next) {
        char text[64];
        getnameinfo(p->ai_addr, (socklen_t)p->ai_addrlen, text, sizeof(text), NULL, 0, NI_NUMERICHOST);
        printf("%s%s\n", label, text);
        label = "            ";
    }
    puts("");
    freeaddrinfo(list);
    WSACleanup();
    return 0;
}
