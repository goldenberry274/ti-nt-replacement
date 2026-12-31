#ifndef __IPERF_LWIP_EXAMPLES_H__
#define __IPERF_LWIP_EXAMPLES_H__

#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <time.h>
#include "lwip/sockets.h"
#include "FreeRTOS.h"
#include "task.h"
#include "timers.h"
#include "uart_term.h"
#include "errors.h"
#include "FreeRTOSConfig.h"


#include "lwipopts.h"

#include "lwip/opt.h"
#include "lwip/sys.h"
#include "lwip/tcp.h"
#include "lwip/tcpip.h"
#include "lwip/tcp.h"
#include "lwip/timeouts.h"
#include "lwip/inet.h"
#include "lwip/udp.h"
#include "lwip/ip_addr.h"


#include "cmd_parser.h"
#include "osi_kernel.h"






struct iperf_udp_hdr {
    s32_t id;       /* sequence number, negative -> FIN */
    u32_t tv_sec;   /* seconds part of client timestamp */
    u32_t tv_usec;  /* microseconds part of client timestamp */
};


typedef void (*reportFunc_t)(void* arg);

typedef enum
{
    IPERF_PROTO_TCP = 0,
    IPERF_PROTO_UDP,
    IPERF_PROTO_TLS
} iperf_proto_t;

/* Why iperf has its own error vocabulary rather than reusing a consumer's:
 * two of the failure sites carry no lwIP error code at all (tcp_new/udp_new
 * returning NULL, and a source address rejected by the netlist), and where
 * there is one it says what went wrong but not which call failed -- ERR_USE
 * from tcp_bind is indistinguishable from ERR_USE from tcp_connect. So the
 * failed operation has to be recorded separately, and it is recorded in
 * iperf's own terms so this code stays independent of whoever consumes it.
 *
 * IPERF_REPORT_OK is 0 so that the older uint8_t 0/1 "isError" usage keeps
 * working unchanged wherever it is only tested for truth. */
typedef enum
{
    IPERF_REPORT_OK = 0,
    IPERF_REPORT_ERR_PCB_ALLOC,      /* tcp_new/udp_new returned NULL; no err_t */
    IPERF_REPORT_ERR_BIND,
    IPERF_REPORT_ERR_LISTEN,
    IPERF_REPORT_ERR_CONNECT,
    IPERF_REPORT_ERR_SEND,
    IPERF_REPORT_ERR_RECV,           /* lwIP reported the connection failed */
    IPERF_REPORT_ERR_NOT_PERMITTED,  /* source address not in netlist; no err_t */
    IPERF_REPORT_ERR_UNSUPPORTED,    /* requested mode not implemented; no err_t */
    IPERF_REPORT_ERR_MCAST_JOIN,     /* igmp_joingroup failed; err_t holds the reason */
    IPERF_REPORT_ERR_OTHER
} iperfReportError_e;


#ifdef CC3XXX_TESTTOOL
struct session_conn_s;
typedef void (*iperfReportHook_t)(struct session_conn_s *session,
                                  uint8_t is_final,
                                  uint64_t bytes,
                                  uint32_t duration_ms,
                                  uint64_t bits_per_sec);
#endif

// State for a client
typedef struct session_conn_s
{
    uint32_t previous_time;
    uint32_t start_time;
    uint8_t process_num;
    bool is_running;
    bool is_server;
    iperf_proto_t proto;
    bool udp_server_first_packet_recv;
    reportFunc_t iperf_reportFunc;
    bool is_req_to_abort_test;

    iperfReportError_e last_error;
    err_t last_lwip_error;           /* ERR_OK when the failure carried no code */

    uint64_t total_bytes;
    uint32_t packet_count;//for udp client
    uint64_t bytes_per_period;
    uint64_t number_of_bytes_to_send_on_current_tx;
    timer_t os_timer;
    //TimerHandle_t os_timer;
    TimerHandle_t report_task_handle; /* FreeRTOS timer handle for periodic reporting */
    TaskHandle_t tls_task_handle;    /* FreeRTOS task handle for TLS iperf sessions */
    struct tcp_pcb *conn_pcb_tcp;
    struct udp_pcb *conn_pcb_udp;
    struct tcp_pcb *server_pcb;
    uint8_t poll_count;
    uint64_t target_Bps; //byte per second
    uint32_t actualTestdurationMs;
    uint32_t actualNumOfDurations;
    ip_addr_t dest_ip;//for client
    uint32_t dest_port;//for client
    ip_addr_t src_ip;//for server
    uint32_t src_port;//for server
    bool is_multicast_joined; /* udp server: igmp_joingroup succeeded */

    /* Set by iperflwip_udp_client_tx when nd6/ARP holds the TX pbuf (ref>1),
     * cleared once the neighbor resolves. */
    volatile uint8_t neighbor_unresolved;

    /* UDP TX self-re-queuing state (runs entirely in tcpip_thread, no separate task) */
    uint32_t udp_pkt_len;
    uint32_t udp_throughput_timer;
    uint64_t udp_bytes_in_window;
    uint32_t udp_heap_check_counter;
    uint8_t  udp_heap_ok;

    RecvCmd_t lwipConfig;
    OsiSyncObj_t stopSyncObj;
    OsiSyncObj_t initSyncObj;

#ifdef CC3XXX_TESTTOOL
    iperfReportHook_t report_hook;   /* NULL -> print the result instead */
    uint32_t start_time_sec;
    uint32_t token;
    uint32_t total_packets;
#endif
}session_conn_t;

#ifndef IPERF_LWIP_TCP_MAX_IDLE_SEC
#define IPERF_LWIP_TCP_MAX_IDLE_SEC    10U
#endif
#if IPERF_LWIP_TCP_MAX_IDLE_SEC > 255
#error IPERF_LWIP_TCP_MAX_IDLE_SEC must fit into an u8_t
#endif

#define IPERF_LWIP_MAX_NUM_OF_IPERF_SESSIONS 10
#define IPERF_THREAD_PRIORITY                  8
#define LOCAL_UDP_CLIENT_PORT  5006

/* First byte of an IPv6 multicast address (ff00::/8) */
#define IPERF_IPV6_MULTICAST_PREFIX 0xFF

//FreeRtos provides only pdMS_TO_TICK
#ifndef pdUS_TO_TICKS
#define pdUS_TO_TICKS(us) (((us) + (1000000 /configTICK_RATE_HZ -1))/ ( 1000000/ configTICK_RATE_HZ))
#endif

void iperflwip_tcp_stop(void *arg, iperfReportError_e error);

#ifdef CC3XXX_TESTTOOL
void iperflwip_set_report_hook(iperfReportHook_t hook);

extern iperfReportHook_t iperflwip_report_hook;
#endif

int32_t cmdStopTestIperfCallback(void *arg);

int32_t cmdTestIperfCallback(void *arg);

int32_t printTestIperfUsage(void *arg);

int32_t printStopTestIperfUsage(void *arg);

int32_t cmdTestTlsIperfCallback(void *arg);

int32_t printTestTlsIperfUsage(void *arg);

void iperflwip_tcp_close(void *arg);

int8_t is_ip_addr_in_net_list(const ip_addr_t *addr);

void  iperflwip_udp_client_tx(void* arg);
err_t iperflwip_tcp_client_tx(session_conn_t* session_con);

/* GCC -O3 hard-float ABI passes double in FPU registers for variadic calls,
 * breaking snprintf/printf when a double is passed as a variadic argument.
 * Use integer parts only so no double reaches a variadic function. */
static inline void fmt_double_2dp(double val, char *buf, size_t bufsize)
{
    long whole = (long)val;
    long frac  = (long)((val - (double)whole) * 100.0 + 0.5);
    if (frac < 0)   { frac = -frac; }
    if (frac >= 100) { whole++; frac = 0; }
    snprintf(buf, bufsize, "%ld.%02lu", whole, (unsigned long)frac);
}

/* Same workaround for uint64_t: split into 32-bit parts before snprintf. */
static inline void fmt_uint64(uint64_t val, char *buf, size_t bufsize)
{
    unsigned long hi = (unsigned long)(val >> 32);
    unsigned long lo = (unsigned long)(val & 0xFFFFFFFFUL);
    if (hi == 0) {
        snprintf(buf, bufsize, "%lu", lo);
    } else {
        unsigned long billions  = (unsigned long)(val / 1000000000ULL);
        unsigned long remainder = (unsigned long)(val % 1000000000ULL);
        snprintf(buf, bufsize, "%lu%09lu", billions, remainder);
    }
}




#endif
