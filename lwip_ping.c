/*
 * Copyright (c) 2024, Texas Instruments Incorporated
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * *  Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 *
 * *  Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * *  Neither the name of Texas Instruments Incorporated nor the names of
 *    its contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS;
 * OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR
 * OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE,
 * EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */


#include <string.h>
#include <stdio.h>
#include "lwip/sockets.h"
#include "uart_term.h"
#include "errors.h"
#include "FreeRTOSConfig.h"
#include "osi_kernel.h"
#include "FreeRTOS.h"
#include "task.h"
#include "cmd_parser.h"

#include "lwip_ping.h"
#include "network_lwip.h"

#include "lwip/icmp.h"
#include "lwip/ip.h"
#include "lwip/ip4.h"
#include "lwip/raw.h"
#include "lwip/inet_chksum.h"
#include "lwip/netif.h"
#include "lwip/tcpip.h"
#include "lwip/timeouts.h"
#include "lwip/prot/icmp6.h"
#include "lwip/ip6.h"
#include "lwip/ip6_addr.h"

#define LWIP_PING_MAX_NUM_OF_SESSIONS   4

#define LWIP_PING_THREAD_PRIORITY       (tskIDLE_PRIORITY + 1)
#define LWIP_PING_THREAD_STACK_SIZE     512
#define LWIP_PING_THREAD_NAME           "LWIP_PING"

/* Slack on the ping task's wait for the lwIP thread to decide the attempt. The
 * deadline itself is enforced in the lwIP thread, so this only has to cover the
 * dispatch latency of the send and exists purely so a request that was never
 * dispatched cannot wedge the session. */
#define LWIP_PING_WAIT_GRACE_MS         250

typedef struct {
    struct icmp_echo_hdr hdr;
} ping_msg_t;

/* Fate of the request currently in flight. Every transition is made in the lwIP
 * thread -- the request going out, a reply arriving, and the deadline expiring
 * are all lwIP thread events -- so the attempt can only be decided once and
 * needs no locking. The ping task neither reads nor writes this; it just waits
 * to be told the attempt is over. */
typedef enum
{
    PING_ATTEMPT_IN_FLIGHT = 0,  /* request is out, no reply yet */
    PING_ATTEMPT_REPLIED,
    PING_ATTEMPT_TIMED_OUT,
    PING_ATTEMPT_SEND_FAILED     /* the request never left; nothing to wait for */
} ping_attempt_state_e;

typedef struct
{
    /* Session state */
    uint8_t is_running;
    /* User-defined ping parameters */
    PingParams_t params;
    /* Ping packets sent for this session */
    uint32_t packets_sent;
    /* Ping packets received for this session */
    uint32_t packets_received;
    /* IP in binary format (network representation) */
    ip_addr_t target_ip;
    /* Unique ICMP ID */
    uint16_t icmp_id;
    /* ICMP sequence number */
    uint16_t seqno;
    /* Ping session ID
     * Session ID is 1 based, and that's how it`s displayed to
     * the user.
     */
    uint16_t session_id;
    /* Session specific lwip raw pcb */
    struct raw_pcb *ping_pcb;
    /* Time the most recent echo request went out, for the round trip time */
    uint32_t send_time_ms;
    /* Time the session started, for the run time in the final report */
    uint32_t start_time_ms;
    /* Reply wait state, unused when params.wait_timeout_ms is 0 */
    ping_attempt_state_e attempt_state;
    /* Sequence number of the request in flight; only its reply is accepted */
    uint16_t awaited_seqno;
    /* Signalled by the lwIP thread once the attempt in flight is decided */
    OsiSyncObj_t reply_sync;
    /* Which operation failed, and lwIP's own code for it where there was one */
    pingReportError_e last_error;
    err_t last_lwip_error;
#ifdef CC3XXX_TESTTOOL
    pingReportHook_t report_hook;   /* NULL -> print the result instead */
    uint32_t token;
#endif
} lwip_ping_session_t;


lwip_ping_session_t lwip_ping_sessions[LWIP_PING_MAX_NUM_OF_SESSIONS] = {0};
static uint16_t ping_next_id = 0x1000;

#ifdef CC3XXX_TESTTOOL
pingReportHook_t lwip_ping_report_hook = NULL;

void lwip_ping_set_report_hook(pingReportHook_t hook)
{
    lwip_ping_report_hook = hook;
}

int32_t lwip_ping_set_token(int8_t session_id, uint32_t token)
{
    if ((session_id < 1) || (session_id > LWIP_PING_MAX_NUM_OF_SESSIONS))
    {
        return -1;
    }

    lwip_ping_sessions[session_id - 1].token = token;
    return 0;
}

int32_t lwip_ping_stop_by_token(uint32_t token)
{
    uint32_t i = 0;
    for (i = 0; i < LWIP_PING_MAX_NUM_OF_SESSIONS; i++)
    {
        if (lwip_ping_sessions[i].is_running && lwip_ping_sessions[i].token == token)
        {
            return lwip_ping_stop(lwip_ping_sessions[i].session_id);
        }
    }

    return -1;
}

static void lwip_ping_report(lwip_ping_session_t *ping_session, uint8_t is_final,
                             uint16_t seqno, uint32_t elapsed_ms)
{
    ping_report_t report;

    report.session_id       = ping_session->session_id;
    report.token            = ping_session->token;
    report.target_ip        = ping_session->target_ip;
    report.packets_sent     = ping_session->packets_sent;
    report.packets_received = ping_session->packets_received;
    report.seqno            = seqno;
    report.elapsed_ms       = elapsed_ms;
    report.is_final         = is_final;
    report.error            = ping_session->last_error;
    report.lwip_error       = ping_session->last_lwip_error;

    ping_session->report_hook(&report);
}

#endif

static void lwip_ping_sync_free(lwip_ping_session_t *ping_session)
{
    if (ping_session->reply_sync != NULL)
    {
        osi_SyncObjDelete(&ping_session->reply_sync);
        ping_session->reply_sync = NULL;
    }
}

/* A session that fails during init never reaches lwip_ping_deinit, so both the
 * final report the consumer waits for and the sync object cleanup have to come
 * from the failure site. */
static void lwip_ping_abort_session(lwip_ping_session_t *ping_session)
{
    lwip_ping_sync_free(ping_session);

#ifdef CC3XXX_TESTTOOL
    if (ping_session->report_hook != NULL)
    {
        lwip_ping_report(ping_session, 1, 0, 0);
    }
#endif
}

/* Called from the lwIP thread once the fate of the request in flight is known.
 * Waking the ping task matters for the send-failure case too: there is no reply
 * coming, so making it sit out the whole wait would just stall the session. */
static void lwip_ping_attempt_done(lwip_ping_session_t *ping_session,
                                   ping_attempt_state_e state)
{
    ping_session->attempt_state = state;

    if (ping_session->reply_sync != NULL)
    {
        osi_SyncObjSignal(&ping_session->reply_sync);
    }
}

/* Whether this reply is the one the attempt in flight is waiting for. With no
 * wait configured any reply carrying the session's ICMP id counts, whenever it
 * turns up, which is what this module did before the wait existed. */
static uint8_t lwip_ping_reply_is_awaited(lwip_ping_session_t *ping_session,
                                          uint16_t seqno)
{
    if (ping_session->params.wait_timeout_ms == 0)
    {
        return TRUE;
    }

    return ((ping_session->attempt_state == PING_ATTEMPT_IN_FLIGHT) &&
            (seqno == ping_session->awaited_seqno)) ? TRUE : FALSE;
}

/* Report the request in flight as lost. */
static void lwip_ping_report_timeout(lwip_ping_session_t *ping_session)
{
#ifdef CC3XXX_TESTTOOL
    if (ping_session->report_hook != NULL)
    {
        /* The whole wait is the elapsed time and the reply count did not move;
         * that pair is how a consumer sees the loss. */
        lwip_ping_report(ping_session, 0, ping_session->awaited_seqno,
                         ping_session->params.wait_timeout_ms);
    }
    else
#endif
    if (ping_session->params.flags & PING_PRINT_RESPONSES)
    {
        Report("\n\rping_session_id=%u: Request timed out: icmp_id=%u icmp_seq=%u\n\r",
               ping_session->session_id, ping_session->icmp_id,
               ping_session->awaited_seqno);
    }
}

/* Runs in the lwIP thread wait_timeout_ms after the request went out. The
 * deadline has to be enforced by something that runs whether or not a packet
 * arrives -- ping_recv only runs when one does, so on its own it could never
 * notice a request that drew no reply at all. */
static void lwip_ping_wait_timeout_cb(void *arg)
{
    lwip_ping_session_t *ping_session = (lwip_ping_session_t *)arg;

    if (ping_session->attempt_state != PING_ATTEMPT_IN_FLIGHT)
    {
        /* Already decided by a reply or a failed send. */
        return;
    }

    lwip_ping_attempt_done(ping_session, PING_ATTEMPT_TIMED_OUT);
    lwip_ping_report_timeout(ping_session);
}

/* Drop the pending deadline. Only called from the lwIP thread, so it cannot
 * race the callback it cancels. */
static void lwip_ping_wait_cancel(lwip_ping_session_t *ping_session)
{
    if (ping_session->params.wait_timeout_ms > 0)
    {
        sys_untimeout(lwip_ping_wait_timeout_cb, (void *)ping_session);
    }
}


void ping_session_task(void *arg);
uint8_t ping_recv(void *arg, struct raw_pcb *pcb, struct pbuf *p,
                  const ip_addr_t *addr);
void lwip_ping_deinit(void *args);
int8_t is_ip_addr_in_net_list(const ip_addr_t *addr);



static uint16_t ping_assign_cmp_id(void)
{
    if (ping_next_id == 0xFFFF)
    {
        ping_next_id = 0x1000;
    }
    return ping_next_id++;
}


static void ping_prepare(ping_msg_t *ping_msg, lwip_ping_session_t *ping_session)
{
    uint16_t i = 0;
    uint8_t *payload_ptr = NULL;

    ICMPH_TYPE_SET(&ping_msg->hdr, ICMP_ECHO);
    ICMPH_CODE_SET(&ping_msg->hdr, 0);
    ping_msg->hdr.chksum = 0;
    ping_msg->hdr.id = lwip_htons(ping_session->icmp_id);
    ping_msg->hdr.seqno = lwip_htons(ping_session->seqno);

    payload_ptr = (uint8_t *)(ping_msg + 1);
    for (i = 0; i < ping_session->params.payload_size; i++)
    {
        payload_ptr[i] = (uint8_t)(i % (UINT8_MAX + 1));
    }

    ping_msg->hdr.chksum = inet_chksum(ping_msg, sizeof(*ping_msg) + ping_session->params.payload_size);
}

/* session specific init routine */
static void lwip_ping_init(void *param)
{
    err_t err;
    BaseType_t xReturned;
    ip_addr_t source_ip;
    lwip_ping_session_t *ping_session = (lwip_ping_session_t *)param;

    ping_session->seqno = 0;
    ping_session->icmp_id = ping_assign_cmp_id();

    if (ping_session->params.ipv6)
    {
        memcpy(&ping_session->target_ip.u_addr.ip6,
               ping_session->params.target_ip.ipv6, 16);
        ping_session->target_ip.type = IPADDR_TYPE_V6;
        ip6_addr_assign_zone(&ping_session->target_ip.u_addr.ip6, IP6_UNICAST,
                             network_netif_find_by_ip6((const uint8_t *)ping_session->target_ip.u_addr.ip6.addr));

        ping_session->ping_pcb = raw_new_ip_type(IPADDR_TYPE_V6, IP6_NEXTH_ICMP6);
        if (ping_session->ping_pcb == NULL)
        {
            ping_session->is_running = FALSE;
            ping_session->last_error = PING_REPORT_ERR_PCB_ALLOC;
            Report("\n\rlwip_ping: ERROR! Failed to create ping pcb\n\r");
            lwip_ping_abort_session(ping_session);
            return;
        }

        /* lwIP computes the ICMPv6 pseudo-header checksum automatically */
        ping_session->ping_pcb->chksum_reqd = 1;
        ping_session->ping_pcb->chksum_offset = offsetof(struct icmp6_echo_hdr, chksum);

        memset(&source_ip, 0, sizeof(source_ip));
        source_ip.type = IPADDR_TYPE_V6;
        err = raw_bind(ping_session->ping_pcb, &source_ip);
    }
    else
    {
        ping_session->target_ip.type = IPADDR_TYPE_V4;
        ping_session->target_ip.u_addr.ip4.addr = htonl((unsigned int)ping_session->params.target_ip.ipv4);

        ping_session->ping_pcb = raw_new(IP_PROTO_ICMP);
        if (ping_session->ping_pcb == NULL)
        {
            ping_session->is_running = FALSE;
            ping_session->last_error = PING_REPORT_ERR_PCB_ALLOC;
            Report("\n\rlwip_ping: ERROR! Failed to create ping pcb\n\r");
            lwip_ping_abort_session(ping_session);
            return;
        }

        memset(&source_ip, 0, sizeof(source_ip));  /* ensure type=IPADDR_TYPE_V4 */
        source_ip.u_addr.ip4.addr = htonl((unsigned int)ping_session->params.source_ip.ipv4);
        if ((source_ip.u_addr.ip4.addr != 0) && (is_ip_addr_in_net_list(&source_ip) != 0))
        {
            raw_remove(ping_session->ping_pcb);
            ping_session->is_running = FALSE;
            ping_session->last_error = PING_REPORT_ERR_NOT_PERMITTED;
            Report("\n\rlwip_ping: ERROR! Source IP address is not in netlist.\n\r");
            lwip_ping_abort_session(ping_session);
            return;
        }

        err = raw_bind(ping_session->ping_pcb, &source_ip);
    }
    if (err != ERR_OK)
    {
        raw_remove(ping_session->ping_pcb);
        ping_session->is_running = FALSE;
        ping_session->last_error = PING_REPORT_ERR_BIND;
        ping_session->last_lwip_error = err;
        Report("\n\rlwip_ping: ERROR! Failed to bind raw pcb\n\r");
        lwip_ping_abort_session(ping_session);
        return;
    }

    raw_recv(ping_session->ping_pcb, ping_recv, ping_session);

    xReturned = xTaskCreate(ping_session_task,
                            LWIP_PING_THREAD_NAME,
                            LWIP_PING_THREAD_STACK_SIZE,
                            ping_session,
                            LWIP_PING_THREAD_PRIORITY,
                            NULL);
    
    if (xReturned != pdPASS)
    {
        raw_remove(ping_session->ping_pcb);
        ping_session->is_running = FALSE;
        ping_session->last_error = PING_REPORT_ERR_OTHER;
        Report("\n\rlwip_ping: ERROR! Failed to create ping thread\n\r");
        lwip_ping_abort_session(ping_session);
    }
}

uint8_t ping_recv(void *arg, struct raw_pcb *pcb, struct pbuf *p, const ip_addr_t *addr)
{
    lwip_ping_session_t *ping_session = (lwip_ping_session_t *)arg;

    if (ping_session->params.ipv6)
    {
        /* lwIP restores the IPv6 header before calling raw_input, so
         * p->payload points to the IPv6 header; skip it to reach ICMPv6. */
        struct icmp6_echo_hdr *iecho6 = (struct icmp6_echo_hdr *)((uint8_t *)p->payload + IP6_HLEN);

        if (p->len >= sizeof(struct icmp6_echo_hdr) + IP6_HLEN)
        {
            if ((iecho6->id == lwip_htons(ping_session->icmp_id)) &&
                (iecho6->type == ICMP6_TYPE_EREP))
            {
                uint16_t seqno = lwip_ntohs(iecho6->seqno);
                uint32_t rtt_ms;

                /* The packet is ours by ICMP id, so consume it either way, but
                 * a reply to a request whose wait already expired has been
                 * reported as a loss and must not be counted now. */
                if (!lwip_ping_reply_is_awaited(ping_session, seqno))
                {
                    pbuf_free(p);
                    return 1;
                }

                ping_session->packets_received++;
                rtt_ms = osi_GetTimeMS() - ping_session->send_time_ms;
                lwip_ping_wait_cancel(ping_session);
                lwip_ping_attempt_done(ping_session, PING_ATTEMPT_REPLIED);
#ifdef CC3XXX_TESTTOOL
                if (ping_session->report_hook != NULL)
                {
                    lwip_ping_report(ping_session, 0, seqno, rtt_ms);
                }
                else
#endif
                if (ping_session->params.flags & PING_PRINT_RESPONSES)
                {
                    Report("\n\rping_session_id=%u: %u bytes from %s: icmp_id=%u icmp_seq=%u time=%u ms\n\r",
                           ping_session->session_id,
                           ping_session->params.payload_size + sizeof(struct icmp6_echo_hdr),
                           ipaddr_ntoa(addr),
                           lwip_ntohs(iecho6->id),
                           seqno,
                           (unsigned)rtt_ms);
                }

                pbuf_free(p);
                return 1;
            }
        }
        return 0;
    }

    /* IPv4: p->payload includes the IP header */
    {
        struct ip_hdr *iph = (struct ip_hdr *)p->payload;
        uint16_t iphdr_len = IPH_HL(iph) * 4;
        struct icmp_echo_hdr *iecho = (struct icmp_echo_hdr *)((uint8_t *)p->payload + iphdr_len);

        if (p->tot_len >= sizeof(struct icmp_echo_hdr) + sizeof(struct ip_hdr))
        {
            if ((iecho->id == lwip_htons(ping_session->icmp_id)) &&
                (ICMPH_TYPE(iecho) == ICMP_ER))
            {
                uint16_t seqno = lwip_ntohs(iecho->seqno);
                uint32_t rtt_ms;

                /* The packet is ours by ICMP id, so consume it either way, but
                 * a reply to a request whose wait already expired has been
                 * reported as a loss and must not be counted now. */
                if (!lwip_ping_reply_is_awaited(ping_session, seqno))
                {
                    pbuf_free(p);
                    return 1;
                }

                ping_session->packets_received++;
                rtt_ms = osi_GetTimeMS() - ping_session->send_time_ms;
                lwip_ping_wait_cancel(ping_session);
                lwip_ping_attempt_done(ping_session, PING_ATTEMPT_REPLIED);
#ifdef CC3XXX_TESTTOOL
                if (ping_session->report_hook != NULL)
                {
                    lwip_ping_report(ping_session, 0, seqno, rtt_ms);
                }
                else
#endif
                if (ping_session->params.flags & PING_PRINT_RESPONSES)
                {
                    Report("\n\rping_session_id=%u: %u bytes from %s: icmp_id=%u icmp_seq=%u time=%u ms\n\r",
                           ping_session->session_id,
                           ping_session->params.payload_size + sizeof(struct icmp_echo_hdr),
                           ipaddr_ntoa(addr),
                           lwip_ntohs(iecho->id),
                           seqno,
                           (unsigned)rtt_ms);
                }

                pbuf_free(p);
                return 1;
            }
        }
    }

    return 0;
}

/* Sent from LWIP thread */
void lwip_ping_send(void *ctx)
{
    struct pbuf *p = NULL;
    lwip_ping_session_t *ping_session = (lwip_ping_session_t *)ctx;
    err_t err;

    /* A previous attempt's deadline can still be pending if the ping task gave
     * up waiting early; only one may ever be outstanding. */
    lwip_ping_wait_cancel(ping_session);
    ping_session->attempt_state = PING_ATTEMPT_IN_FLIGHT;

    if (ping_session->params.ipv6)
    {
        p = pbuf_alloc(PBUF_IP,
                       sizeof(struct icmp6_echo_hdr) + ping_session->params.payload_size,
                       PBUF_RAM);
        if (!p)
        {
            ping_session->last_error = PING_REPORT_ERR_OTHER;
            lwip_ping_attempt_done(ping_session, PING_ATTEMPT_SEND_FAILED);
            return;
        }

        if ((p->len == p->tot_len) && (p->next == NULL))
        {
            struct icmp6_echo_hdr *iecho6 = (struct icmp6_echo_hdr *)p->payload;
            uint8_t *payload_ptr = (uint8_t *)(iecho6 + 1);
            uint16_t i;

            iecho6->type   = ICMP6_TYPE_EREQ;
            iecho6->code   = 0;
            iecho6->chksum = 0; /* filled by lwIP via chksum_reqd */
            iecho6->id     = lwip_htons(ping_session->icmp_id);
            iecho6->seqno  = lwip_htons(ping_session->seqno);

            for (i = 0; i < ping_session->params.payload_size; i++)
            {
                payload_ptr[i] = (uint8_t)(i % (UINT8_MAX + 1));
            }

            err = raw_sendto(ping_session->ping_pcb, p, &ping_session->target_ip);
            if (err != ERR_OK)
            {
                ping_session->last_error = PING_REPORT_ERR_SEND;
                ping_session->last_lwip_error = err;
                lwip_ping_attempt_done(ping_session, PING_ATTEMPT_SEND_FAILED);
                pbuf_free(p);
                return;
            }
            /* Taken after the send so the round trip time the reply reports
             * excludes the time spent building the request. */
            ping_session->send_time_ms = osi_GetTimeMS();
            /* seqno still holds what went into the header; the reply carrying
             * it is the only one this attempt will accept. */
            ping_session->awaited_seqno = ping_session->seqno;
            ping_session->packets_sent++;
            ping_session->seqno++;

            /* Arm the deadline from the same thread that will decide the
             * attempt, so the reply and the timeout cannot both claim it. */
            if (ping_session->params.wait_timeout_ms > 0)
            {
                sys_timeout(ping_session->params.wait_timeout_ms,
                            lwip_ping_wait_timeout_cb, (void *)ping_session);
            }
        }

        pbuf_free(p);
        return;
    }

    /* Allocate according to payload size */
    p = pbuf_alloc(PBUF_IP,
                   sizeof(struct icmp_echo_hdr) + ping_session->params.payload_size,
                   PBUF_RAM);
    if (!p)
    {
        ping_session->last_error = PING_REPORT_ERR_OTHER;
        lwip_ping_attempt_done(ping_session, PING_ATTEMPT_SEND_FAILED);
        return;
    }

    if ((p->len == p->tot_len) && (p->next == NULL))
    {
        ping_msg_t *ping_msg = (ping_msg_t *)p->payload;

        ping_prepare(ping_msg, ping_session);

        err = raw_sendto(ping_session->ping_pcb, p, &ping_session->target_ip);
        if (err != ERR_OK)
        {
            ping_session->last_error = PING_REPORT_ERR_SEND;
            ping_session->last_lwip_error = err;
            lwip_ping_attempt_done(ping_session, PING_ATTEMPT_SEND_FAILED);
            pbuf_free(p);
            return;
        }
        /* Taken after the send so the round trip time the reply reports
         * excludes the time spent building the request. */
        ping_session->send_time_ms = osi_GetTimeMS();
        /* seqno still holds what went into the header; the reply carrying it
         * is the only one this attempt will accept. */
        ping_session->awaited_seqno = ping_session->seqno;
        ping_session->packets_sent++;
        ping_session->seqno++;

        /* Arm the deadline from the same thread that will decide the attempt,
         * so the reply and the timeout cannot both claim it. */
        if (ping_session->params.wait_timeout_ms > 0)
        {
            sys_timeout(ping_session->params.wait_timeout_ms,
                        lwip_ping_wait_timeout_cb, (void *)ping_session);
        }
    }

    pbuf_free(p);
}

static void ping_send(lwip_ping_session_t *ping_session)
{
    err_t err;

    err = tcpip_callback(lwip_ping_send, (void *)ping_session);
    if (err != ERR_OK)
    {
        Report("\n\rlwip_ping: ERROR ! Failed to send ping\n\r");
    }
}

void ping_session_task(void *arg)
{
    lwip_ping_session_t *session = (lwip_ping_session_t *)arg;
    uint32_t wait_ms = session->params.wait_timeout_ms;

    Report("\n\rPING %s %d bytes of data.\n\r",
           ipaddr_ntoa(&session->target_ip),
           session->params.payload_size);

    /* Start sending until session is stopped or if count is not 0 (infinite) and is reached */
    while ((session->is_running) &&
            (((session->params.count > 0) && (session->packets_sent < session->params.count)) ||
             (session->params.count == 0)))
    {
        uint32_t attempt_start_ms = osi_GetTimeMS();
        uint32_t attempt_ms;

        if (wait_ms > 0)
        {
            /* Cleared before the request goes out so a reply that beats this
             * task to the wait is still seen: the sync object is a semaphore,
             * so the signal is remembered rather than lost. */
            osi_SyncObjClear(&session->reply_sync);
        }

        ping_send(session);

        if (wait_ms > 0)
        {
            /* The lwIP thread signals once the attempt has been decided -- by a
             * reply, by the deadline, or by a send that failed -- and has done
             * the reporting for it. Nothing is interpreted here, so the task
             * never has to agree with the lwIP thread about the attempt state.
             * The bound is only a liveness net for a request that was never
             * dispatched at all. */
            osi_SyncObjWait(&session->reply_sync, wait_ms + LWIP_PING_WAIT_GRACE_MS);
        }

        /* The interval is measured from the request, not from the reply, so the
         * send cadence stays at one request per interval however long the reply
         * took -- the same way the coro ping task and both Linux and Windows
         * ping pace themselves. A wait that outlasts the interval simply leaves
         * nothing to sleep off. */
        attempt_ms = osi_GetTimeMS() - attempt_start_ms;
        if (attempt_ms < session->params.interval_time_ms)
        {
            uint32_t remaining_ms = session->params.interval_time_ms - attempt_ms;

            os_sleep(remaining_ms / 1000, (remaining_ms % 1000) * 1000);
        }
    }

    /* Clean the session running flag in case count is reached.
     * Note: This is not required if count is 0 (infinite).
     */
    if ((session->params.count > 0) &&
        (session->packets_sent == session->params.count))
    {
        session->is_running = FALSE;
    }

    tcpip_callback(lwip_ping_deinit, (void *)session);

    vTaskDelete(NULL);
}

int32_t lwip_ping_start(PingParams_t *ping_params)
{
    int i;
    uint8_t found = FALSE;

    /* Find available slot for ping session */
    for (i = 0; i < LWIP_PING_MAX_NUM_OF_SESSIONS; i++)
    {
        if (!lwip_ping_sessions[i].is_running)
        {
            found = TRUE; /* Found available slot */

            os_memset(&lwip_ping_sessions[i],
                      0, sizeof(lwip_ping_sessions[i]));

            os_memcpy(&lwip_ping_sessions[i].params,
                      ping_params, sizeof(PingParams_t));

            lwip_ping_sessions[i].is_running = TRUE;
            lwip_ping_sessions[i].session_id = i + 1;
            lwip_ping_sessions[i].last_error = PING_REPORT_OK;
            lwip_ping_sessions[i].last_lwip_error = ERR_OK;
            lwip_ping_sessions[i].start_time_ms = osi_GetTimeMS();
#ifdef CC3XXX_TESTTOOL
            lwip_ping_sessions[i].report_hook = lwip_ping_report_hook;
#endif
            /* Only a session that waits for its replies needs the sync object,
             * and only it pays for one. */
            if (ping_params->wait_timeout_ms > 0)
            {
                if (osi_SyncObjCreate(&lwip_ping_sessions[i].reply_sync) != OSI_OK)
                {
                    lwip_ping_sessions[i].reply_sync = NULL;
                    lwip_ping_sessions[i].is_running = FALSE;
                    Report("\n\rlwip_ping: ERROR! Failed to create reply sync object\n\r");
                    return -1;
                }
            }
            break;
        }
    }

    if (found)
    {
        tcpip_callback(lwip_ping_init, (void *)&lwip_ping_sessions[i]);
        /* Allow lwip_ping_init to be triggered safely */
        os_sleep(0, 50);
        return lwip_ping_sessions[i].session_id;
    }
    else
    {
        Report("\n\rlwip_ping: Num of sessions exceeded, max num = %d\n\r",
               LWIP_PING_MAX_NUM_OF_SESSIONS);
        return -1;
    }
}

void lwip_ping_deinit(void *args)
{
    lwip_ping_session_t *ping_session = (lwip_ping_session_t *)args;

    raw_remove(ping_session->ping_pcb);
    lwip_ping_wait_cancel(ping_session);

    /* Safe here: the ping task posts this callback as the last thing it does
     * and never touches the sync object again, and with the pcb removed and the
     * deadline cancelled nothing in this thread can reach it either. */
    lwip_ping_sync_free(ping_session);

#ifdef CC3XXX_TESTTOOL
    if (ping_session->report_hook != NULL)
    {
        lwip_ping_report(ping_session, 1, ping_session->seqno,
                         osi_GetTimeMS() - ping_session->start_time_ms);
    }
    else
#endif
    if (ping_session->params.flags & PING_PRINT_REPORT)
    {
        Report("\n\r--- %s ping statistics (ping session id: %d) ---\n\r"
               "%u packets transmitted, %u received, %u%% packet loss\n\r",
               ipaddr_ntoa(&ping_session->target_ip),
               ping_session->session_id,
               ping_session->packets_sent,
               ping_session->packets_received,
               ping_session->packets_sent > 0 ?
               (ping_session->packets_sent - ping_session->packets_received) * 100 / ping_session->packets_sent : 0);
    }

    if (ping_session->params.ping_deinit_callback)
    {
        ping_results_report_t results;

        results.target_ip = ping_session->target_ip;
        results.session_id = ping_session->session_id;
        results.packets_sent = ping_session->packets_sent;
        results.packets_received = ping_session->packets_received;

        ping_session->params.ping_deinit_callback((void *)&results);
    }
}

int32_t lwip_ping_stop(int8_t session_id)
{
    /* Validate session number
     * Note: session id is 1 based for this module.
     *       Callers should use 1 based session ids.
     */
    if (session_id < 0 || 
       (session_id > LWIP_PING_MAX_NUM_OF_SESSIONS + 1))
    {
        return -1;
    }

    if (session_id == 0)
    {
        // Print information regarding which sessions are active
        for (uint8_t i = 0; i < LWIP_PING_MAX_NUM_OF_SESSIONS; i++)
        {
            if (lwip_ping_sessions[i].is_running)
            {
                Report("\n\rPing session %d is running\n\r",
                       lwip_ping_sessions[i].session_id);
            }
        }
        return 0;
    }
    else
    {
        if (lwip_ping_sessions[session_id - 1].is_running)
        {
            lwip_ping_sessions[session_id - 1].is_running = FALSE;
            return 0;
        }
        else
        {
            Report("\n\rlwip_ping: Ping session %d is not running\n\r", session_id);
            return -1;
        }
    }
}

