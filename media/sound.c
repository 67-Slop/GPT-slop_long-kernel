#include "media.h"
#include <string.h>

#define SIZE 64
#define SLOTS (SIZE / 2)
#define OK 0x8000
#define REG(offset) (*(volatile uint32_t *)(base + (offset)))
#define FENCE() __asm__ volatile("fence iorw, iorw" ::: "memory")
struct descriptor {
    uintptr_t address;
    uint32_t length;
    uint16_t flags, next;
};
struct queue {
    struct descriptor desc[SIZE];
    uint16_t flags;
    volatile uint16_t posted;
    uint16_t available[SIZE];
    uint16_t no_notify;
    volatile uint16_t used;
    struct { uint32_t id, len; } entries[SIZE];
};
struct packet {
    uint32_t stream;
    int16_t samples[2*PERIOD];
    volatile uint32_t status, latency;
};
static struct queue ctrl, tx;
static struct packet packets[SLOTS];
static uintptr_t base;
static uint16_t seen;
static uint32_t consumed;
static bool active;

static bool setup(struct queue *q, unsigned index) {
    memset(q,0,sizeof *q);
    q->flags = 1;
    REG(0x30) = index;
    if (REG(0x34) < SIZE || REG(0x44)) return false;
    REG(0x38) = SIZE;
    REG(0x80) = (uintptr_t)q; REG(0x84) = 0;
    REG(0x90) = (uintptr_t)&q->flags; REG(0x94) = 0;
    REG(0xa0) = (uintptr_t)&q->no_notify; REG(0xa4) = 0;
    FENCE();
    REG(0x44) = 1;
    return true;
}

static void submit(struct queue *q, unsigned index, unsigned slot,
                   const void *request, unsigned size, volatile uint32_t *status, size_t reply) {
    unsigned id = slot * 2;
    *status = 0;
    q->desc[id] = (struct descriptor){(uintptr_t)request,size,1,id+1};
    q->desc[id+1] = (struct descriptor){(uintptr_t)status,reply,2,0};
    uint16_t n = q->posted;
    q->available[n % SIZE] = id;
    FENCE();
    q->posted = n+1;
    FENCE();
    REG(0x50) = index;
}

static bool control(unsigned op) {
    static volatile uint32_t status;
    static struct {
        uint32_t opcode, stream, buffer, period, features;
        uint8_t channels, format, rate, padding;
    } params;
    params.opcode = op;
    params.buffer = SLOTS * PERIOD * 4;
    params.period = PERIOD * 4;
    params.channels = 2;
    params.format = 5; // S16_LE
    params.rate = 7; // 48 kHz
    submit(&ctrl,0,0,&params,op == 0x101 ? sizeof params : 8,&status,4);
    uint64_t start = millis();
    while (ctrl.used != ctrl.posted) if (millis()-start > 1000) return false;
    FENCE();
    return status == OK;
}

bool sound_open(void) {
    base = virtio_device(25);
    if (!virtio_begin(base) || !setup(&ctrl,0) || !setup(&tx,2)) return false;
    REG(0x70) = 15;
    seen = consumed = 0;
    if (!control(0x101) || !control(0x102) || !control(0x104)) {
        REG(0x70) = 0;
        return false;
    }
    active = true;
    return true;
}

void sound_close(void) {
    if (!active) return;
    if (control(0x105)) control(0x103);
    REG(0x70) = 0;
    active = false;
}

int sound_progress(void) {
    uint16_t completed = tx.used;
    FENCE();
    while (seen != completed) {
        unsigned id = tx.entries[seen % SIZE].id;
        if (id >= SIZE || packets[id/2].status != OK) return -1;
        seen++;
        consumed++;
    }
    return (int)consumed;
}

bool sound_push(const int16_t *samples) {
    if ((uint16_t)(tx.posted-seen) >= SLOTS) return false;
    unsigned slot = tx.posted % SLOTS;
    struct packet *p = &packets[slot];
    memcpy(p->samples,samples,sizeof p->samples);
    submit(&tx,2,slot,p,sizeof p->samples+4,&p->status,8);
    return true;
}
