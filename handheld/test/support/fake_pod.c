#include "fake_pod.h"

#include <string.h>

#include "crc32_mpeg2.h"

// The queue is kept in arrival order (ready_at_us), like bytes on a UART line.
static void enqueue(fake_pod_t *p, const uint32_t *words, size_t nbytes, uint32_t ready_at) {
    if (p->q_count == FAKE_POD_QUEUE) {
        return;  // a real UART would overrun; the tests never get here
    }
    unsigned i = p->q_count;
    while (i > 0 && (int32_t)(p->queue[i - 1].ready_at_us - ready_at) > 0) {
        p->queue[i] = p->queue[i - 1];
        i--;
    }
    fake_pod_frame_t *f = &p->queue[i];
    f->nbytes = nbytes;
    memcpy(f->words, words, (nbytes + 3) / 4 * sizeof(uint32_t));
    f->ready_at_us = ready_at;
    p->q_count++;
}

static void dequeue(fake_pod_t *p) {
    p->q_count--;
    memmove(&p->queue[0], &p->queue[1], p->q_count * sizeof p->queue[0]);
}

static bool fake_send(void *ctx, const uint32_t *words, size_t nwords) {
    fake_pod_t *p = ctx;
    if (p->refuse_sends) {
        p->refuse_sends--;
        return false;
    }
    size_t nbytes = nwords * 4;
    p->last_rx_bytes = nbytes;
    memcpy(p->last_rx, words, nbytes);

    if (p->drop_commands) {
        p->drop_commands--;
        return true;
    }

    // The pod's receive path: frame ends at line idle, so a message shorter than its header
    // says is cut short and dropped, exactly like bad markers and lengths.
    pod_hdr_t h;
    pod_status_t st = pod_msg_decode(words, nbytes, crc32_mpeg2_words, &h);
    if (st == POD_ERR_CRC) {
        p->rx_crc_errors++;
        return true;
    }
    if (st != POD_OK) {
        p->rx_dropped++;
        return true;
    }
    p->rx_good++;

    uint32_t rsp[POD_MSG_MAX_WORDS];
    size_t n = pod_msg_encode(rsp, h.code, h.tag, words + 1, h.len_words, crc32_mpeg2_words);
    uint32_t ready = p->now + p->response_delay_us;

    if (p->stale_responses) {
        p->stale_responses--;
        uint32_t stale[POD_MSG_MAX_WORDS];
        pod_msg_encode(stale, h.code, (uint8_t)(h.tag - 1), words + 1, h.len_words,
                       crc32_mpeg2_words);
        enqueue(p, stale, n * 4, ready);
    }
    p->last_tag_seen = h.tag;

    if (p->drop_responses) {
        p->drop_responses--;
        return true;
    }
    if (p->rewrite_response && h.len_words > 0) {
        p->rewrite_response--;
        rsp[1] ^= p->rewrite_xor;
        rsp[n - 1] = crc32_mpeg2_words(rsp, n - 1);
    }
    if (p->corrupt_responses) {
        p->corrupt_responses--;
        rsp[0] ^= 0x00000100u;  // flip a tag bit after the CRC was computed
    }
    enqueue(p, rsp, n * 4, ready);
    return true;
}

static size_t fake_receive(void *ctx, uint32_t *buf, size_t max_bytes) {
    fake_pod_t *p = ctx;
    if (p->q_count == 0) {
        return 0;
    }
    const fake_pod_frame_t *f = &p->queue[0];
    if ((int32_t)(p->now - f->ready_at_us) < 0) {
        return 0;
    }
    size_t n = f->nbytes;
    memcpy(buf, f->words, n < max_bytes ? n : max_bytes);
    dequeue(p);
    return n;
}

static void fake_flush_rx(void *ctx) {
    fake_pod_t *p = ctx;
    // Only frames that have already arrived are flushed; ones still "in flight" arrive later.
    while (p->q_count && (int32_t)(p->now - p->queue[0].ready_at_us) >= 0) {
        dequeue(p);
    }
}

static uint32_t fake_now_us(void *ctx) {
    fake_pod_t *p = ctx;
    p->now += p->tick_us;
    return p->now;
}

void fake_pod_init(fake_pod_t *p) {
    memset(p, 0, sizeof *p);
    p->tick_us = 1;
    p->response_delay_us = 20;
    p->transport = (pod_transport_t){
        .ctx = p,
        .send = fake_send,
        .receive = fake_receive,
        .flush_rx = fake_flush_rx,
        .now_us = fake_now_us,
    };
}

void fake_pod_inject_frame(fake_pod_t *p, const uint32_t *words, size_t nbytes) {
    enqueue(p, words, nbytes, p->now);
}
