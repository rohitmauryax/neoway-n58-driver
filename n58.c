/**
 * @file    n58.c
 * @brief   Portable C driver implementation for Neoway N58-CA-081AS1.
 */

#include "n58.h"
#include <stdio.h>
#include <string.h>

/* ---- Internal Helpers --------------------------------------------------- */

static n58_status_t wait_for(n58_t *dev, const char *expect,
                             char *resp, size_t resp_len, uint32_t timeout_ms)
{
    char  *buf = resp ? resp : dev->scratch;
    size_t cap = resp ? resp_len : sizeof(dev->scratch);
    size_t n = 0;
    uint32_t t0 = dev->io.get_tick_ms(dev->io.ctx);

    if (cap == 0) {
        return N58_ERR_PARAM;
    }
    buf[0] = '\0';

    while ((dev->io.get_tick_ms(dev->io.ctx) - t0) < timeout_ms) {
        uint8_t b;
        bool got = false;

        while (dev->io.uart_read_byte(dev->io.ctx, &b)) {
            got = true;
            if (n + 1 < cap) {
                buf[n++] = (char)b;
                buf[n] = '\0';
            }
        }
        if (got) {
            if (expect && strstr(buf, expect) != NULL) {
                return N58_OK;
            }
            if (strstr(buf, "ERROR") != NULL) {
                return N58_ERR_ERROR;
            }
        }
    }
    return N58_ERR_TIMEOUT;
}

static n58_status_t probe(n58_t *dev, int tries, uint32_t per_try_ms)
{
    for (int i = 0; i < tries; i++) {
        if (n58_command(dev, "AT", "OK", NULL, 0, per_try_ms) == N58_OK) {
            (void)n58_command(dev, "ATE0", "OK", NULL, 0, 500);
            return N58_OK;
        }
    }
    return N58_ERR_TIMEOUT;
}

/* ---- Core & Power Control ----------------------------------------------- */

n58_status_t n58_init(n58_t *dev, const n58_io_t *io)
{
    if (!dev || !io || !io->uart_write || !io->uart_read_byte ||
        !io->delay_ms || !io->get_tick_ms) {
        return N58_ERR_PARAM;
    }
    dev->io = *io;
    if (dev->io.gpio_write) {
        dev->io.gpio_write(dev->io.ctx, N58_PIN_PWR, false);
        dev->io.gpio_write(dev->io.ctx, N58_PIN_RST, false);
    }
    return N58_OK;
}

n58_status_t n58_command(n58_t *dev, const char *cmd, const char *expect,
                         char *resp, size_t resp_len, uint32_t timeout_ms)
{
    char line[320];
    int len;

    if (!dev || !cmd) {
        return N58_ERR_PARAM;
    }
    len = snprintf(line, sizeof(line), "%s\r", cmd);
    if (len <= 0 || len >= (int)sizeof(line)) {
        return N58_ERR_PARAM;
    }

    if (dev->io.uart_flush) {
        dev->io.uart_flush(dev->io.ctx);
    }
    if (dev->io.uart_write(dev->io.ctx, (const uint8_t *)line, (size_t)len, 500) != 0) {
        return N58_ERR_IO;
    }
    return wait_for(dev, expect ? expect : "OK", resp, resp_len, timeout_ms);
}

size_t n58_read(n58_t *dev, uint8_t *buf, size_t len,
                uint32_t timeout_ms, uint32_t idle_ms)
{
    size_t n = 0;
    uint32_t t0, last;
    uint8_t b;

    if (!dev || !buf || len == 0) {
        return 0;
    }

    t0 = dev->io.get_tick_ms(dev->io.ctx);
    last = t0;

    while ((dev->io.get_tick_ms(dev->io.ctx) - t0) < timeout_ms && n < len) {
        if (dev->io.uart_read_byte(dev->io.ctx, &b)) {
            buf[n++] = b;
            last = dev->io.get_tick_ms(dev->io.ctx);
        } else if (n > 0 && (dev->io.get_tick_ms(dev->io.ctx) - last) >= idle_ms) {
            break;
        }
    }
    return n;
}

n58_status_t n58_power_on(n58_t *dev)
{
    if (!dev) {
        return N58_ERR_PARAM;
    }
    if (dev->io.gpio_write) {
        dev->io.gpio_write(dev->io.ctx, N58_PIN_ENB, true);
        dev->io.delay_ms(dev->io.ctx, 500);
    }
    /* Probe first: a long PWR pulse on a running module powers it off */
    if (probe(dev, 3, 500) == N58_OK) {
        return N58_OK;
    }
    if (dev->io.gpio_write) {
        dev->io.gpio_write(dev->io.ctx, N58_PIN_PWR, true);
        dev->io.delay_ms(dev->io.ctx, 2500);
        dev->io.gpio_write(dev->io.ctx, N58_PIN_PWR, false);
        dev->io.delay_ms(dev->io.ctx, 5000);
    }
    return probe(dev, 10, 1000);
}

n58_status_t n58_power_off(n58_t *dev, bool cut_supply)
{
    n58_status_t s;
    if (!dev) {
        return N58_ERR_PARAM;
    }
    s = n58_command(dev, "AT$MYPOWEROFF", "OK", NULL, 0, 3000);
    dev->io.delay_ms(dev->io.ctx, 5000);
    if (cut_supply && dev->io.gpio_write) {
        dev->io.gpio_write(dev->io.ctx, N58_PIN_ENB, false);
    }
    return s;
}

n58_status_t n58_hard_reset(n58_t *dev)
{
    if (!dev || !dev->io.gpio_write) {
        return N58_ERR_PARAM;
    }
    dev->io.gpio_write(dev->io.ctx, N58_PIN_RST, true);
    dev->io.delay_ms(dev->io.ctx, 100);
    dev->io.gpio_write(dev->io.ctx, N58_PIN_RST, false);
    dev->io.delay_ms(dev->io.ctx, 5000);
    return probe(dev, 10, 1000);
}

/* ---- Device Info, SIM & Cellular Network -------------------------------- */

n58_status_t n58_get_version(n58_t *dev, char *out, size_t len)
{
    return n58_command(dev, "AT+GMR", "OK", out, len, 1000);
}

n58_status_t n58_get_imei(n58_t *dev, char *out, size_t len)
{
    return n58_command(dev, "AT+CGSN", "OK", out, len, 1000);
}

n58_status_t n58_get_iccid(n58_t *dev, char *out, size_t len)
{
    return n58_command(dev, "AT+CCID", "OK", out, len, 1000);
}

n58_status_t n58_check_sim(n58_t *dev)
{
    char r[96];
    n58_status_t s = n58_command(dev, "AT+CPIN?", "OK", r, sizeof(r), 2000);
    if (s != N58_OK) {
        return s;
    }
    return (strstr(r, "READY") != NULL) ? N58_OK : N58_ERR_STATE;
}

n58_status_t n58_get_signal(n58_t *dev, int *csq)
{
    char r[96];
    const char *p;
    n58_status_t s;

    if (!csq) {
        return N58_ERR_PARAM;
    }
    s = n58_command(dev, "AT+CSQ", "OK", r, sizeof(r), 1000);
    if (s != N58_OK) {
        return s;
    }
    p = strstr(r, "+CSQ:");
    if (!p || sscanf(p, "+CSQ: %d", csq) != 1) {
        return N58_ERR_STATE;
    }
    return N58_OK;
}

n58_status_t n58_get_operator(n58_t *dev, char *out, size_t len)
{
    return n58_command(dev, "AT+COPS?", "OK", out, len, 2000);
}

n58_status_t n58_wait_registered(n58_t *dev, uint32_t timeout_ms)
{
    char r[96];
    uint32_t t0;

    if (!dev) {
        return N58_ERR_PARAM;
    }
    t0 = dev->io.get_tick_ms(dev->io.ctx);

    while ((dev->io.get_tick_ms(dev->io.ctx) - t0) < timeout_ms) {
        if (n58_command(dev, "AT+CEREG?", "OK", r, sizeof(r), 1000) == N58_OK) {
            int n = 0, stat = 0;
            const char *p = strstr(r, "+CEREG:");
            if (p && sscanf(p, "+CEREG: %d,%d", &n, &stat) == 2 &&
                (stat == 1 || stat == 5)) {
                return N58_OK;
            }
        }
        dev->io.delay_ms(dev->io.ctx, 1000);
    }
    return N58_ERR_TIMEOUT;
}

n58_status_t n58_data_connect(n58_t *dev, const char *apn, char *ip, size_t ip_len)
{
    char cmd[96], r[160];
    n58_status_t s;
    uint32_t t0;

    if (!dev || !ip || ip_len < 8) {
        return N58_ERR_PARAM;
    }

    /* Reset any existing IPv6/stale PPP link first */
    (void)n58_command(dev, "AT+XIIC=0", "OK", NULL, 0, 5000);

    /* Force IPv4 PDP context */
    snprintf(cmd, sizeof(cmd), "AT+CGDCONT=1,\"IP\",\"%s\"", (apn && apn[0]) ? apn : "");
    s = n58_command(dev, cmd, "OK", NULL, 0, 2000);
    if (s != N58_OK) {
        return s;
    }

    s = n58_command(dev, "AT+XIIC=1", "OK", NULL, 0, 60000);
    if (s != N58_OK) {
        return s;
    }

    t0 = dev->io.get_tick_ms(dev->io.ctx);
    while ((dev->io.get_tick_ms(dev->io.ctx) - t0) < 30000) {
        if (n58_command(dev, "AT+XIIC?", "OK", r, sizeof(r), 1000) == N58_OK) {
            const char *p = strstr(r, "+XIIC:");
            const char *c = p ? strchr(p, ',') : NULL;
            if (c) {
                size_t i = 0;
                c++;
                while (*c == ' ') {
                    c++;
                }
                while (*c && *c != '\r' && *c != '\n' && *c != ' ' && i + 1 < ip_len) {
                    ip[i++] = *c++;
                }
                ip[i] = '\0';
                if (i >= 7 && strcmp(ip, "0.0.0.0") != 0) {
                    return N58_OK;
                }
            }
        }
        dev->io.delay_ms(dev->io.ctx, 1000);
    }
    return N58_ERR_TIMEOUT;
}

/* ---- TCP Client Sockets ------------------------------------------------- */

n58_status_t n58_tcp_open(n58_t *dev, int id, const char *host, uint16_t port)
{
    char cmd[128], expect[24];
    if (!dev || !host) {
        return N58_ERR_PARAM;
    }
    snprintf(cmd, sizeof(cmd), "AT+TCPSETUP=%d,%s,%u", id, host, port);
    snprintf(expect, sizeof(expect), "+TCPSETUP: %d,OK", id);
    return n58_command(dev, cmd, expect, NULL, 0, 60000);
}

n58_status_t n58_tcp_send(n58_t *dev, int id, const uint8_t *data, uint16_t len)
{
    char cmd[48];
    n58_status_t s;

    if (!dev || !data || len == 0 || len > 1024) {
        return N58_ERR_PARAM;
    }
    snprintf(cmd, sizeof(cmd), "AT+TCPSEND=%d,%u", id, len);
    s = n58_command(dev, cmd, ">", NULL, 0, 3000);
    if (s != N58_OK) {
        return s;
    }
    if (dev->io.uart_write(dev->io.ctx, data, len, 2000) != 0) {
        return N58_ERR_IO;
    }
    return wait_for(dev, "OK", NULL, 0, 30000);
}

n58_status_t n58_tcp_close(n58_t *dev, int id)
{
    char cmd[32], expect[24];
    snprintf(cmd, sizeof(cmd), "AT+TCPCLOSE=%d", id);
    snprintf(expect, sizeof(expect), "+TCPCLOSE: %d,OK", id);
    return n58_command(dev, cmd, expect, NULL, 0, 5000);
}

/* ---- HTTP Client -------------------------------------------------------- */

n58_status_t n58_http_close(n58_t *dev)
{
    return n58_command(dev, "AT+HTTPCLOSE", "OK", NULL, 0, 5000);
}

n58_status_t n58_http_get(n58_t *dev, const char *url, uint16_t port,
                          char *resp, size_t resp_len, size_t *out_len)
{
    char cmd[256];
    n58_status_t s;

    if (!dev || !url || !resp || resp_len < 2) {
        return N58_ERR_PARAM;
    }
    (void)n58_http_close(dev);

    snprintf(cmd, sizeof(cmd), "AT+HTTPPARA=url,\"%s\"", url);
    if ((s = n58_command(dev, cmd, "OK", NULL, 0, 2000)) != N58_OK) return s;

    snprintf(cmd, sizeof(cmd), "AT+HTTPPARA=port,%u", port);
    if ((s = n58_command(dev, cmd, "OK", NULL, 0, 2000)) != N58_OK) return s;

    if ((s = n58_command(dev, "AT+HTTPSETUP", "OK", NULL, 0, 60000)) != N58_OK) return s;
    if ((s = n58_command(dev, "AT+HTTPACTION=0", "OK", NULL, 0, 60000)) != N58_OK) return s;

    size_t n = n58_read(dev, (uint8_t *)resp, resp_len - 1, 10000, 1500);
    resp[n] = '\0';
    if (out_len) {
        *out_len = n;
    }
    (void)n58_http_close(dev);
    return (n > 0) ? N58_OK : N58_ERR_TIMEOUT;
}

n58_status_t n58_http_post(n58_t *dev, const char *url, uint16_t port,
                           n58_http_type_t type, const char *body,
                           char *resp, size_t resp_len, size_t *out_len)
{
    char cmd[256];
    n58_status_t s;
    size_t body_len;

    if (!dev || !url || !body || !resp || resp_len < 2) {
        return N58_ERR_PARAM;
    }
    body_len = strlen(body);
    if (body_len == 0 || body_len > 2048) {
        return N58_ERR_PARAM;
    }
    (void)n58_http_close(dev);

    snprintf(cmd, sizeof(cmd), "AT+HTTPPARA=url,\"%s\"", url);
    if ((s = n58_command(dev, cmd, "OK", NULL, 0, 2000)) != N58_OK) return s;

    snprintf(cmd, sizeof(cmd), "AT+HTTPPARA=port,%u", port);
    if ((s = n58_command(dev, cmd, "OK", NULL, 0, 2000)) != N58_OK) return s;

    if ((s = n58_command(dev, "AT+HTTPSETUP", "OK", NULL, 0, 60000)) != N58_OK) return s;

    snprintf(cmd, sizeof(cmd), "AT+HTTPACTION=2,%u,%d", (unsigned)body_len, (int)type);
    if ((s = n58_command(dev, cmd, ">", NULL, 0, 5000)) != N58_OK) return s;

    if (dev->io.uart_write(dev->io.ctx, (const uint8_t *)body, body_len, 2000) != 0) {
        return N58_ERR_IO;
    }
    if ((s = wait_for(dev, "OK", NULL, 0, 60000)) != N58_OK) return s;

    size_t n = n58_read(dev, (uint8_t *)resp, resp_len - 1, 10000, 1500);
    resp[n] = '\0';
    if (out_len) {
        *out_len = n;
    }
    (void)n58_http_close(dev);
    return (n > 0) ? N58_OK : N58_ERR_TIMEOUT;
}

/* ---- MQTT Client (MQTTMUX=0) -------------------------------------------- */

n58_status_t n58_mqtt_connect(n58_t *dev, const char *host, uint16_t port,
                              const char *client_id, const char *user,
                              const char *pass, uint16_t keepalive_s)
{
    char cmd[256];
    n58_status_t s;

    if (!dev || !host || !client_id) {
        return N58_ERR_PARAM;
    }
    snprintf(cmd, sizeof(cmd), "AT+MQTTCONNPARAM=\"%s\",\"%s\",\"%s\"",
             client_id, user ? user : "", pass ? pass : "");
    if ((s = n58_command(dev, cmd, "OK", NULL, 0, 2000)) != N58_OK) return s;

    snprintf(cmd, sizeof(cmd), "AT+MQTTCONN=\"%s:%u\",0,%u", host, port, keepalive_s);
    return n58_command(dev, cmd, "OK", NULL, 0, 30000);
}

n58_status_t n58_mqtt_publish(n58_t *dev, const char *topic, const char *msg,
                              uint8_t qos, bool retained)
{
    char cmd[280];
    if (!dev || !topic || !msg || qos > 2) {
        return N58_ERR_PARAM;
    }
    snprintf(cmd, sizeof(cmd), "AT+MQTTPUB=%d,%u,\"%s\",\"%s\"",
             retained ? 1 : 0, (unsigned)qos, topic, msg);
    return n58_command(dev, cmd, "OK", NULL, 0, 30000);
}

n58_status_t n58_mqtt_subscribe(n58_t *dev, const char *topic, uint8_t qos)
{
    char cmd[180];
    if (!dev || !topic || qos > 2) {
        return N58_ERR_PARAM;
    }
    snprintf(cmd, sizeof(cmd), "AT+MQTTSUB=\"%s\",%u", topic, (unsigned)qos);
    return n58_command(dev, cmd, "OK", NULL, 0, 10000);
}

n58_status_t n58_mqtt_disconnect(n58_t *dev)
{
    return n58_command(dev, "AT+MQTTDISCONN", "OK", NULL, 0, 10000);
}

/* ---- SMS (Text Mode) ---------------------------------------------------- */

n58_status_t n58_sms_send(n58_t *dev, const char *phone, const char *text)
{
    char cmd[64];
    uint8_t ctrl_z = 0x1Au;
    n58_status_t s;

    if (!dev || !phone || !text) {
        return N58_ERR_PARAM;
    }
    if ((s = n58_command(dev, "AT+CMGF=1", "OK", NULL, 0, 2000)) != N58_OK) return s;

    snprintf(cmd, sizeof(cmd), "AT+CMGS=\"%s\"", phone);
    if ((s = n58_command(dev, cmd, ">", NULL, 0, 5000)) != N58_OK) return s;

    if (dev->io.uart_write(dev->io.ctx, (const uint8_t *)text, strlen(text), 2000) != 0) {
        return N58_ERR_IO;
    }
    if (dev->io.uart_write(dev->io.ctx, &ctrl_z, 1, 500) != 0) {
        return N58_ERR_IO;
    }
    return wait_for(dev, "OK", NULL, 0, 30000);
}

/* ---- Wireless, GNSS & Utilities ----------------------------------------- */

n58_status_t n58_ble_enable(n58_t *dev)
{
    char r[64];
    if (n58_command(dev, "AT+NWBTBLEPWR?", "OK", r, sizeof(r), 2000) == N58_OK &&
        (strstr(r, ":1") != NULL || strstr(r, ": 1") != NULL)) {
        return N58_OK;
    }
    return n58_command(dev, "AT+NWBTBLEPWR=1", "OK", NULL, 0, 10000);
}

n58_status_t n58_gnss_on(n58_t *dev)
{
    return n58_command(dev, "AT$MYGPSPWR=1", "OK", NULL, 0, 3000);
}

n58_status_t n58_gnss_off(n58_t *dev)
{
    return n58_command(dev, "AT$MYGPSPWR=0", "OK", NULL, 0, 3000);
}

n58_status_t n58_gnss_position(n58_t *dev, char *out, size_t len)
{
    return n58_command(dev, "AT$MYGPSPOS=0,0", "OK", out, len, 3000);
}

n58_status_t n58_set_sleep_mode(n58_t *dev, int mode)
{
    char cmd[32];
    if (mode < 0 || mode > 2) {
        return N58_ERR_PARAM;
    }
    snprintf(cmd, sizeof(cmd), "AT+ENPWRSAVE=%d", mode);
    return n58_command(dev, cmd, "OK", NULL, 0, 1000);
}

n58_status_t n58_get_clock(n58_t *dev, char *out, size_t len)
{
    return n58_command(dev, "AT+CCLK?", "OK", out, len, 1000);
}
