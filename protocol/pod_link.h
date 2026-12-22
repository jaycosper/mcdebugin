/*
 * Handheld <-> pod link: message format and command set constants.
 *
 * Specs: protocol/pod-link-protocol.md (framing, header, CRC) and protocol/pod-commands.md
 * (command codes and payload layouts). Mirrors pod/fw/inc/protocol_pkg.sv; keep the two
 * in sync.
 *
 * All words are uint32_t, sent least-significant byte first (native little-endian on the STM32).
 */
#ifndef POD_LINK_H
#define POD_LINK_H

#include <stdint.h>

/* ---- Message format ---------------------------------------------------- */

#define POD_MARKER            0xA5u
#define POD_MAX_PAYLOAD_WORDS 64u
#define POD_MAX_RW_BYTES      128u   /* READ / WRITE byte count limit */
#define POD_IDLE_GAP_BITS     40u    /* line idle that ends a message on the pod */

/* Header word: [31:24] marker, [23:16] payload length (words), [15:8] tag, [7:0] cmd/rsp */
#define POD_HDR(cmd, tag, len) \
    (((uint32_t)POD_MARKER << 24) | ((uint32_t)(uint8_t)(len) << 16) | \
     ((uint32_t)(uint8_t)(tag) << 8) | (uint32_t)(uint8_t)(cmd))
#define POD_HDR_MARKER(h) ((uint8_t)((h) >> 24))
#define POD_HDR_LEN(h)    ((uint8_t)((h) >> 16))
#define POD_HDR_TAG(h)    ((uint8_t)((h) >> 8))
#define POD_HDR_CODE(h)   ((uint8_t)(h))

/* CRC-32/MPEG-2 over header + payload words: STM32F4 CRC unit (reset, write words to DR).
 * Test vectors: {0xA5000001} -> 0x2F526D92; {0xA5020701, 0x12345678, 0xDEADBEEF} -> 0x22589D85 */
#define POD_CRC_POLY 0x04C11DB7u
#define POD_CRC_INIT 0xFFFFFFFFu

/* ---- Responses ----------------------------------------------------------- */

#define POD_RSP_ERROR_FLAG 0x80u   /* error response: cmd_rsp = command | flag, 1 payload word */

enum pod_err {
    POD_ERR_UNKNOWN_CMD = 1,
    POD_ERR_BAD_LENGTH  = 2,
    POD_ERR_BAD_PARAM   = 3,   /* detail ([15:8]) = offending payload word index */
    POD_ERR_WRONG_MODE  = 4,
    POD_ERR_BUSY        = 5,
    POD_ERR_NOT_IMPL    = 6,
    POD_ERR_NO_POWER    = 7,   /* target supply not good (PIN_SHORT_TEST, SET_MODE RUN) */
    POD_ERR_FLASH       = 8,   /* updater: detail POD_FW_ERR_* */
};
#define POD_ERR_CODE(w)   ((uint8_t)(w))
#define POD_ERR_DETAIL(w) ((uint8_t)((w) >> 8))

/* ---- Command codes ------------------------------------------------------- */

enum pod_cmd {
    POD_CMD_GET_STATUS      = 0x01,
    POD_CMD_GET_MODE        = 0x02,
    POD_CMD_SET_MODE        = 0x03,
    POD_CMD_GET_IDLE        = 0x04,
    POD_CMD_SET_IDLE        = 0x05,
    POD_CMD_GET_PINS        = 0x06,
    POD_CMD_GET_CLOCK       = 0x08,
    POD_CMD_GET_CLOCK_CFG   = 0x09,
    POD_CMD_SET_CLOCK_CFG   = 0x0A,
    POD_CMD_GET_BUS         = 0x0B,
    POD_CMD_SET_BUS         = 0x0C,
    POD_CMD_READ            = 0x10,
    POD_CMD_WRITE           = 0x11,
    POD_CMD_FILL            = 0x12,
    POD_CMD_RAM_TEST        = 0x20,
    POD_CMD_ROM_CRC         = 0x21,
    POD_CMD_READ_LOOP       = 0x22,
    POD_CMD_WRITE_LOOP      = 0x23,
    POD_CMD_GET_TEST_STATUS = 0x28,
    POD_CMD_STOP_TEST       = 0x29,
    POD_CMD_GET_TEST_ERRORS = 0x2A,
    POD_CMD_PIN_SHORT_TEST  = 0x30,
    POD_CMD_SIG_CONFIG      = 0x38,
    POD_CMD_GET_SIGNATURE   = 0x39,
    POD_CMD_GET_RUN_STATUS  = 0x40,
    POD_CMD_GET_CPU_REGS    = 0x41,
    /* field firmware update (pod-commands.md section 9a, pod/docs/fw-update.md) */
    POD_CMD_FW_ENTER_UPDATER = 0x50,   /* application and updater */
    POD_CMD_FW_INFO          = 0x51,   /* updater only, as the rest */
    POD_CMD_FW_ERASE         = 0x52,
    POD_CMD_FW_WRITE         = 0x53,
    POD_CMD_FW_READ          = 0x54,
    POD_CMD_FW_CRC           = 0x55,
    POD_CMD_FW_COMMIT        = 0x56,
    POD_CMD_FW_BOOT          = 0x57,
    POD_CMD_ECHO            = 0x7F,
};

/* ---- Common fields ------------------------------------------------------- */

enum pod_mode  { POD_MODE_TEST = 0, POD_MODE_RUN = 1, POD_MODE_STOP = 2,
                 POD_MODE_UPDATE = 3 /* the updater runs (reported only) */ };

/* SET_MODE w0 options (RUN; other bits 0) */
#define POD_MODE_PULSE_RESET  (1u << 8)   /* pull the target /RESET low ~100 ms first */
#define POD_MODE_OUT0_CMOS    (1u << 9)   /* OUT (C),0 writes 0xFF (CMOS Z84C00), else 0x00 */
enum pod_space { POD_SPACE_MEM = 0, POD_SPACE_IO = 1, POD_SPACE_M1 = 2 };
enum pod_clk_src { POD_CLK_AUTO = 0, POD_CLK_TARGET = 1, POD_CLK_INTERNAL = 2 };

/* Bus address word (BA) */
#define POD_BA(addr, space, fixed) \
    ((uint32_t)(uint16_t)(addr) | ((uint32_t)((space) & 3u) << 16) | ((fixed) ? (1u << 20) : 0u))

/* Bus status word (BS), first word of READ/WRITE/FILL responses */
#define POD_BS_WAIT_TIMEOUT (1u << 0)
#define POD_BS_CLK_LOST     (1u << 1)
#define POD_BS_INTERNAL     (1u << 2)
#define POD_BS_WAITS(w)     ((uint16_t)((w) >> 16))

/* GET_STATUS word 2 */
#define POD_ST_MODE(w)        ((w) & 0xFu)
#define POD_ST_CLK_PRESENT    (1u << 8)
#define POD_ST_CLK_INTERNAL   (1u << 9)
#define POD_ST_TEST_RUNNING   (1u << 10)
#define POD_ST_TGT_POWER      (1u << 11)
#define POD_ST_TGT_MV(w)      ((uint16_t)((w) >> 16))
#define POD_ST_IMAGE(w)       (((w) >> 4) & 0xFu)
#define POD_IMAGE_APP         0u     /* the application runs */
#define POD_IMAGE_UPDATER     1u     /* the updater (golden image) runs */

/* Field firmware update (pod-commands.md section 9a) */
#define POD_FW_FLASH_SIZE     0x200000u  /* W25Q16JV (the map uses the first 2 MB of any larger flash) */
#define POD_FW_SLOT_BASE      0x100000u  /* application image */
#define POD_FW_REC_ADDR       0x1FF000u  /* commit record; the slot ends here */
#define POD_FW_SLOT_SIZE      (POD_FW_REC_ADDR - POD_FW_SLOT_BASE)
#define POD_FW_REC_MAGIC      0x49444F50u  /* "PODI" */
#define POD_FW_SECTOR         0x1000u    /* FW_ERASE sizes */
#define POD_FW_BLOCK          0x10000u
#define POD_FW_PAGE           256u       /* FW_WRITE must not cross a page */
#define POD_FW_ERR_CRC        1u         /* ERR_FLASH details */
#define POD_FW_ERR_TIMEOUT    2u
#define POD_FW_ERR_NO_IMAGE   3u
/* FW_INFO word 3 */
#define POD_FWI_REC_VALID     (1u << 0)
#define POD_FWI_IMAGE_OK      (1u << 1)
#define POD_FWI_RECONFIG_ERR  (1u << 2)
#define POD_FWI_REC_BLANK     (1u << 3)

/* GET_CLOCK word 0 */
#define POD_CLK_PRESENT       (1u << 0)
#define POD_CLK_MEAS_VALID    (1u << 1)
#define POD_CLK_ON_INTERNAL   (1u << 2)
#define POD_CLK_LOSSES(w)     ((uint8_t)((w) >> 8))
#define POD_CLK_GLITCHES(w)   ((uint16_t)((w) >> 16))

/* SET_CLOCK_CFG word 0 */
#define POD_CLKCFG_CLEAR_COUNTS (1u << 8)

/* GET_IDLE / SET_IDLE (w3: kick count, GET only) */
#define POD_IDLE_WD_EN          (1u << 0)
#define POD_IDLE_REFRESH_EN     (1u << 1)
#define POD_IDLE_W0(wd_en, rf_en, wd_space, wd_value) \
    (((wd_en) ? POD_IDLE_WD_EN : 0u) | ((rf_en) ? POD_IDLE_REFRESH_EN : 0u) | \
     ((uint32_t)((wd_space) & 1u) << 8) | ((uint32_t)(uint8_t)(wd_value) << 16))
#define POD_IDLE_W1(wd_addr, rf_addr) \
    ((uint32_t)(uint16_t)(wd_addr) | ((uint32_t)(uint16_t)(rf_addr) << 16))

/* Pin word (GET_PINS w0/w1 combined as {w1[7:0], w0[23:0]}, PIN_SHORT_TEST w0/w1/w3) */
#define POD_PIN_A(n)    (1u << (n))          /* A0..A15 */
#define POD_PIN_D(n)    (1u << (16 + (n)))   /* D0..D7 */
#define POD_PIN_M1      (1u << 24)
#define POD_PIN_MREQ    (1u << 25)
#define POD_PIN_IORQ    (1u << 26)
#define POD_PIN_RD      (1u << 27)
#define POD_PIN_WR      (1u << 28)
#define POD_PIN_RFSH    (1u << 29)
#define POD_PIN_HALT    (1u << 30)
#define POD_PIN_BUSACK  (1u << 31)

/* GET_PINS */
#define POD_PINS_ADDR(w0)  ((uint16_t)(w0))
#define POD_PINS_DATA(w0)  ((uint8_t)((w0) >> 16))
#define POD_PINS_WORD(w0, w1) (((w0) & 0x00FFFFFFu) | ((uint32_t)(uint8_t)(w1) << 24))
#define POD_PINS_WAIT      (1u << 0)   /* w2 */
#define POD_PINS_INT       (1u << 1)
#define POD_PINS_NMI       (1u << 2)
#define POD_PINS_RESET     (1u << 3)
#define POD_PINS_BUSREQ    (1u << 4)
#define POD_PINS_CLK       (1u << 5)
#define POD_PINS_PROBE     (1u << 6)

/* GET_PINS w3-w5: activity, same bit layouts as w0-w2 (1 = the line changed level since the
 * previous GET_PINS, within about the last second). Combine w3/w4 like the levels with
 * POD_PINS_WORD(w3, w4). */
typedef enum {
    POD_PIN_LOW      = 0,
    POD_PIN_HIGH     = 1,
    POD_PIN_TOGGLING = 2,
} pod_pin_state_t;

/* State of the line(s) in mask: level and activity words of the same layout. */
static inline pod_pin_state_t pod_pin_state(uint32_t level, uint32_t activity, uint32_t mask)
{
    if (activity & mask)
        return POD_PIN_TOGGLING;
    return (level & mask) ? POD_PIN_HIGH : POD_PIN_LOW;
}

/* PIN_SHORT_TEST: w0 read-low mask, w1 read-high mask, w2 below, w3 lines read in pattern k */
#define POD_PST_NFAIL(w2)    ((uint8_t)(w2))
#define POD_PST_FIRST_K(w2)  ((uint8_t)((w2) >> 8))
#define POD_PST_NPATTERNS    56u
/* Pattern k as driven (compare with w3) */
static inline uint32_t pod_pst_pattern(unsigned k)
{
    if (k < 24u) return 0xFF000000u | (1u << k);
    if (k < 48u) return 0xFF000000u | (0x00FFFFFFu & ~(1u << (k - 24u)));
    return (uint32_t)(uint8_t)~(1u << (k - 48u)) << 24;
}

/* SIG_CONFIG */
#define POD_SIG_EN         (1u << 0)   /* w0 */
#define POD_SIG_ADDR_QUAL  (1u << 1)   /* w0 */
#define POD_SIG_W1(start, stop) \
    ((uint32_t)(uint16_t)(start) | ((uint32_t)(uint16_t)(stop) << 16))
#define POD_SIG_DELAY_MAX  15u          /* w2 [3:0], ticks */

/* GET_SIGNATURE w0 (w1 samples in the last window, w2 windows, w3 first signature) */
#define POD_SIG_VALUE(w0)  ((uint16_t)(w0))
#define POD_SIG_VALID      (1u << 16)
#define POD_SIG_STABLE     (1u << 17)
#define POD_SIG_CHANGED    (1u << 18)
#define POD_SIG_OVERRUN    (1u << 19)
#define POD_SIG_ENABLED    (1u << 20)
#define POD_SIG_OPEN       (1u << 21)

/* GET_RUN_STATUS w0 (w1 last fetch address, w2 fetches, w3 bus cycles, w4 INT acks [15:0] and
 * NMI requests [31:16], w5 wait states, w6 clock stops [15:0] and glitches [31:16], w7 ms) */
#define POD_RUN_RUNNING      (1u << 0)
#define POD_RUN_IN_RESET     (1u << 1)   /* core held in reset (entering, /RESET pulse, /RESET low) */
#define POD_RUN_TGT_RESET    (1u << 2)   /* target /RESET low now */
#define POD_RUN_HALTED       (1u << 3)
#define POD_RUN_BUS_GRANTED  (1u << 4)   /* /BUSREQ honoured, /BUSACK low */
#define POD_RUN_WAITING      (1u << 5)   /* target /WAIT low now */
#define POD_RUN_NO_CLOCK     (1u << 6)
#define POD_RUN_STOPPED      (1u << 7)   /* a RUN ended; counters and registers frozen */
#define POD_RUN_CUT          (1u << 8)   /* ... by cutting a machine cycle (/WAIT, no clock) */
#define POD_RUN_PULSING      (1u << 9)   /* board /RESET pulse in progress */
#define POD_RUN_RESETS(w0)   ((uint16_t)((w0) >> 16))   /* target /RESETs during RUN */

/* GET_CPU_REGS (Z80): w0 {AF', AF}, w1 {BC', BC}, w2 {DE', DE}, w3 {HL', HL}, w4 {IY, IX},
 * w5 {PC, SP}, w6 below. Taken at every opcode fetch (prefix bytes too) and at Stop. */
#define POD_REG_LO(w)        ((uint16_t)(w))
#define POD_REG_HI(w)        ((uint16_t)((w) >> 16))
#define POD_REGS_I(w6)       ((uint8_t)(w6))
#define POD_REGS_R(w6)       ((uint8_t)((w6) >> 8))
#define POD_REGS_IM(w6)      (((w6) >> 16) & 3u)
#define POD_REGS_IFF1        (1u << 18)
#define POD_REGS_IFF2        (1u << 19)
#define POD_REGS_VALID       (1u << 24)
#define POD_REGS_AT_STOP     (1u << 25)

/* HP 5004A LFSR step (x^16 + x^12 + x^9 + x^7 + 1), for checks on the handheld */
static inline uint16_t pod_sig_step(uint16_t q, unsigned bit)
{
    unsigned fb = (bit ^ (q >> 6) ^ (q >> 8) ^ (q >> 11) ^ (q >> 15)) & 1u;
    return (uint16_t)((q << 1) | fb);
}

/* HP 4-character form, sig[15:12] first; out needs 5 bytes */
static inline void pod_sig_hp(uint16_t sig, char out[5])
{
    static const char hp[] = "0123456789ACFHPU";
    for (int i = 0; i < 4; i++) out[i] = hp[(sig >> (12 - 4 * i)) & 0xFu];
    out[4] = '\0';
}

/* Internal clock NCO step for f_hz, given the pod tick frequency (GET_CLOCK word 6) */
static inline uint32_t pod_nco_step(uint32_t f_hz, uint32_t f_tick_hz)
{
    return (uint32_t)((((uint64_t)f_hz << 33) + f_tick_hz / 2u) / f_tick_hz);
}

/* Image CRC (FW_CRC, FW_COMMIT): CRC-32/MPEG-2 over bytes, each MSB first. Start with
   crc = POD_CRC_INIT; the STM32 CRC unit gives the same for whole big-endian words. */
static inline uint32_t pod_fw_crc(uint32_t crc, const uint8_t *p, uint32_t n)
{
    while (n--) {
        crc ^= (uint32_t)*p++ << 24;
        for (int i = 0; i < 8; i++) crc = (crc & 0x80000000u) ? (crc << 1) ^ POD_CRC_POLY : crc << 1;
    }
    return crc;
}

#endif /* POD_LINK_H */
