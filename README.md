# Neoway N58 Portable C Driver (`n58.h` / `n58.c`)

A lightweight, **MCU-agnostic 2-file C driver** for the **Neoway N58-CA-081AS1** 4G LTE / 2G / BLE / GNSS modem (tested on the **LogiStream Connect Pro** with an **STM32WB55CGU6**).

Zero platform headers are included in `n58.h` or `n58.c`. Port it to any microcontroller (STM32, ESP32, NXP, TI, Arduino, Linux) by implementing 6 small hardware callbacks in `n58_io_t`.

## Features

- **Power & Reset Control:** Safe power-on (`AT` pre-probe so an already-running modem isn't toggled off), graceful software power-off (`AT$MYPOWEROFF`), and hardware reset.
- **Diagnostics & Cellular Network:** Firmware version (`AT+GMR`), IMEI (`AT+CGSN`), ICCID (`AT+CCID`), SIM check (`AT+CPIN?`), signal quality (`AT+CSQ`), operator readout (`AT+COPS?`), LTE registration (`AT+CEREG?`), and IPv4 PPP attach (`AT+CGDCONT` + `AT+XIIC`).
- **TCP Client:** Open, send, stream-read, and close sockets (`0..5`).
- **HTTP Client:** `GET` and `POST` (form, text, JSON, XML, HTML) via `AT+HTTPPARA` / `AT+HTTPSETUP` / `AT+HTTPACTION`.
- **MQTT Client:** Connect, subscribe, publish, and disconnect (`MQTTMUX=0`).
- **SMS:** Text-mode SMS sending (`AT+CMGF=1`, `AT+CMGS`).
- **BLE, GNSS & Utilities:** BLE enable (idempotent check), GNSS power on/off and NMEA position query (`AT$MYGPSPWR`, `AT$MYGPSPOS`), sleep mode (`AT+ENPWRSAVE`), and RTC clock (`AT+CCLK?`).

## Repository Structure

```text
neoway-n58-driver/
├── n58.h                       # Portable driver header (zero MCU dependencies)
├── n58.c                       # Portable driver implementation (C11, zero warnings)
├── examples/
│   └── stm32wb55_demo.c        # Complete STM32WB55CGU6 bring-up & feature test
├── README.md
└── LICENSE                     # MIT License
```

## Hardware Wiring (STM32WB55CGU6 + LogiStream Connect Pro)

### Modem UART & Control Pins (`USART1`)

| STM32WB55 Pin | LogiStream Connect Pro | Notes |
| :--- | :--- | :--- |
| `PB6` (`USART1_TX`) | `RXD` | Crossed TX -> RX |
| `PB7` (`USART1_RX`) | `TXD` | Crossed RX <- TX |
| `PA5` (`LS_ENB`) | `ENB` | Active-high supply enable |
| `PA6` (`LS_PWR`) | `PWR` | Active-high power key (2.5 s pulse) |
| `PA7` (`LS_RST`) | `RST` | Active-high reset (>50 ms pulse) |
| `GND` | `GND` | Common ground required |
| *Unconnected* | `RTS`, `CTS`, `VTGT` | Leave `LOGIC` link at default `3V3` |

### External USB-to-UART PC Console (`LPUART1`)

| STM32WB55 Pin | USB-to-UART Adapter | Notes |
| :--- | :--- | :--- |
| `PA2` (`LPUART1_TX`) | `RXD` | Sends `printf` logs to PC (115200 8N1) |
| `PA3` (`LPUART1_RX`) | `TXD` | Optional keyboard input |
| `GND` | `GND` | Common ground required |
| *Do not connect* | `VCC` / `3V3` / `5V` | Set adapter jumper to **3.3 V logic** |

### Power & Antennas

- Power the LogiStream Connect Pro separately with a **5 V / 3 A** supply on `VIN` (do not power from the MCU's 3.3 V regulator or a PC USB port).
- **Flat black FPC antenna** -> `4G/2G` U.FL connector.
- **Square ceramic patch antenna** -> `GNSS` U.FL connector (ceramic face up, near a window or outdoors for a fix).

## STM32CubeMX Setup

1. **SYS:** Debug = `Serial Wire`.
2. **RCC:** HSE = `Crystal/Ceramic Resonator` (32 MHz); `SYSCLK` = **64 MHz**.
3. **USART1:** Asynchronous, `115200` 8N1, no flow control (`PB6`/`PB7`). Enable **USART1 global interrupt** in NVIC.
4. **LPUART1:** Asynchronous, `115200` 8N1, no flow control (`PA2`/`PA3`). Ensure **LPUART1 Clock Mux** is set to **PCLK1** or **SYSCLK** (not LSE).
5. **GPIO Outputs:** `PA5` (`LS_ENB`), `PA6` (`LS_PWR`), `PA7` (`LS_RST`) — Push-Pull, No Pull, initial level **Low**.

## Porting to Any Other Microcontroller

Drop `n58.h` and `n58.c` into your project and fill out `n58_io_t`:

```c
n58_t modem;
n58_io_t io = {
    .ctx            = my_platform_ctx, // optional
    .uart_write     = my_uart_write,   // returns 0 on success
    .uart_read_byte = my_uart_read,    // non-blocking, returns true if 1 byte read
    .uart_flush     = my_uart_flush,   // optional (may be NULL)
    .gpio_write     = my_gpio_write,   // optional (may be NULL)
    .delay_ms       = my_delay_ms,
    .get_tick_ms    = my_get_tick_ms,
};

n58_init(&modem, &io);
n58_power_on(&modem);
```

## Notes

- **IPv4 vs IPv6:** Carriers such as Vi India default to IPv6 on LTE attach. `n58_data_connect()` resets any existing PPP link (`AT+XIIC=0`) and explicitly requests an IPv4 context (`AT+CGDCONT=1,"IP","<apn>"`) so TCP, HTTP, and MQTT work reliably.
- **Common India APNs:** Vi = `"www"`, Airtel = `"airtelgprs.com"`, Jio = `"jionet"`.

## License

MIT License — see `LICENSE` for details.
