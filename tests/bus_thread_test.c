/**
 * @file bus_thread_test.c
 * @brief Two threads hammer one queue, half of it deferred as from an ISR; nothing may be lost or
 * torn.
 */
#include <pthread.h>
#include <stdio.h>

#include <ws/bus/bus.h>

#define MESSAGES 200000u

typedef struct {
    uint32_t seq;
    uint32_t inverse;
} payload_t;

static pthread_mutex_t s_mutex = PTHREAD_MUTEX_INITIALIZER;
static ws_bus_t s_bus;
static ws_queue_t s_queue;
WS_BUS_QUEUE_STORAGE(s_store, 8u, sizeof(payload_t));

static uint64_t now_us(void)
{
    return 0u;
}

static uint32_t lock(void)
{
    (void)pthread_mutex_lock(&s_mutex);
    return 0u;
}

static void unlock(uint32_t state)
{
    (void)state;
    (void)pthread_mutex_unlock(&s_mutex);
}

static const ws_bus_cfg_t k_cfg = {
    .max_subscribers = 1u,
    .now_us = now_us,
    .lock = lock,
    .unlock = unlock,
};

static void *producer(void *arg)
{
    (void)arg;
    const ws_msg_header_t hdr = { .type = "Seq", .source = "producer" };
    for (uint32_t i = 0u; i < MESSAGES;) {
        const payload_t p = { .seq = i, .inverse = ~i };
        /* REJECT policy: retry until accepted so no message may go missing. */
        const ws_bus_error_t err =
            ((i & 1u) != 0u) ? ws_bus_publish_from_isr(&s_bus, &hdr, &p, (uint16_t)sizeof(p))
                             : ws_bus_publish(&s_bus, &hdr, &p, (uint16_t)sizeof(p));
        if (WS_OK(err)) {
            i += 1u;
        }
    }
    return NULL;
}

int main(void)
{
    const ws_queue_cfg_t qcfg = {
        .depth = 8u,
        .payload_size = (uint16_t)sizeof(payload_t),
        .overflow = WS_OVERFLOW_REJECT,
        .storage = &s_store,
    };
    if (WS_FAILED(ws_bus_init(&s_bus, &k_cfg)) ||
        WS_FAILED(ws_bus_subscribe(&s_bus, &qcfg, &s_queue))) {
        return 1;
    }

    pthread_t thread;
    if (pthread_create(&thread, NULL, producer, NULL) != 0) {
        return 1;
    }

    uint32_t errors = 0u;
    for (uint32_t expected = 0u; expected < MESSAGES;) {
        ws_msg_header_t hdr;
        payload_t p;
        (void)ws_bus_dispatch(&s_bus);
        if (WS_OK(ws_bus_receive(&s_queue, &hdr, &p, (uint16_t)sizeof(p), NULL))) {
            errors += (p.seq != expected || p.inverse != ~p.seq) ? 1u : 0u;
            expected += 1u;
        }
    }
    (void)pthread_join(thread, NULL);

    printf("bus_thread_test: %u messages, %u errors: %s\n", MESSAGES, errors,
           errors == 0u ? "PASS" : "FAIL");
    return errors == 0u ? 0 : 1;
}
