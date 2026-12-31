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
#include "cmd_parser.h"
#include "uart_term.h"
#include "errors.h"
#include "FreeRTOSConfig.h"
#include "osi_kernel.h"
#include "FreeRTOS.h"
#include "task.h"
#include "network_lwip.h"


#include "lwip/opt.h"
#include "lwip/sys.h"
#include "lwip/tcp.h"
#include "lwip/tcpip.h"
#include "lwip/ip_addr.h"
#include "lwip/tcp.h"
#include "lwip/ip_addr.h"
#include "lwip/igmp.h"
#include "lwip/netif.h"
#include "lwip/tcpbase.h"
#include "lwip/ip6_addr.h"
#ifndef INET6_ADDRSTRLEN
#define INET6_ADDRSTRLEN 46
#endif
#include "lwip_iperf_examples.h"


#define IPERF_LWIP_SERVER_DURATION_MS 10000 // Test duration (10 seconds)
#define IPERF_LWIP_MAX_FORMAT_RATE_LENGTH  20

extern session_conn_t iperf_session[];

// Forward declarations
static void iperflwip_server_udp_init(void *param);
int32_t iperflwip_udp_server_start(void* args);
static void iperf_report_timer_cb(TimerHandle_t t);
static void iperflwip_report(void *arg);

extern void format_bps(double bps, char *output, size_t size);
static void  lwiperf_udp_server_recv(void *arg, struct udp_pcb *pcb,
        struct pbuf *p, const ip_addr_t *addr, u16_t port);
void udp_server_stop(session_conn_t* session_con);
static void iperflwip_udp_server_stop(void *arg);
static void iperflwip_udp_server_close(session_conn_t *session_con);
static void iperflwip_udp_server_remove_pcb(void *arg);


static void iperflwip_server_udp_init(void *param)
{
    err_t err;
    bool is_multicast = false;

    session_conn_t* session_con = param;
    session_con->actualTestdurationMs = 0;
    session_con->actualNumOfDurations = 0;
    session_con->conn_pcb_udp = NULL;
    session_con->report_task_handle = NULL;
    session_con->total_bytes = 0;
    session_con->bytes_per_period = 0;
    session_con->poll_count = 0;
    session_con->previous_time = osi_GetTimeMS();
    session_con->start_time = osi_GetTimeMS();

    session_con->src_port = session_con->lwipConfig.destOrLocalPortNumber;

    if (session_con->lwipConfig.ipv6) {
        memcpy(&session_con->src_ip.u_addr.ip6, session_con->lwipConfig.ipAddr.ipv6, 16);
        session_con->src_ip.type = IPADDR_TYPE_V6;

        // Not implemented
        if (ip6_addr_ismulticast(&session_con->src_ip.u_addr.ip6))
        {
            Report("\n\riperflwip_server: ERROR ! IPv6 multicast receive is not supported.\n\r");
            session_con->last_error = IPERF_REPORT_ERR_UNSUPPORTED;
            session_con->is_running = false;
            return;
        }

        ip6_addr_assign_zone(&session_con->src_ip.u_addr.ip6, IP6_UNICAST, (struct netif *)network_get_sta_if());
        session_con->conn_pcb_udp = udp_new_ip_type(IPADDR_TYPE_V6);
    } else {
        memset(&session_con->src_ip, 0, sizeof(session_con->src_ip)); /* ensure type=IPADDR_TYPE_V4 */
        session_con->src_ip.u_addr.ip4.addr = htonl((unsigned int )session_con->lwipConfig.ipAddr.ipv4);
        is_multicast = ip4_addr_ismulticast(&session_con->src_ip.u_addr.ip4);

        // A group address (multicast) is never a local netif address
        if (!is_multicast && (session_con->src_ip.u_addr.ip4.addr != 0) &&
            (is_ip_addr_in_net_list(&session_con->src_ip) != 0))
        {
            Report("\n\riperflwip_server: ERROR: ERROR! Source IP address is not in netlist.\n\r");
            session_con->last_error = IPERF_REPORT_ERR_NOT_PERMITTED;
            return;
        }
        session_con->conn_pcb_udp = udp_new_ip_type(IPADDR_TYPE_V4);
    }
    if (session_con->conn_pcb_udp == NULL) {
        Report("\n\riperflwip_server: ERROR ! Failed to create pcb (free heap: %u bytes)\n", (unsigned)osi_GetFreeHeapSize());
        session_con->last_error = IPERF_REPORT_ERR_PCB_ALLOC;
        return;
    }

    err = udp_bind(session_con->conn_pcb_udp, &session_con->src_ip, session_con->src_port);
    if(err != ERR_OK){
        Report("\n\riperflwip_server: ERROR ! udp_bind, port is in use\n");
        session_con->last_error = IPERF_REPORT_ERR_BIND;
        session_con->last_lwip_error = err;
        udp_remove(session_con->conn_pcb_udp);
        session_con->conn_pcb_udp = NULL;
        return;
    }

    if (is_multicast)
    {
        /* The join is required, a bind alone receives no group traffic.
         * The ANY address joins every IGMP netif.
         * Limitation: a role down frees the group (netif_remove) and
         * nothing re-joins on role up */
        err = igmp_joingroup(IP4_ADDR_ANY4, &session_con->src_ip.u_addr.ip4);

        if (err != ERR_OK)
        {
            Report("\n\riperflwip_server: ERROR ! multicast join failed (err %d)\n\r", (int)err);
            session_con->last_error = IPERF_REPORT_ERR_MCAST_JOIN;
            session_con->last_lwip_error = err;
            /* igmp_joingroup does not undo netifs it already joined. This
             * leave also decrements another session's use of the group */
            (void)igmp_leavegroup(IP4_ADDR_ANY4, &session_con->src_ip.u_addr.ip4);
            udp_remove(session_con->conn_pcb_udp);
            session_con->conn_pcb_udp = NULL;
            session_con->is_running = false;
            return;
        }

        session_con->is_multicast_joined = true;
    }

    udp_recv(session_con->conn_pcb_udp, lwiperf_udp_server_recv,(void*) session_con);


    session_con->total_bytes = 0;
    session_con->is_running = true;
    session_con->actualTestdurationMs = 0;


}

static void iperflwip_server_udp_init_cb(void *param)
{
    session_conn_t *session_con = param;

    iperflwip_server_udp_init(session_con);
    osi_SyncObjSignal(&session_con->initSyncObj);
}


static void  lwiperf_udp_server_recv(void *arg, struct udp_pcb *pcb,
        struct pbuf *p, const ip_addr_t *addr, u16_t port)
{
    session_conn_t *session_con = (session_conn_t *)arg;

    LWIP_ASSERT("pcb mismatch", session_con->conn_pcb_udp == pcb);

    if (p == NULL) {
        /* connection closed -> test done */
        Report("\n\rlwiperf_udp_server_recv: null buffer received\n");
        iperflwip_udp_server_stop(session_con);
        return;
    }

    if(!session_con->udp_server_first_packet_recv)
    {
        session_con->udp_server_first_packet_recv = 1;
        //in case it is the first packet, start counting
        session_con->previous_time = osi_GetTimeMS();
        session_con->start_time = osi_GetTimeMS();
        if ( session_con->lwipConfig.period)
        {
            session_con->actualTestdurationMs = session_con->lwipConfig.period * 1000;
        }
        else if(session_con->lwipConfig.timeout >= (uint32_t)99999)
        {
            session_con->actualTestdurationMs = IPERF_LWIP_SERVER_DURATION_MS * 1000;
        }
        else
        {
            session_con->actualTestdurationMs = session_con->lwipConfig.timeout*1000;//sec to ms
        }

        if (session_con->lwipConfig.period > 0)
        {
            session_con->report_task_handle = xTimerCreate("udp_srv_rpt",
                pdMS_TO_TICKS(session_con->actualTestdurationMs),
                pdTRUE, session_con, iperf_report_timer_cb);
            if (session_con->report_task_handle)
                xTimerStart(session_con->report_task_handle, 0);
        }

        Report("Server listening on port:%d, packet recv from remote %s:%d\n",
                    pcb->local_port,
                    ipaddr_ntoa(addr),
                    port);

    }

    struct pbuf *q = p;
    if (q->len >= sizeof(struct iperf_udp_hdr)){
        struct iperf_udp_hdr *hdr = (struct iperf_udp_hdr *)p->payload;
        int32_t seq = lwip_ntohl(hdr->id);
        if (seq < 0) {
            Report("\n\rUDP FIN received from %s:%d",
                    ipaddr_ntoa(addr), port);
            iperflwip_udp_server_stop(session_con);
        } else {
            session_con->packet_count++;
            session_con->total_bytes += q->tot_len;
            session_con->bytes_per_period += q->tot_len;
        }
    }
    // Optional: echo back the received packet (iperf expects no response)
    // udp_sendto(pcb, p, addr, port);

    pbuf_free(p);

}

static void iperf_report_timer_cb(TimerHandle_t t)
{
    tcpip_callback(iperflwip_report, pvTimerGetTimerID(t));
}

// Timer expired -> test done
static void iperflwip_report(void* arg)
{
    double secondsFromStart;
    double durationInSecond;
    uint32_t current_time;
    double bps;
    char ratestr[IPERF_LWIP_MAX_FORMAT_RATE_LENGTH];
    session_conn_t* session_con = (session_conn_t*)arg;

    char tag[24];
    snprintf(tag, sizeof(tag), "[UDP:%u] [%d]",
             (unsigned)session_con->lwipConfig.destOrLocalPortNumber,
             session_con->process_num);

    if (session_con->is_running && session_con->conn_pcb_udp != NULL)
    {
        session_con->actualNumOfDurations++;
        current_time = osi_GetTimeMS();
        uint32_t delta_ms = current_time - session_con->previous_time;
        durationInSecond = (double)delta_ms / 1000.0;
        bps = ((double)session_con->bytes_per_period * 8.0) / durationInSecond;

        if(session_con->lwipConfig.period)
        {
#ifdef CC3XXX_TESTTOOL
            if (session_con->report_hook != NULL)
            {
                session_con->report_hook(session_con, 0,
                                         session_con->bytes_per_period,
                                         delta_ms, (uint64_t)bps);
            }
            else
#endif
            {
                format_bps(bps,ratestr, sizeof(ratestr));
                Report("\n\r%s %s", tag, ratestr);
            }
        }
        session_con->previous_time = osi_GetTimeMS();

        session_con->bytes_per_period = 0;

        if (!session_con->is_req_to_abort_test &&  ((session_con->lwipConfig.timeout >= 99999) ||
                (session_con->lwipConfig.timeout*1000 > (session_con->actualTestdurationMs* session_con->actualNumOfDurations))))
        {
            /* timer is auto-reload - nothing to do */
        }
        else
        {
            uint32_t  curr_time = osi_GetTimeMS();
            secondsFromStart = ((double)(curr_time - session_con->start_time));
            if(secondsFromStart > 0)
            {
                secondsFromStart=secondsFromStart/1000.0;
                bps = ((session_con->total_bytes * 8.0)/secondsFromStart);
#ifdef CC3XXX_TESTTOOL
                if (session_con->report_hook != NULL)
                {
                    session_con->report_hook(session_con, 1,
                                             session_con->total_bytes,
                                             curr_time - session_con->start_time,
                                             (uint64_t)bps);
                }
                else
#endif
                {
                    char sec_str[16];
                    char mbps_str[16];
                    fmt_double_2dp(secondsFromStart, sec_str,  sizeof(sec_str));
                    fmt_double_2dp(bps / 1e6,        mbps_str, sizeof(mbps_str));
                    format_bps(bps,ratestr, sizeof(ratestr));
                    Report("\n\r%s Test complete  %lu bytes  %s sec  %s",
                           tag, (unsigned long)session_con->total_bytes, sec_str, ratestr);
                    Report("\n\riperf UDP %s :  %lu total bytes duration :%lu sec  %s Mbps",
                           session_con->is_server ? "server" : "client",
                           (unsigned long)session_con->total_bytes,
                           (unsigned long)secondsFromStart,
                           mbps_str);
                }
            }
            else
            {
                Report("\n\r%s Test finished\n", tag);
            }
            iperflwip_udp_server_close(session_con);

            if(session_con->stopSyncObj != NULL)
            {
                osi_SyncObjSignal(&session_con->stopSyncObj);
            }
        }
    }
    else
    {
        /* session already closed - ignore */
    }

}

void udp_server_stop(session_conn_t* session_con)
{
    tcpip_callback(iperflwip_udp_server_stop, session_con);
}

static void iperflwip_udp_server_stop(void *arg)
{
    session_conn_t *session_con = arg;

    if (session_con->is_running == 0)
    {
        if (session_con->stopSyncObj != NULL)
            osi_SyncObjSignal(&session_con->stopSyncObj);
        return;
    }
    if (session_con->is_req_to_abort_test)
        return;
    session_con->is_req_to_abort_test = 1;
    tcpip_callback(session_con->iperf_reportFunc, session_con);
}

/*
 * ZC RX drain pattern — why it is needed
 * ----------------------------------------
 * Every incoming Ethernet frame is wrapped in a zero-copy (ZC) pbuf that holds a
 * slot in RX_POOL and a WiFi RX buffer handle.  The slot is released only when
 * lwIP calls rx_pbuf_free_custom(), which is the pbuf's custom_free_function.
 *
 * Race condition at PCB close:
 *   network_recv() posts each frame to tcpip_thread via tcpip_input().  tcpip_input()
 *   enqueues an INPKT message in the tcpip_mbox and returns immediately — it does NOT
 *   wait for the message to be processed.
 *
 *   When the application closes a session, it posts a CALLBACK message to tcpip_thread
 *   (via tcpip_callback).  Because INPKT and CALLBACK messages share the same mbox and
 *   are processed strictly in order, the CALLBACK that calls udp_remove() runs AFTER
 *   any INPKT messages that were already queued.  However, if network_recv() is fast
 *   enough to enqueue more INPKT messages *between* the CALLBACK being posted and it
 *   being processed, those later messages will be in the mbox when udp_remove() runs.
 *   In practice, during a high-rate iperf run, many INPKT messages can accumulate —
 *   we observed up to 59 at once.
 *
 *   After udp_remove() executes, any subsequent INPKT messages for the removed port hit
 *   udp_input()'s no-match path.  That path calls pbuf_free(p), which should invoke
 *   rx_pbuf_free_custom(), but empirically does NOT — the 59 ZC slots remain permanently
 *   stuck.  The exact lwIP-level root cause is unknown; the behavior appears specific to
 *   this PCB-removal race scenario (random UDP to a never-existing port works correctly).
 *
 * Fix — deferred PCB removal:
 *   Instead of calling udp_remove() immediately, keep the PCB alive for one more
 *   tcpip_thread turn by installing a lightweight drain recv callback that just calls
 *   pbuf_free(p).  Then post udp_remove() as the *next* tcpip_callback.  By the time
 *   iperflwip_udp_server_remove_pcb() runs, all INPKT messages that were in the mbox
 *   at close time have already been dispatched to drain_recv (which safely frees the
 *   ZC pbuf via the normal recv path), so the pool is fully recovered.
 *
 * The same pattern is applied to UDP client close and TCP client abort close.
 */

typedef struct {
    struct udp_pcb *pcb;
    uint32_t       count;
    int            process_num;
    uint16_t       port;
} udp_drain_ctx_t;

/* Drain recv: called for any pbufs that arrive between close and udp_remove.
 * Frees them immediately so ZC slots are returned to the pool. */
static void lwiperf_udp_server_drain_recv(void *arg, struct udp_pcb *pcb,
                                           struct pbuf *p, const ip_addr_t *addr, u16_t port)
{
    udp_drain_ctx_t *ctx = (udp_drain_ctx_t *)arg;
    LWIP_UNUSED_ARG(pcb);
    LWIP_UNUSED_ARG(addr);
    LWIP_UNUSED_ARG(port);
    ctx->count++;
    pbuf_free(p);
}

/* Deferred PCB removal: runs as a tcpip_callback one cycle after close so
 * all INPKT messages that were already queued in the mbox are dispatched
 * to drain_recv above before the PCB is freed. */
static void iperflwip_udp_server_remove_pcb(void *arg)
{
    udp_drain_ctx_t *ctx = (udp_drain_ctx_t *)arg;
    if (ctx->count > 0) {
        Report("\r\n[UDP-DRAIN][%d:%u] freed %lu orphaned ZC pbufs after PCB close",
               ctx->process_num, (unsigned)ctx->port, (unsigned long)ctx->count);
    }
    udp_remove(ctx->pcb);
    os_free(ctx);
}

static void iperflwip_udp_server_close(session_conn_t *session_con)
{
    session_con->is_running = false;

    if (session_con->report_task_handle != NULL)
    {
        xTimerStop(session_con->report_task_handle, 0);
        xTimerDelete(session_con->report_task_handle, 0);
        session_con->report_task_handle = NULL;
    }

    if (session_con->is_multicast_joined)
    {
        /* Returns ERR_VAL for a netif whose group was already freed by a
         * role down, the result is ignored */
        (void)igmp_leavegroup(IP4_ADDR_ANY4, &session_con->src_ip.u_addr.ip4);
        session_con->is_multicast_joined = false;
    }

    if (session_con->conn_pcb_udp != NULL) {
        udp_drain_ctx_t *ctx = (udp_drain_ctx_t *)os_malloc(sizeof(udp_drain_ctx_t));
        if (ctx != NULL) {
            ctx->pcb         = session_con->conn_pcb_udp;
            ctx->count       = 0;
            ctx->process_num = session_con->process_num;
            ctx->port        = session_con->lwipConfig.destOrLocalPortNumber;
            session_con->conn_pcb_udp = NULL;
            /* Keep the PCB alive with a drain callback so any pbufs already
             * queued in the tcpip mbox are freed via recv path (guaranteed safe)
             * rather than the udp_input no-match path. Defer udp_remove to the
             * next tcpip_callback turn by which time the mbox is drained. */
            udp_recv(ctx->pcb, lwiperf_udp_server_drain_recv, ctx);
            tcpip_callback(iperflwip_udp_server_remove_pcb, ctx);
        } else {
            /* Fallback: remove immediately if allocation fails */
            udp_recv(session_con->conn_pcb_udp, NULL, NULL);
            udp_remove(session_con->conn_pcb_udp);
            session_con->conn_pcb_udp = NULL;
        }
    }
}


int32_t iperflwip_udp_server_start(void* args)
{
    int i;
    uint8_t found = FALSE;

    //find available iperf UDPs server
    for(i=1; i< IPERF_LWIP_MAX_NUM_OF_IPERF_SESSIONS + 1; i++)
    {       
        //check if there is an active process on this port
        if (iperf_session[i].is_running &&
            iperf_session[i].is_server &&
            iperf_session[i].proto == IPERF_PROTO_UDP &&
            iperf_session[i].lwipConfig.destOrLocalPortNumber == ((RecvCmd_t *)args)->destOrLocalPortNumber)
        {
            Report("\n\riperflwip_udp_server: port %u already in use by process %d\n",
                (unsigned)((RecvCmd_t *)args)->destOrLocalPortNumber, i);
            return -1;
        }
        
        
        if(!iperf_session[i].is_running)
        {
            found = TRUE;//found not running process
            os_memset(&iperf_session[i],0,sizeof(iperf_session[i]));
            iperf_session[i].is_server = 1;
            iperf_session[i].proto = IPERF_PROTO_UDP;
            iperf_session[i].process_num = i;
            iperf_session[i].iperf_reportFunc = iperflwip_report;
            iperf_session[i].last_error = IPERF_REPORT_OK;
            iperf_session[i].last_lwip_error = ERR_OK;
            iperf_session[i].is_running = true;
#ifdef CC3XXX_TESTTOOL
            iperf_session[i].report_hook = iperflwip_report_hook;
#endif
            break;
        }
    }

    if(found)
    {
        os_memcpy((void *)&iperf_session[i].lwipConfig,args, sizeof(RecvCmd_t));
        osi_SyncObjCreate(&iperf_session[i].initSyncObj);
        tcpip_callback(iperflwip_server_udp_init_cb, (void *)&iperf_session[i]);
        osi_SyncObjWait(&iperf_session[i].initSyncObj, OSI_WAIT_FOREVER);
        osi_SyncObjDelete(&iperf_session[i].initSyncObj);

        if (iperf_session[i].last_error != IPERF_REPORT_OK)
        {
            os_memset(&iperf_session[i], 0, sizeof(iperf_session[i]));
            return -1;
        }

        Report("\r\nTo stop the UDP process , iperf_stop -n %d ", i);
        return i;
    }
    else
    {
        Report("\n\riperflwip_: Num of sessions exceeded, max num = %d ",IPERF_LWIP_MAX_NUM_OF_IPERF_SESSIONS);
        return -1;
    }

}

