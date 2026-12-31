#include "commands.pb.h"
#include "pb_decode.h"
#include "uart_term.h"

void test_protobuf(void)
{
    uint8_t buffer[] = {
        0x08, 0x01, 0x5A, 0x04,
        0x0A, 0x02, 0x45, 0x55
    };

    Request request = Request_init_zero;

    pb_istream_t stream =
        pb_istream_from_buffer(buffer, sizeof(buffer));

    if (!pb_decode(&stream, Request_fields, &request))
    {
        UART_PRINT("Decode failed: %s\r\n",
                   PB_GET_ERROR(&stream));
        return;
    }

    UART_PRINT("Decode successful!\r\n");

    UART_PRINT("Request ID: %lu\r\n",
               (unsigned long)request.request_id);

    switch (request.which_command)
    {
        case Request_wlan_sta_role_up_tag:
            UART_PRINT("Command: wlan_sta_role_up\r\n");

            UART_PRINT("Domain: %s\r\n",
                request.command.wlan_sta_role_up
                    .regulatory_domain);
            break;

        default:
            UART_PRINT("Unknown command\r\n");
            break;
    }
}