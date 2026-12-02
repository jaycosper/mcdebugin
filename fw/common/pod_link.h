/*
 * Handheld <-> pod link: message format and command set constants.
 *
 * Specs: docs/pod-link-protocol.md (framing, header, CRC) and docs/pod-commands.md
 * (command codes and payload layouts). Mirrors fw/generic-pod/inc/protocol_pkg.sv; keep the two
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
    POD_CMD_ECHO            = 0x7F,
};

/* ---- Common fields ------------------------------------------------------- */

enum pod_mode  { POD_MODE_TEST = 0, POD_MODE_RUN = 1, POD_MODE_STOP = 2 };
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

/* GET_CLOCK word 0 */
#define POD_CLK_PRESENT       (1u << 0)
#define POD_CLK_MEAS_VALID    (1u << 1)
#define POD_CLK_ON_INTERNAL   (1u << 2)
#define POD_CLK_LOSSES(w)     ((uint8_t)((w) >> 8))
#define POD_CLK_GLITCHES(w)   ((uint16_t)((w) >> 16))

/* SET_CLOCK_CFG word 0 */
#define POD_CLKCFG_CLEAR_COUNTS (1u << 8)

/* Internal clock NCO step for f_hz, given the pod tick frequency (GET_CLOCK word 6) */
static inline uint32_t pod_nco_step(uint32_t f_hz, uint32_t f_tick_hz)
{
    return (uint32_t)((((uint64_t)f_hz << 33) + f_tick_hz / 2u) / f_tick_hz);
}

#endif /* POD_LINK_H */
