/* Kernel-issued authority and the private control queue for the desktop PE.
 * This transport carries no client surfaces and has no display authority. */
#include "um_internal.h"
#include "../../include/nova_wm.h"
#include "../ke/printf.h"
#include "../ke/probe.h"
#include "../ke/waitq.h"

#define ST_ACCESS_DENIED          0xC0000022u
#define ST_INVALID_PARAMETER      0xC000000Du
#define ST_REVISION_MISMATCH      0xC0000059u
#define ST_INVALID_DEVICE_STATE   0xC0000184u
#define ST_TIMEOUT                0x00000102u

#define WM_HEARTBEAT_TICKS 500
#define WM_WATCHDOG_TICKS 3000
#define WM_RESTART_TICKS 100

/* Protected by DesktopLock. The single outstanding request stays present
 * until acknowledged, so a failed CopyToUser cannot lose a message. */
static WaitQueue g_events = WAITQ_INIT;
static UmProcess *g_owner;
static UINT64 g_epoch, g_sequence, g_pending;
static UINT64 g_deadline, g_ping_at, g_retry_at;
static UINT32 g_session;
static bool g_launching, g_registered, g_delivered, g_revoked;

static void queue_ping(UINT64 now)
{
    if (++g_sequence == 0) ++g_sequence;
    g_pending = g_sequence;
    g_delivered = false;
    g_deadline = now + WM_WATCHDOG_TICKS;
    waitq_wake(&g_events);
}

bool UmWmRoleCanLaunch(UINT32 session)
{
    return g_launching && !g_owner && session == g_session && session == um_session_rid();
}

void UmWmRoleLaunchFinished(UmProcess *p)
{
    g_launching = false;
    if (!p) {
        g_retry_at = sched_ticks() + WM_RESTART_TICKS;
        return;
    }
    g_owner = p;
    if (++g_epoch == 0) ++g_epoch;
    g_sequence = 0;
    g_deadline = sched_ticks() + WM_WATCHDOG_TICKS;
}

void UmWmRoleProcessGone(UmProcess *p)
{
    if (g_owner != p) return;
    kprintf("[WM ROLE] released PID %u epoch %llu\n", p->pid, (unsigned long long)g_epoch);
    g_owner = NULL;
    g_registered = g_delivered = g_revoked = false;
    g_pending = 0;
    g_retry_at = sched_ticks() + WM_RESTART_TICKS;
    waitq_wake(&g_events);
}

void UmWmRolePoll(bool available)
{
#ifndef NOVA_WM_ROLE_TEST
    (void)available;
#else
    UINT32 session = available ? um_session_rid() : 0;
    g_session = session && um_session_signed_in(session) ? session : 0;

    UINT64 now = sched_ticks();
    if (g_owner) {
        if (g_revoked || g_owner->exited) return;
        if (g_owner->kill_pending || g_owner->session != g_session || now >= g_deadline) {
            g_revoked = true;
            waitq_wake(&g_events);
            if (!g_owner->kill_pending) {
                kprintf("[WM ROLE] revoking PID %u (%s)\n", g_owner->pid,
                        g_owner->session != g_session ? "session unavailable" : "control timeout");
                UmKill(g_owner, 1);
            }
        } else if (g_registered && !g_pending && now >= g_ping_at) {
            queue_ping(now);
        }
        return;
    }
    if (!g_session || g_launching || now < g_retry_at) return;
    g_launching = true;
    if (!UmSpawnWmRole(g_session)) UmWmRoleLaunchFinished(NULL);
#endif
}

static bool copy_reply(UINT64 address, UINT16 event, UINT64 sequence)
{
    NovaWmReply reply = {
        .size = sizeof(reply), .version = NOVA_WM_PROTOCOL_VERSION,
        .event = event, .epoch = g_epoch, .sequence = sequence, .session = g_session,
    };
    return NT_SUCCESS(CopyToUser((void *)(uintptr_t)address, &reply, sizeof(reply)));
}

static UINT64 sys_wm_ctl(UINT64 address, UINT64 size, UINT64 reply, UINT64 reply_size)
{
    UmProcess *p = UmCurrent();
    if (!p || p->wow || !p->wm_role) return ST_ACCESS_DENIED;
    NovaWmRequest q;
    if (size != sizeof(q)) return ST_INVALID_PARAMETER;
    if (!NT_SUCCESS(CopyFromUser(&q, (void *)(uintptr_t)address, sizeof(q))))
        return UM_STATUS_ACCESS_VIOLATION;
    if (q.version != NOVA_WM_PROTOCOL_VERSION) return ST_REVISION_MISMATCH;
    if (q.size != sizeof(q) || q.reserved ||
        q.operation < NOVA_WM_REGISTER || q.operation > NOVA_WM_ACK)
        return ST_INVALID_PARAMETER;
    if (q.wait_ms > NOVA_WM_WAIT_MAX_MS || (q.operation != NOVA_WM_WAIT && q.wait_ms))
        return ST_INVALID_PARAMETER;
    if (q.operation == NOVA_WM_ACK ? (reply || reply_size || !q.sequence)
                                       : (!reply || reply_size != sizeof(NovaWmReply) || q.sequence))
        return ST_INVALID_PARAMETER;
    if (q.operation == NOVA_WM_REGISTER ? q.epoch != 0 : q.epoch == 0)
        return ST_INVALID_PARAMETER;

    UINT64 until = sched_ticks() + (q.wait_ms + 9) / 10;
    for (;;) {
        UINT32 wake = waitq_gen(&g_events);
        DesktopLockAlone();
        if (g_owner != p || g_revoked || p->exited || p->kill_pending ||
            p->session != g_session || p->session != um_session_rid()) {
            DesktopUnlockAlone();
            return ST_ACCESS_DENIED;
        }
        UINT64 status = 0;
        if (q.operation == NOVA_WM_REGISTER) {
            if (g_registered) status = ST_INVALID_DEVICE_STATE;
            else if (!copy_reply(reply, NOVA_WM_EVENT_NONE, 0)) status = UM_STATUS_ACCESS_VIOLATION;
            else {
                g_registered = true;
                queue_ping(sched_ticks());
                kprintf("[WM ROLE] registered PID %u session %u epoch %llu\n",
                        p->pid, p->session, (unsigned long long)g_epoch);
            }
        } else if (!g_registered || q.epoch != g_epoch) {
            status = ST_INVALID_DEVICE_STATE;
        } else if (q.operation == NOVA_WM_ACK) {
            if (!g_delivered || q.sequence != g_pending) status = ST_INVALID_DEVICE_STATE;
            else {
                if (g_pending == 1)
                    kprintf("[WM ROLE] control acknowledged epoch %llu sequence 1\n",
                            (unsigned long long)g_epoch);
                g_pending = 0;
                g_delivered = false;
                g_ping_at = sched_ticks() + WM_HEARTBEAT_TICKS;
                g_deadline = g_ping_at + WM_WATCHDOG_TICKS;
            }
        } else if (g_pending) {
            if (!copy_reply(reply, NOVA_WM_EVENT_PING, g_pending)) status = UM_STATUS_ACCESS_VIOLATION;
            else g_delivered = true;
        } else {
            status = ST_TIMEOUT;
        }
        DesktopUnlockAlone();

        if (status != ST_TIMEOUT) return status;
        UINT64 now = sched_ticks();
        if (now >= until) return ST_TIMEOUT;
        if (um_stopping()) return ST_ACCESS_DENIED;
        waitq_wait(&g_events, wake, until - now);
    }
}

void UmWmRoleInstall(void)
{
    um_install(SYSCALL_NtNovaWmCtl, sys_wm_ctl);
}
