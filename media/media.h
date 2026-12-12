#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdio.h>

uint64_t long_tx(uint64_t dev, uint64_t address, uint64_t length);
uint64_t long_rx(uint64_t dev, uint64_t address, uint64_t length);
uint64_t long_queue(uint64_t dev, uint64_t index, uint64_t queue);
uint64_t long_publish(uint64_t queue);
static inline uint64_t ticks(void) {
    uint64_t v;
    __asm__ volatile("rdtime %0" : "=r"(v));
    return v;
}
static inline uint64_t millis(void) { return ticks()/10000; }
void report(const char *format, ...) __attribute__((format(printf,1,2)));
bool cancelled(void);
void reset_cancel(void);
void wait_us(unsigned duration);
uintptr_t virtio_device(uint32_t id);
bool virtio_begin(uintptr_t base);
int get_random(unsigned char *output, size_t length);
int net_start(uint64_t dev, const uint8_t *mac);
typedef void (*progress_fn)(size_t received, size_t total);
int download(const char *url, uint8_t *dest, size_t limit, const char *referer, progress_fn progress);
void video_progress(size_t received, size_t total);
int fetch_video(const uint8_t *input, uint8_t **out);
#define PERIOD 1024
bool sound_open(void);
void sound_close(void);
int sound_progress(void);
bool sound_push(const int16_t *samples);
void keyboard_open(void);

// Desktop geometry and tablet hit testing use 640x360 logical units.
#define UI_SCALE 2
#define WIDTH (640 * UI_SCALE)
#define HEIGHT (360 * UI_SCALE)
#define TILE_SIZE 16
#define TILE_STRIDE (TILE_SIZE / 4)
#define GLYPH_SIZE (TILE_SIZE * UI_SCALE)
uint64_t terminal_put(uint64_t byte);
uint32_t *terminal_suspend(void);
void terminal_resume(void);

extern const struct {
    uint16_t index[65536];
    uint8_t tile[][TILE_SIZE * TILE_STRIDE];
} font;

// Match the integer pixel grid used by desk_sprite. Each source pixel is 2 bits.
static inline unsigned glyph_level(const uint8_t *tile, unsigned x, unsigned y) {
    x /= UI_SCALE;
    y /= UI_SCALE;
    return (tile[y * TILE_STRIDE + x / 4] >> (2 * (x % 4))) & 3;
}

void desktop_flush(const uint32_t *canvas);
void desktop_shell(uint32_t *canvas, unsigned left, unsigned top);
