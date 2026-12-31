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

#ifndef __LWIP_PING_H__
#define __LWIP_PING_H__

/* ip_addr_t and PingParams_t still come from whoever includes this header, as
 * they always have; err_t is included because the report hook below needs it
 * and lwip/ip_addr.h does not pull it in. */
#include "lwip/err.h"

#define PING_DEFAULT_DATA_SIZE          (56)
#define PING_MAX_DATA_SIZE              (1452)
#define PING_DEFAULT_INTERVAL_TIME_MS   (1000)   // 1 second
#define PING_DEFAULT_COUNT              (10)
#define PING_INTERVAL_MIN_TIME_MS       (100)    // 0.1 seconds
#define PING_INTERVAL_MAX_TIME_MS       (120000) // 120 seconds

/* How long each request waits for its echo reply before it counts as lost.
 * 0 disables the wait entirely -- see PingParams_t.wait_timeout_ms.
 */
#define PING_DEFAULT_WAIT_TIMEOUT_MS    (1000)   // 1 second
#define PING_WAIT_TIMEOUT_MIN_MS        (10)
#define PING_WAIT_TIMEOUT_MAX_MS        (120000) // 120 seconds

/* Ping module flags, each flag is represented by a bit */
#define PING_PRINT_RESPONSES            (0x00000001)
#define PING_PRINT_REPORT               (0x00000002)

int32_t lwip_ping_start(PingParams_t *ping_params);
int32_t lwip_ping_stop(int8_t session_id);

typedef struct {
    ip_addr_t target_ip;
    uint16_t session_id;
    uint32_t packets_sent;
    uint32_t packets_received;
} ping_results_report_t;

/* Why ping has its own error vocabulary rather than reusing a consumer's:
 * most of the failure sites carry no lwIP error code at all (raw_new returning
 * NULL, a source address rejected by the netlist, a pbuf or task that could not
 * be allocated), and where there is one it says what went wrong but not which
 * call failed. So the failed operation has to be recorded separately, and it is
 * recorded in ping's own terms so this code stays independent of whoever
 * consumes it.
 *
 * PING_REPORT_OK is 0 so a zeroed session starts out with no error recorded. */
typedef enum
{
    PING_REPORT_OK = 0,
    PING_REPORT_ERR_PCB_ALLOC,      /* raw_new/raw_new_ip_type returned NULL; no err_t */
    PING_REPORT_ERR_BIND,
    PING_REPORT_ERR_SEND,
    PING_REPORT_ERR_NOT_PERMITTED,  /* source address not in netlist; no err_t */
    PING_REPORT_ERR_OTHER           /* pbuf or ping task allocation failed */
} pingReportError_e;

#ifdef CC3XXX_TESTTOOL
/* One report per echo reply (is_final = 0) and one summary when the session
 * ends (is_final = 1) -- the same interval/final split the iperf report hook in
 * lwip_iperf_examples.h uses. Exactly one final report is delivered per started
 * session, including sessions that fail before they send anything. */
typedef struct
{
    uint16_t          session_id;
    uint32_t          token;            /* set by lwip_ping_set_token; 0 if never set */
    ip_addr_t         target_ip;
    uint32_t          packets_sent;
    uint32_t          packets_received;
    uint16_t          seqno;            /* reply report: the sequence replied to */
    uint32_t          elapsed_ms;       /* reply report: round trip. final: run time */
    uint8_t           is_final;
    pingReportError_e error;
    err_t             lwip_error;       /* ERR_OK when the failure carried no code */
} ping_report_t;

typedef void (*pingReportHook_t)(const ping_report_t *report);

/* NULL unless something registered an interest in results, in which case
 * results go there instead of being printed. */
extern pingReportHook_t lwip_ping_report_hook;

void lwip_ping_set_report_hook(pingReportHook_t hook);

/* Attach the identifier the consumer knows the session by; it comes back in
 * every report as ping_report_t.token. Session ids are 1 based, as everywhere
 * else in this module. Returns -1 for a session id that cannot exist. */
int32_t lwip_ping_set_token(int8_t session_id, uint32_t token);
int32_t lwip_ping_stop_by_token(uint32_t token);
#endif


#endif /* __LWIP_PING_H__ */