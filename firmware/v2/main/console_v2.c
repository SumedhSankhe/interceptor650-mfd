// v2's USB console: one task reading command lines from the USB serial/JTAG port, the same few commands as v1's console and the
// same acknowledgement format, so tools/bike/fetch.py and session.sh work unchanged:
//   sd status | sd ls | sd get <name>   the ride log on the card (v1's sd_card.c and sd_log.c, unchanged)
//   maint                               restart into maintenance mode
//   maint pass [<8-63 characters>]      store (or clear) the access point password v1 also uses
// Everything else answers "invalid argument". Stack and buffers are small on purpose: internal RAM is scarce in this image.
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "../../waveshare/main/maint_boot.h"
#include "../../waveshare/main/sd_card.h"
#include "../../waveshare/main/task_psram.h"

static esp_err_t command(char *line) {
    char *argument = strchr(line, ' ');
    if (argument) *argument++ = '\0';
    if (!strcmp(line, "sd")) return sd_command(argument);
    if (!strcmp(line, "maint")) {
        if (argument && !strncmp(argument, "pass", 4) && (argument[4] == ' ' || argument[4] == '\0')) {
            const esp_err_t err = maint_set_password(argument[4] == ' ' ? argument + 5 : "");
            printf("MAINT pass=%s\n", esp_err_to_name(err));
            return err;
        }
        return maint_request_restart();
    }
    return ESP_ERR_INVALID_ARG;
}

static void console(void *param) {
    (void)param;
    char line[64];
    size_t used = 0;
    bool discard = false;
    for (;;) {
        char ch;
        if (usb_serial_jtag_read_bytes(&ch, 1, portMAX_DELAY) != 1) continue;
        if (ch == '\r') continue;
        if (ch != '\n') {
            if (isprint((unsigned char)ch) && used + 1 < sizeof(line)) line[used++] = ch;
            else discard = true;
            continue;
        }
        if (used && !discard) {
            line[used] = '\0';
            const esp_err_t err = command(line);
            printf("CTS done cmd=%s error=%s\n", line, esp_err_to_name(err));
        } else if (discard) {
            printf("CTS done cmd=? error=%s\n", esp_err_to_name(ESP_ERR_INVALID_ARG));
        }
        memset(line, 0, sizeof line);
        used = 0;
        discard = false;
        fflush(stdout);
    }
}

void v2_console_start(void) {
    usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    config.tx_buffer_size = 512;
    config.rx_buffer_size = 128;
    if (usb_serial_jtag_driver_install(&config) != ESP_OK) return;
    usb_serial_jtag_vfs_use_driver();
    if (MFD_TASK_CREATE(console, "console", 4096, NULL, 1, NULL) != pdPASS) printf("V2 console-error=1\n");
}
