/**
 * @file    stm32wb55_demo.c
 * @brief   Complete bring-up & feature test (Info, 4G, TCP, HTTP, MQTT, SMS,
 *          BLE, GNSS) for Neoway N58-CA-081AS1 (LogiStream Connect Pro) on
 *          STM32WB55CGU6.
 *
 * Wiring:
 *   USART1  (PB6 TX -> RXD, PB7 RX <- TXD)       : Modem AT link (115200 8N1, NVIC IRQ enabled)
 *   LPUART1 (PA2 TX -> RXD, PA3 RX <- TXD)       : External USB-to-UART PC console (115200 8N1)
 *   GPIO    (PA5 LS_ENB, PA6 LS_PWR, PA7 LS_RST) : Push-pull outputs, initial Low
 *
 * Usage:
 *   1. Copy n58.h into Core/Inc/ and n58.c + stm32wb55_demo.c into Core/Src/.
 *   2. Declare `void N58_RunDemo(void);` in main.c (USER CODE BEGIN PFP).
 *   3. Call `N58_RunDemo();` in main.c (USER CODE BEGIN 2) after UART init.
 */

#include "main.h"
#include "n58.h"
#include <stdio.h>
#include <string.h>

extern UART_HandleTypeDef huart1;   /* PB6/PB7 -> LogiStream Connect Pro */
extern UART_HandleTypeDef hlpuart1; /* PA2/PA3 -> External USB-to-UART   */

/* ---- User Configuration ------------------------------------------------- */
#define SIM_APN       "www"               /* Vi India ("airtelgprs.com" Airtel, "jionet" Jio, "" auto) */
#define TCP_HOST      "example.com"
#define TCP_PORT      80
#define HTTP_URL      "example.com/"
#define MQTT_BROKER   "broker.hivemq.com"
#define MQTT_PORT     1883
#define MQTT_TOPIC    "neoway/n58/test"
#define SMS_NUMBER    NULL                /* Set e.g. "+9198XXXXXXXX" to test SMS, or NULL to skip     */

/* ---- Modem RX Ring Buffer ----------------------------------------------- */
#define RX_RING_SIZE  1024u /* Must be a power of two */
#define RX_RING_MASK  (RX_RING_SIZE - 1u)

static uint8_t           s_ring[RX_RING_SIZE];
static volatile uint16_t s_head = 0, s_tail = 0;
static uint8_t           s_rx_byte = 0;

/* ---- PC Console I/O via External USB-to-UART (LPUART1) ------------------ */
int __io_putchar(int ch)
{
    uint8_t c = (uint8_t)ch;
    HAL_UART_Transmit(&hlpuart1, &c, 1, 100);
    return ch;
}

int __io_getchar(void)
{
    uint8_t c = 0;
    HAL_UART_Receive(&hlpuart1, &c, 1, HAL_MAX_DELAY);
    return c;
}

/* ---- STM32 HAL UART Interrupt Callbacks (USART1) ------------------------ */
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart == &huart1) {
        uint16_t next = (uint16_t)((s_head + 1u) & RX_RING_MASK);
        if (next != s_tail) {
            s_ring[s_head] = s_rx_byte;
            s_head = next;
        }
        HAL_UART_Receive_IT(&huart1, &s_rx_byte, 1);
    }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart == &huart1) {
        huart->ErrorCode = HAL_UART_ERROR_NONE;
        HAL_UART_Receive_IT(&huart1, &s_rx_byte, 1);
    }
}

/* ---- 6 Platform Callbacks for Portable N58 Driver ----------------------- */
static int stm32_uart_write(void *ctx, const uint8_t *data, size_t len, uint32_t timeout_ms)
{
    (void)ctx;
    return (HAL_UART_Transmit(&huart1, (uint8_t *)data, (uint16_t)len, timeout_ms) == HAL_OK) ? 0 : -1;
}

static bool stm32_uart_read_byte(void *ctx, uint8_t *out_byte)
{
    (void)ctx;
    if (s_tail == s_head) return false;
    *out_byte = s_ring[s_tail];
    s_tail = (uint16_t)((s_tail + 1u) & RX_RING_MASK);
    return true;
}

static void     stm32_uart_flush(void *ctx)          { (void)ctx; s_tail = s_head; }
static void     stm32_delay_ms(void *ctx, uint32_t ms) { (void)ctx; HAL_Delay(ms); }
static uint32_t stm32_get_tick_ms(void *ctx)         { (void)ctx; return HAL_GetTick(); }

static void stm32_gpio_write(void *ctx, n58_pin_t pin, bool high)
{
    (void)ctx;
    GPIO_PinState st = high ? GPIO_PIN_SET : GPIO_PIN_RESET;
    if (pin == N58_PIN_ENB) HAL_GPIO_WritePin(LS_ENB_GPIO_Port, LS_ENB_Pin, st);
    if (pin == N58_PIN_PWR) HAL_GPIO_WritePin(LS_PWR_GPIO_Port, LS_PWR_Pin, st);
    if (pin == N58_PIN_RST) HAL_GPIO_WritePin(LS_RST_GPIO_Port, LS_RST_Pin, st);
}

/* ---- Combined Full Test Runner ------------------------------------------ */
#define STEP(name, call)                                                          \
    do {                                                                          \
        n58_status_t _s = (call);                                                 \
        printf("%-22s %s (%d)\r\n", name, _s == N58_OK ? "OK" : "FAIL", (int)_s); \
        if (_s != N58_OK) return;                                                 \
    } while (0)

void N58_RunDemo(void)
{
    static n58_t modem;
    const n58_io_t io = {
        .ctx            = NULL,
        .uart_write     = stm32_uart_write,
        .uart_read_byte = stm32_uart_read_byte,
        .uart_flush     = stm32_uart_flush,
        .gpio_write     = stm32_gpio_write,
        .delay_ms       = stm32_delay_ms,
        .get_tick_ms    = stm32_get_tick_ms,
    };

    char resp[512], ip[32];
    int csq = 99;
    size_t n = 0;
    static const char tcp_http_req[] =
        "GET / HTTP/1.0\r\nHost: " TCP_HOST "\r\nConnection: close\r\n\r\n";
    uint8_t rx[512];

    setvbuf(stdout, NULL, _IONBF, 0);
    s_head = s_tail = 0;
    HAL_UART_Receive_IT(&huart1, &s_rx_byte, 1);

    printf("\r\n=== LogiStream Connect Pro (N58-CA-081AS1) Complete Test ===\r\n");

    /* 1. Power & Module Identification */
    STEP("Driver init",     n58_init(&modem, &io));
    STEP("Power on",        n58_power_on(&modem));

    if (n58_get_version(&modem, resp, sizeof(resp)) == N58_OK) printf("Firmware: %s\r\n", resp);
    if (n58_get_imei(&modem, resp, sizeof(resp))    == N58_OK) printf("IMEI:     %s\r\n", resp);
    if (n58_get_iccid(&modem, resp, sizeof(resp))   == N58_OK) printf("ICCID:    %s\r\n", resp);

    /* 2. SIM, Signal & 4G Network Registration */
    STEP("SIM check",       n58_check_sim(&modem));
    STEP("Signal check",    n58_get_signal(&modem, &csq));
    printf("CSQ = %d (99 = no signal), approx %d dBm\r\n",
           csq, (csq == 99) ? 0 : (-113 + 2 * csq));

    STEP("4G registration", n58_wait_registered(&modem, 60000));
    if (n58_get_operator(&modem, resp, sizeof(resp)) == N58_OK) {
        printf("Operator: %s\r\n", resp);
    }

    /* 3. Cellular Data (IPv4) */
    STEP("Data connect",    n58_data_connect(&modem, SIM_APN, ip, sizeof(ip)));
    printf("IP: %s\r\n", ip);

    /* 4. TCP Client Test (non-fatal if SIM has no active data plan) */
    if (n58_tcp_open(&modem, 0, TCP_HOST, TCP_PORT) == N58_OK) {
        printf("TCP open               OK (0)\r\n");
        if (n58_tcp_send(&modem, 0, (const uint8_t *)tcp_http_req, (uint16_t)strlen(tcp_http_req)) == N58_OK) {
            printf("TCP send               OK (0)\r\n");
            n = n58_read(&modem, rx, sizeof(rx) - 1, 5000, 1500);
            rx[n] = '\0';
            printf("TCP recv               %u bytes\r\n%s\r\n", (unsigned)n, (char *)rx);
        } else {
            printf("TCP send               FAIL\r\n");
        }
        printf("TCP close              %d\r\n", (int)n58_tcp_close(&modem, 0));
    } else {
        printf("TCP open               FAIL\r\n");
    }

    /* 5. HTTP GET Test (non-fatal) */
    if (n58_http_get(&modem, HTTP_URL, 80, resp, sizeof(resp), &n) == N58_OK) {
        printf("HTTP GET               OK (%u bytes)\r\n%.120s...\r\n", (unsigned)n, resp);
    } else {
        printf("HTTP GET               FAIL\r\n");
    }

    /* 6. MQTT Publish/Subscribe Test (non-fatal) */
    if (n58_mqtt_connect(&modem, MQTT_BROKER, MQTT_PORT, "n58_wb55_client", NULL, NULL, 60) == N58_OK) {
        printf("MQTT connect           OK (0)\r\n");
        printf("MQTT sub               %d\r\n", (int)n58_mqtt_subscribe(&modem, MQTT_TOPIC, 0));
        printf("MQTT pub               %d\r\n", (int)n58_mqtt_publish(&modem, MQTT_TOPIC, "hello from N58", 0, false));
        printf("MQTT disconnect        %d\r\n", (int)n58_mqtt_disconnect(&modem));
    } else {
        printf("MQTT connect           FAIL\r\n");
    }

    /* 7. SMS Test (optional: set SMS_NUMBER above) */
    if (SMS_NUMBER != NULL) {
        printf("SMS send               %d\r\n", (int)n58_sms_send(&modem, SMS_NUMBER, "Hello from LogiStream N58!"));
    }

    /* 8. BLE & GNSS */
    STEP("BLE enable",      n58_ble_enable(&modem));
    STEP("GNSS enable",     n58_gnss_on(&modem));
    HAL_Delay(2000);
    if (n58_gnss_position(&modem, resp, sizeof(resp)) == N58_OK) {
        printf("GNSS: %s\r\n", resp);
    }

    printf("=== All tests completed ===\r\n");
}
