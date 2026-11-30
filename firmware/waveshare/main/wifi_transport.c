#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include "lwip/sockets.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static uint32_t sequence;
static uint8_t byte_at(uint32_t seq, unsigned i, unsigned size) {
    // The 96-byte navigation fixture carries a maneuver and big-endian metres.
    if (size == 96 && i >= 4 && i <= 6) {
        uint16_t meters = 50 + seq % 1951;
        if (i == 4)
            return 1 + seq % 4;
        return i == 5 ? (uint8_t)(meters >> 8) : (uint8_t)meters;
    }
    if (i < 4)
        return seq >> (24 - 8 * i);
    return (uint8_t)(seq + i * 31);
}

static bool connect_bounded(int fd, struct sockaddr_in *dest) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return false;
    int rc = connect(fd, (struct sockaddr *)dest, sizeof(*dest));
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set writes;
        FD_ZERO(&writes);
        FD_SET(fd, &writes);
        struct timeval limit = {1, 0};
        int error = 0;
        socklen_t n = sizeof(error);
        rc = select(fd + 1, NULL, &writes, NULL, &limit) == 1 &&
                     getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &n) == 0 && !error
                 ? 0
                 : -1;
    }
    return rc == 0 && fcntl(fd, F_SETFL, flags) == 0;
}

static bool transfer(int fd, uint8_t *data, size_t length, bool sending) {
    int64_t deadline = esp_timer_get_time() + 2000000;
    while (length && esp_timer_get_time() < deadline) {
        int n = sending ? send(fd, data, length, 0) : recv(fd, data, length, 0);
        if (n <= 0)
            return false;
        data += n;
        length -= n;
    }
    return !length;
}

static bool http_header(int fd, unsigned size) {
    char line[128];
    int n =
        snprintf(line, sizeof(line), "POST /bench HTTP/1.0\r\nContent-Length: %u\r\n\r\n", size);
    return transfer(fd, (uint8_t *)line, n, true);
}

static bool http_ok(int fd) {
    char header[160] = {0};
    int64_t deadline = esp_timer_get_time() + 2000000;
    for (unsigned i = 0; i < sizeof(header) - 1 && esp_timer_get_time() < deadline; ++i) {
        if (recv(fd, header + i, 1, 0) != 1)
            return false;
        if (i >= 3 && !memcmp(header + i - 3, "\r\n\r\n", 4))
            return !strncmp(header, "HTTP/1.0 200 ", 13);
    }
    return false;
}

void wifi_exchange(uint32_t address, char kind, unsigned size, unsigned count) {
    uint8_t *buf = heap_caps_malloc(size + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        ESP_LOGI("wifiq", "allocation_failed=1");
        return;
    }
    struct sockaddr_in dest = {.sin_family = AF_INET,
                               .sin_addr.s_addr = address,
                               .sin_port = htons(kind == 'H' ? 47232 : 47231)};
    unsigned ok = 0, bad = 0, attempts = 0;
    int64_t start = esp_timer_get_time();
    for (unsigned i = 0; i < count && esp_timer_get_time() - start < 8000000; ++i) {
        ++attempts;
        uint32_t seq = ++sequence;
        for (unsigned j = 0; j < size; ++j)
            buf[j] = byte_at(seq, j, size);
        int64_t begin = esp_timer_get_time();
        int fd = socket(AF_INET, kind == 'U' ? SOCK_DGRAM : SOCK_STREAM, 0);
        if (fd < 0)
            break;
        struct timeval timeout = {1, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        bool good = connect_bounded(fd, &dest);
        if (kind == 'U') {
            good = good && send(fd, buf, size, 0) == size && recv(fd, buf, size + 1, 0) == size;
        } else {
            uint32_t length = htonl(size);
            good =
                good &&
                (kind == 'H' ? http_header(fd, size) : transfer(fd, (uint8_t *)&length, 4, true)) &&
                transfer(fd, buf, size, true) && (kind != 'H' || http_ok(fd)) &&
                transfer(fd, buf, size, false);
        }
        int64_t elapsed = esp_timer_get_time() - begin;
        close(fd);
        if (good) {
            for (unsigned j = 0; j < size; ++j) {
                if (buf[j] != (uint8_t)(byte_at(seq, j, size) ^ 0x5a)) {
                    ++bad;
                    good = false;
                    break;
                }
            }
        }
        if (good)
            ++ok;
        ESP_LOGI("wifiq", "kind=%c seq=%u size=%u ok=%d rtt_us=%lld", kind, (unsigned)seq, size,
                 good, (long long)elapsed);
        if (!good && kind != 'U')
            break;
        if (count > 1)
            vTaskDelay(pdMS_TO_TICKS(10));
    }
    ESP_LOGI("wifiq", "batch=%c bytes=%u attempts=%u ok=%u corrupt=%u elapsed_us=%lld", kind, size,
             attempts, ok, bad, (long long)(esp_timer_get_time() - start));
    free(buf);
}
