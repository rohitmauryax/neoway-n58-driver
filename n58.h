/**
 * @file    n58.h
 * @brief   Portable C driver for Neoway N58-CA-081AS1 (LogiStream Connect Pro)
 *          AT-command firmware (3GPP Rel. 13 + Neoway extended AT commands).
 *
 * MCU-agnostic: zero platform headers included. To port to any microcontroller
 * (STM32, ESP32, NXP, TI, Arduino, Linux), populate n58_io_t with your UART,
 * GPIO, delay, and millisecond-tick callbacks and pass it to n58_init().
 */

#ifndef N58_H
#define N58_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Control pins (active-high on LogiStream Connect Pro) */
typedef enum {
    N58_PIN_ENB = 0, /**< Board power-supply enable (high = on)        */
    N58_PIN_PWR,     /**< Power key (high 2-3 s = start, >2 s = off)   */
    N58_PIN_RST      /**< Hardware reset (high >50 ms = reset)         */
} n58_pin_t;

/** Driver return codes */
typedef enum {
    N58_OK = 0,
    N58_ERR_TIMEOUT, /**< Expected response not received before timeout */
    N58_ERR_ERROR,   /**< Modem returned ERROR                          */
    N58_ERR_PARAM,   /**< Invalid argument or buffer too small          */
    N58_ERR_IO,      /**< Underlying UART write failed                  */
    N58_ERR_STATE    /**< Unexpected modem state (e.g. SIM not ready)   */
} n58_status_t;

/** HTTP POST content types (AT+HTTPACTION=2,<len>,<type>) */
typedef enum {
    N58_HTTP_FORM = 0, /**< application/x-www-form-urlencoded */
    N58_HTTP_TEXT = 1, /**< text/plain                        */
    N58_HTTP_JSON = 2, /**< application/json                  */
    N58_HTTP_XML  = 3, /**< application/xml                   */
    N58_HTTP_HTML = 4  /**< text/html                         */
} n58_http_type_t;

/**
 * @brief Platform hardware callbacks.
 *
 * Required: uart_write, uart_read_byte, delay_ms, get_tick_ms.
 * Optional (may be NULL): uart_flush, gpio_write.
 */
typedef struct {
    void     *ctx; /**< Optional user context pointer passed to all callbacks */
    int      (*uart_write)(void *ctx, const uint8_t *data, size_t len, uint32_t timeout_ms);
    bool     (*uart_read_byte)(void *ctx, uint8_t *out_byte);
    void     (*uart_flush)(void *ctx);
    void     (*gpio_write)(void *ctx, n58_pin_t pin, bool high);
    void     (*delay_ms)(void *ctx, uint32_t ms);
    uint32_t (*get_tick_ms)(void *ctx);
} n58_io_t;

/** Driver instance handle */
typedef struct {
    n58_io_t io;
    char     scratch[512];
} n58_t;

/* ---- Core & Power Control ----------------------------------------------- */

n58_status_t n58_init(n58_t *dev, const n58_io_t *io);
n58_status_t n58_power_on(n58_t *dev);
n58_status_t n58_power_off(n58_t *dev, bool cut_supply);
n58_status_t n58_hard_reset(n58_t *dev);

/* ---- Raw AT & Stream Read ----------------------------------------------- */

n58_status_t n58_command(n58_t *dev, const char *cmd, const char *expect,
                         char *resp, size_t resp_len, uint32_t timeout_ms);
size_t       n58_read(n58_t *dev, uint8_t *buf, size_t len,
                      uint32_t timeout_ms, uint32_t idle_ms);

/* ---- Device Info, SIM & Cellular Network -------------------------------- */

n58_status_t n58_get_version(n58_t *dev, char *out, size_t len);       /* AT+GMR   */
n58_status_t n58_get_imei(n58_t *dev, char *out, size_t len);          /* AT+CGSN  */
n58_status_t n58_get_iccid(n58_t *dev, char *out, size_t len);         /* AT+CCID  */
n58_status_t n58_check_sim(n58_t *dev);                                /* AT+CPIN? */
n58_status_t n58_get_signal(n58_t *dev, int *csq);                     /* AT+CSQ   */
n58_status_t n58_get_operator(n58_t *dev, char *out, size_t len);      /* AT+COPS? */
n58_status_t n58_wait_registered(n58_t *dev, uint32_t timeout_ms);     /* AT+CEREG?*/
n58_status_t n58_data_connect(n58_t *dev, const char *apn, char *ip, size_t ip_len);

/* ---- TCP Client Sockets (id = 0..5) ------------------------------------- */

n58_status_t n58_tcp_open(n58_t *dev, int id, const char *host, uint16_t port);
n58_status_t n58_tcp_send(n58_t *dev, int id, const uint8_t *data, uint16_t len);
n58_status_t n58_tcp_close(n58_t *dev, int id);

/* ---- HTTP Client (url without "http://" prefix) ------------------------- */

n58_status_t n58_http_get(n58_t *dev, const char *url, uint16_t port,
                          char *resp, size_t resp_len, size_t *out_len);
n58_status_t n58_http_post(n58_t *dev, const char *url, uint16_t port,
                           n58_http_type_t type, const char *body,
                           char *resp, size_t resp_len, size_t *out_len);
n58_status_t n58_http_close(n58_t *dev);

/* ---- MQTT Client (single-client mode, MQTTMUX=0) ------------------------ */

n58_status_t n58_mqtt_connect(n58_t *dev, const char *host, uint16_t port,
                              const char *client_id, const char *user,
                              const char *pass, uint16_t keepalive_s);
n58_status_t n58_mqtt_publish(n58_t *dev, const char *topic, const char *msg,
                              uint8_t qos, bool retained);
n58_status_t n58_mqtt_subscribe(n58_t *dev, const char *topic, uint8_t qos);
n58_status_t n58_mqtt_disconnect(n58_t *dev);

/* ---- SMS (Text Mode) ---------------------------------------------------- */

n58_status_t n58_sms_send(n58_t *dev, const char *phone, const char *text);

/* ---- Wireless, GNSS & Utilities (N58-CA-081AS1) ------------------------- */

n58_status_t n58_ble_enable(n58_t *dev);                               /* AT+NWBTBLEPWR=1 */
n58_status_t n58_gnss_on(n58_t *dev);                                  /* AT$MYGPSPWR=1   */
n58_status_t n58_gnss_off(n58_t *dev);                                 /* AT$MYGPSPWR=0   */
n58_status_t n58_gnss_position(n58_t *dev, char *out, size_t len);     /* AT$MYGPSPOS=0,0 */
n58_status_t n58_set_sleep_mode(n58_t *dev, int mode);                 /* AT+ENPWRSAVE    */
n58_status_t n58_get_clock(n58_t *dev, char *out, size_t len);         /* AT+CCLK?        */

#ifdef __cplusplus
}
#endif
#endif /* N58_H */
