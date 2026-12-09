// Register-level SDIO host (RM0090 §31). Errata (ES0206) avoided: no hardware flow control, no
// NEGEDGE clock; the CRC error flagged on R3 (which has no CRC) is ignored.
#include "sdio_hw.h"

#include <stddef.h>
#include <string.h>

#include "bsp.h"
#include "gpio.h"
#include "stm32f4xx.h"

#define SDIOCLK_HZ   45000000u
#define CMD_TIMEOUT  10000u  // us
#define BURST_BLOCKS 16u
#define STATIC_FLAGS 0x00C007FFu
#define DATA_ERRORS  (SDIO_STA_DCRCFAIL | SDIO_STA_DTIMEOUT | SDIO_STA_RXOVERR | SDIO_STA_STBITERR)

static uint32_t card_hz = SD_INIT_HZ;

void sdio_hw_init(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOCEN | RCC_AHB1ENR_GPIODEN;
    RCC->APB2ENR |= RCC_APB2ENR_SDIOEN;
    (void)RCC->APB2ENR;
    for (unsigned pin = 8; pin <= 11u; pin++)
        gpio_config(GPIOC, pin, GPIO_MODE_AF, 12, GPIO_PULL_UP, GPIO_SPEED_VERY_HIGH);
    gpio_config(GPIOC, 12, GPIO_MODE_AF, 12, GPIO_PULL_NONE, GPIO_SPEED_VERY_HIGH);  // CK
    gpio_config(GPIOD, 2, GPIO_MODE_AF, 12, GPIO_PULL_UP, GPIO_SPEED_VERY_HIGH);     // CMD
    gpio_config(GPIOD, 3, GPIO_MODE_IN, 0, GPIO_PULL_UP, GPIO_SPEED_LOW);            // detect
    SDIO->POWER = 0;
    SDIO->CLKCR = 0;
}

bool sdio_hw_card_detect(void) { return (GPIOD->IDR & (1u << 3)) == 0u; }

static void set_clock(void *ctx, uint32_t hz) {
    (void)ctx;
    uint32_t div = (SDIOCLK_HZ + hz - 1u) / hz;  // round down the card clock
    div = div < 2u ? 0u : div - 2u;
    if (div > 255u) div = 255u;
    card_hz = SDIOCLK_HZ / (div + 2u);
    if (SDIO->POWER != 3u) {
        SDIO->POWER = 3u;
        bsp_delay_us(1000);
    }
    SDIO->CLKCR = (SDIO->CLKCR & SDIO_CLKCR_WIDBUS) | SDIO_CLKCR_CLKEN | div;
    bsp_delay_us(10);
}

static void set_wide(void *ctx, bool wide) {
    (void)ctx;
    uint32_t v = SDIO->CLKCR & ~SDIO_CLKCR_WIDBUS;
    SDIO->CLKCR = v | (wide ? SDIO_CLKCR_WIDBUS_0 : 0u);
}

static sd_host_res_t host_cmd(void *ctx, uint8_t idx, uint32_t arg, sd_resp_t t, uint32_t r[4]) {
    (void)ctx;
    SDIO->ICR = STATIC_FLAGS;
    SDIO->ARG = arg;
    uint32_t wait = t == SD_RESP_NONE ? 0u
                    : t == SD_RESP_R2 ? SDIO_CMD_WAITRESP
                                      : SDIO_CMD_WAITRESP_0;
    SDIO->CMD = (uint32_t)idx | wait | SDIO_CMD_CPSMEN;
    uint32_t done = t == SD_RESP_NONE ? SDIO_STA_CMDSENT
                                      : (SDIO_STA_CMDREND | SDIO_STA_CCRCFAIL | SDIO_STA_CTIMEOUT);
    uint32_t t0 = bsp_now_us(), sta;
    while (((sta = SDIO->STA) & done) == 0u) {
        if (bsp_now_us() - t0 > CMD_TIMEOUT) {
            SDIO->CMD = 0;
            return SD_HOST_TIMEOUT;
        }
    }
    SDIO->ICR = STATIC_FLAGS;
    if (sta & SDIO_STA_CTIMEOUT) return SD_HOST_TIMEOUT;
    if ((sta & SDIO_STA_CCRCFAIL) && t != SD_RESP_R3) return SD_HOST_CRC;
    if (t == SD_RESP_NONE) return SD_HOST_OK;
    r[0] = SDIO->RESP1;
    if (t == SD_RESP_R2) {
        r[1] = SDIO->RESP2;
        r[2] = SDIO->RESP3;
        r[3] = SDIO->RESP4;
    } else if (t != SD_RESP_R3 && SDIO->RESPCMD != idx) {
        return SD_HOST_ERROR;
    }
    return SD_HOST_OK;
}

// One burst: CMD17/18 and its data, interrupts off while the FIFO is drained.
static sd_host_res_t read_burst(uint32_t arg, uint8_t *buf, uint32_t count, uint32_t *status) {
    uint32_t r[4];
    SDIO->DCTRL = 0;
    SDIO->ICR = STATIC_FLAGS;
    SDIO->DTIMER = card_hz / 4u;  // 250 ms per block (read timeout is 100 ms)
    SDIO->DLEN = count * SD_BLOCK;
    SDIO->DCTRL = (9u << SDIO_DCTRL_DBLOCKSIZE_Pos) | SDIO_DCTRL_DTDIR | SDIO_DCTRL_DTEN;
    sd_host_res_t h = host_cmd(NULL, count > 1u ? 18u : 17u, arg, SD_RESP_R1, r);
    if (h != SD_HOST_OK) {
        SDIO->DCTRL = 0;
        return h;
    }
    *status = r[0];
    uint32_t words = count * SD_BLOCK / 4u, sta;
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    uint32_t t0 = bsp_now_us();
    while (((sta = SDIO->STA) & (DATA_ERRORS | SDIO_STA_DATAEND)) == 0u) {
        if ((sta & SDIO_STA_RXFIFOHF) && words >= 8u) {
            for (unsigned i = 0; i < 8u; i++) {
                uint32_t w = SDIO->FIFO;
                memcpy(buf, &w, 4);
                buf += 4;
            }
            words -= 8u;
        }
        if (bsp_now_us() - t0 > 500000u) break;
    }
    while (words > 0u && (SDIO->STA & SDIO_STA_RXDAVL)) {
        uint32_t w = SDIO->FIFO;
        memcpy(buf, &w, 4);
        buf += 4;
        words--;
    }
    __set_PRIMASK(primask);
    sta = SDIO->STA;
    SDIO->DCTRL = 0;
    SDIO->ICR = STATIC_FLAGS;
    if (count > 1u) (void)host_cmd(NULL, 12, 0, SD_RESP_R1B, r);  // stop the transfer
    if (sta & SDIO_STA_DCRCFAIL) return SD_HOST_CRC;
    if (sta & SDIO_STA_DTIMEOUT) return SD_HOST_TIMEOUT;
    if ((sta & DATA_ERRORS) || words != 0u) return SD_HOST_ERROR;
    return SD_HOST_OK;
}

static sd_host_res_t host_read(void *ctx, uint32_t arg, uint8_t *buf, uint32_t count,
                               uint32_t *status) {
    (void)ctx;
    *status = 0;
    return read_burst(arg, buf, count, status);
}

static void delay(void *ctx, uint32_t us) {
    (void)ctx;
    bsp_delay_us(us);
}

static const sd_host_t host = {NULL, set_clock, set_wide, host_cmd, host_read, delay, BURST_BLOCKS};

const sd_host_t *sdio_hw_host(void) { return &host; }
