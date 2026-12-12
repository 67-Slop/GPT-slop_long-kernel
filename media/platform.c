#include "web.h"
#include <stdarg.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include <stdlib.h>

#define UART ((volatile uint8_t *)0x10000000UL)
static int uart_put(char ch, FILE *file) {
    (void)file;
    if (ch == '\n') uart_put('\r', file);
    while (!(UART[5] & 32)) {}
    UART[0] = ch;
    terminal_put((uint8_t)ch);
    return 0;
}

static FILE output = FDEV_SETUP_STREAM(uart_put, NULL, NULL, _FDEV_SETUP_WRITE);
FILE *const stdout = &output;
FILE *const stderr = &output;
FILE *const stdin = NULL;

static bool progress_line;

void video_progress(size_t received, size_t total) {
    static uint64_t last;
    uint64_t now = millis();
    if (!total || (received && received < total && now - last < 150)) return;
    last = now;
    progress_line = true;
    char bar[25];
    unsigned filled = received * 24 / total;
    memset(bar, '-', 24);
    memset(bar, '#', filled > 24 ? 24 : filled);
    bar[24] = 0;
    printf("\r[接收] [%s] %3u%%  %6u / %6u KiB  q 取消", bar,
           (unsigned)(received * 100 / total), (unsigned)(received / 1024),
           (unsigned)(total / 1024));
}

void report(const char *format, ...) {
    if (progress_line) {
        putchar('\n');
        progress_line = false;
    }
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    putchar('\n');
}

static bool stopped;
uint64_t keyboard_read(uint64_t take);
static uint64_t page_deadline;
void reset_cancel(void) { stopped = false; }
void page_wait(bool active) {
    stopped = false;
    page_deadline = active ? millis() + 30000 : 0;
}
bool cancelled(void) {
    uint64_t key;
    if (page_deadline && millis() >= page_deadline) stopped = true;
    while ((key = keyboard_read(1)))
        if ((page_deadline && key == 27) || key == 'q' || key == 'Q') stopped = true;
    if (UART[5] & 1) {
        uint8_t key = UART[0];
        if ((page_deadline && key == 27) || key == 'q' || key == 'Q' || key == 3) stopped = true;
    }
    return stopped;
}

_Noreturn void _exit(int status) {
    report("[播放] 内核运行库停驻 %d", status);
    for (;;) __asm__ volatile("wfi");
}

int64_t mbedtls_ms_time(void) { return millis(); }
int gettimeofday(struct timeval *tv, void *tz) {
    (void)tz;
    volatile uint32_t *clock = (volatile uint32_t *)0x101000UL;
    uint64_t ns = clock[0];
    ns |= (uint64_t)clock[1] << 32;
    tv->tv_sec = ns / 1000000000;
    tv->tv_usec = ns % 1000000000 / 1000;
    return 0;
}

#define REG(dev, off) (*(volatile uint32_t *)((dev) + (off)))
uintptr_t virtio_device(uint32_t id) {
    for (uintptr_t base = 0x10001000; base <= 0x10008000; base += 4096) {
        if (REG(base, 0) == 0x74726976 && REG(base, 4) == 2 && REG(base, 8) == id)
            return base;
    }
    return 0;
}

bool virtio_begin(uintptr_t base) {
    if (!base) return false;
    REG(base, 0x70) = 0;
    for (int i = 0; REG(base, 0x70); i++) if (i >= 1024) return false;
    REG(base, 0x70) = 1;
    REG(base, 0x70) = 3;
    REG(base, 0x14) = 1;
    if (!(REG(base, 0x10) & 1)) return false;
    REG(base, 0x24) = 0;
    REG(base, 0x20) = 0;
    REG(base, 0x24) = 1;
    REG(base, 0x20) = 1;
    REG(base, 0x70) = 11;
    return REG(base, 0x70) == 11;
}

int get_random(unsigned char *out, size_t length) {
    static _Alignas(4096) uint8_t queue[4096];
    static uintptr_t rng;
    if (!rng) {
        uintptr_t base = virtio_device(4);
        if (!virtio_begin(base) || !long_queue(base, 0, (uintptr_t)queue)) return -1;
        REG(base, 0x70) = 15;
        rng = base;
    }
    while (length) {
        size_t count = length > 256 ? 256 : length;
        *(uint32_t *)(queue + 8) = count;
        uint16_t next = long_publish((uintptr_t)queue);
        __asm__ volatile("fence iorw, iorw" ::: "memory");
        REG(rng, 0x50) = 0;
        uint64_t start = millis();
        while (*(volatile uint16_t *)(queue + 66) != next) {
            if (millis() - start > 2000) { rng = 0; return -1; }
        }
        __asm__ volatile("fence iorw, iorw" ::: "memory");
        size_t n = *(uint32_t *)(queue + 72 + 8 * ((next - 1) & 1));
        if (!n || n > count) return -1;
        memcpy(out, queue + 128, n);
        out += n;
        length -= n;
    }
    return 0;
}

// The distributed RV64GC Rust compiler-rt includes soft-float byte-swap objects.
uint32_t __bswapsi2(uint32_t x) {
    return (x >> 24) | ((x >> 8) & 0xff00) | ((x << 8) & 0xff0000) | (x << 24);
}

// No filesystem is mounted. Libavformat reads MP4 through custom AVIO only.
#include <errno.h>
#include <unistd.h>
#include <sys/times.h>
#include <fcntl.h>
int open(const char *path, int flags, ...) {
    (void)path; (void)flags;
    errno = ENOENT;
    return -1;
}
int close(int fd) { (void)fd; errno = EBADF; return -1; }
ssize_t read(int fd, void *buf, size_t n) {
    (void)fd; (void)buf; (void)n;
    errno = EBADF;
    return -1;
}
ssize_t write(int fd, const void *buf, size_t n) {
    if (fd != 1 && fd != 2) { errno = EBADF; return -1; }
    for (size_t i=0;i<n;i++) uart_put(((const char *)buf)[i], &output);
    return n;
}
off_t lseek(int fd, off_t pos, int whence) {
    (void)fd; (void)pos; (void)whence;
    errno = ESPIPE;
    return -1;
}
clock_t times(struct tms *out) {
    clock_t now = millis() * CLOCKS_PER_SEC / 1000;
    if (out) *out = (struct tms){ .tms_utime=now };
    return now;
}

// Picolibc's optional hook must resolve within the RV64 medany address range.
char *_user_strerror(int n, int internal, int *err) {
    (void)n; (void)internal;
    if (err) *err = EINVAL;
    return NULL;
}

// The GTK graphics tab routes key events through a virtio input device.
// Keep enough buffers posted for a complete EV_KEY + SYN_REPORT batch.
#define KEYS 32
struct input_queue {
    struct { uintptr_t addr; uint32_t len; uint16_t flags, next; } desc[KEYS];
    uint16_t flags;
    volatile uint16_t avail;
    uint16_t ids[KEYS];
    uint16_t unused;
    volatile uint16_t used;
    struct { uint32_t id, len; } replies[KEYS];
    volatile struct { uint16_t type, code; int32_t value; } events[KEYS];
    uint16_t consumed;
    uintptr_t base;
};
static struct input_queue keys, tablet;

static void input_open(struct input_queue *q, uintptr_t base) {
    if (!virtio_begin(base)) return;
    REG(base,0x30) = 0;
    if (REG(base,0x34) < KEYS) return;
    REG(base,0x38) = KEYS;
    REG(base,0x80) = (uintptr_t)q->desc;
    REG(base,0x84) = 0;
    REG(base,0x90) = (uintptr_t)&q->flags;
    REG(base,0x94) = 0;
    REG(base,0xa0) = (uintptr_t)&q->unused;
    REG(base,0xa4) = 0;
    q->flags = 1;
    for (int i=0; i<KEYS; i++) {
        q->desc[i].addr = (uintptr_t)&q->events[i];
        q->desc[i].len = sizeof q->events[i];
        q->desc[i].flags = 2;
        q->ids[i] = i;
    }
    q->avail = KEYS;
    __asm__ volatile("fence iorw, iorw" ::: "memory");
    REG(base,0x44) = 1;
    REG(base,0x70) = 15;
    REG(base,0x50) = 0;
    q->base = base;
}

void keyboard_open(void) {
    for (uintptr_t base = 0x10001000; base <= 0x10008000; base += 4096) {
        if (REG(base, 0) != 0x74726976 || REG(base, 4) != 2 || REG(base, 8) != 18) continue;
        // VIRTIO_INPUT_CFG_EV_BITS, EV_ABS. Device order depends on the virt bus.
        volatile uint8_t *config = (volatile uint8_t *)(base + 0x100);
        config[1] = 3;
        config[0] = 0x11;
        struct input_queue *q = config[2] && (config[8] & 3) == 3 ? &tablet : &keys;
        if (!q->base) input_open(q, base);
    }
}

// Bit 63 distinguishes SYN_REPORT (all zero) from an empty queue.
static uint64_t next_event(struct input_queue *q) {
    if (!q->base || q->consumed == q->used) return 0;
    __asm__ volatile("fence iorw, iorw" ::: "memory");
    unsigned i = q->consumed++ % KEYS;
    uint32_t id = q->replies[i].id;
    if (id >= KEYS) { q->base = 0; return 0; }
    uint64_t event = (1ULL << 63) | ((uint64_t)q->events[id].type << 48)
                   | ((uint64_t)q->events[id].code << 32) | (uint32_t)q->events[id].value;
    q->ids[i] = id;
    __asm__ volatile("fence iorw, iorw" ::: "memory");
    q->avail = q->consumed + KEYS;
    __asm__ volatile("fence iorw, iorw" ::: "memory");
    REG(q->base, 0x50) = 0;
    return event;
}

uint64_t tablet_event(void) { return next_event(&tablet); }
uint64_t tablet_ready(void) { return tablet.base != 0; }

// Linux EV_KEY codes from virtio-input, US layout.
static uint8_t translate(unsigned code, int value) {
    static const char plain[] = "\0\0" "1234567890-=\b\0qwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
    static const char upper[] = "\0\0" "!@#$%^&*()_+\b\0QWERTYUIOP{}\r\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
    _Static_assert(sizeof plain == sizeof upper, "key maps must have equal length");
    static bool left, right, caps;
    if (code == 42) left = value != 0;
    if (code == 54) right = value != 0;
    if (code == 58 && value == 1) caps = !caps;
    if (!value) return 0;
    if (code == 1) return 27;
    if (code == 15) return 9;
    if (code == 96) return '\r';
    if (code >= sizeof plain) return 0;
    bool shift = left || right;
    if (caps && plain[code] >= 'a' && plain[code] <= 'z') shift = !shift;
    return shift ? upper[code] : plain[code];
}

uint64_t keyboard_read(uint64_t take) {
    static uint8_t pending;
    uint64_t event;
    while (!pending && (event = next_event(&keys))) {
        if (((event >> 48) & 0x7fff) == 1)
            pending = translate((event >> 32) & 0xffff, (int32_t)event);
    }
    uint8_t ch = pending;
    if (take) pending = 0;
    return ch;
}

// OpenSBI SRST, function 0. Successful requests do not return.
uint64_t system_reset(uint64_t type) {
    register uintptr_t a0 __asm__("a0") = type;
    register uintptr_t a1 __asm__("a1") = 0;
    register uintptr_t a6 __asm__("a6") = 0;
    register uintptr_t a7 __asm__("a7") = 0x53525354;
    __asm__ volatile("ecall" : "+r"(a0), "+r"(a1) : "r"(a6), "r"(a7) : "memory");
    return a0;
}

// On the single-hart virt machine OpenSBI delivers STIP. Keep global interrupts
// masked so WFI wakes at the deadline without requiring a trap vector.
static bool set_timer(uint64_t deadline) {
    register uintptr_t a0 __asm__("a0") = deadline;
    register uintptr_t a1 __asm__("a1");
    register uintptr_t a6 __asm__("a6") = 0;
    register uintptr_t a7 __asm__("a7") = 0x54494d45;
    __asm__ volatile("ecall" : "+r"(a0), "=r"(a1) : "r"(a6), "r"(a7) : "memory");
    return a0 == 0;
}

void wait_us(unsigned duration) {
    uint64_t deadline = ticks() + 10ULL * duration;
    uintptr_t status, enabled;
    __asm__ volatile("csrr %0, sstatus" : "=r"(status));
    if ((status & 2) || !set_timer(deadline)) return;
    __asm__ volatile("csrrs %0, sie, %1" : "=r"(enabled) : "r"((uintptr_t)1 << 5) : "memory");
    __asm__ volatile("wfi; csrw sie, %0" :: "r"(enabled) : "memory");
    set_timer(UINT64_MAX);
}
