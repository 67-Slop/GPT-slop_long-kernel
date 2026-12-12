#include "media.h"
#include <string.h>

#define CELL (8 * UI_SCALE)
#define LINE (18 * UI_SCALE)
#define MARGIN_X (8 * UI_SCALE)
#define MARGIN_Y (9 * UI_SCALE)
#define COLUMNS_PX (desktop ? 480 * UI_SCALE : WIDTH - 2 * MARGIN_X)
#define ROWS_PX (HEIGHT - 2 * MARGIN_Y)
#define BG 0x101419
static _Alignas(4096) struct {
    uint8_t dma[4096];
    uint32_t pixels[WIDTH * HEIGHT];
} screen;
static uint32_t history[WIDTH * HEIGHT];
static uint32_t *pixels;
static unsigned x, y, first_shell_row;
static bool desktop, changed;
static const uint32_t text[] = {BG, 0x56616c, 0x9faab4, 0xe3e9ef};
static const uint32_t label[] = {BG, 0x315a58, 0x549e91, 0x80e4c8};
static const uint32_t *ink = text;


uint64_t video_layout(void) { return (uintptr_t)&screen; }

static void clear(uint32_t *at, unsigned count) {
    while (count--) *at++ = BG;
}

uint64_t terminal_open(void) {
    pixels = screen.pixels;
    clear(pixels, WIDTH * HEIGHT);
    keyboard_open();
    return 1;
}

// Keep accepting diagnostic output even while the decoder owns the display.
uint32_t *terminal_suspend(void) {
    memcpy(history, screen.pixels, sizeof history);
    pixels = history;
    memset(screen.pixels, 0, sizeof screen.pixels);
    return screen.pixels;
}

void terminal_resume(void) {
    if (pixels != history) return;
    memcpy(screen.pixels, history, sizeof history);
    pixels = screen.pixels;
}

static void newline(void) {
    x = 0;
    y += LINE;
    ink = text;
    if (y < ROWS_PX) return;
    y -= LINE;
    if (first_shell_row >= LINE) first_shell_row -= LINE;
    uint32_t *top = pixels + WIDTH * MARGIN_Y;
    memmove(top, top + WIDTH * LINE, WIDTH * y * sizeof *top);
    clear(top + WIDTH * y, WIDTH * LINE);
}

static void glyph(unsigned code) {
    // Match the erase widths used by command.long.
    bool wide = (code >= 0x2e80 && code <= 0xa4cf) || (code >= 0xac00 && code <= 0xd7a3)
             || (code >= 0xf900 && code <= 0xfaff) || (code >= 0xff01 && code <= 0xff60)
             || (code >= 0x1f300 && code <= 0x1faff) || (code >= 0x20000 && code <= 0x3fffd);
    unsigned width = wide ? 2 * CELL : CELL;
    if (x + width > COLUMNS_PX) newline();
    if (x == 0) ink = code == '[' || code == 'n' ? label : text;
    const uint8_t *tile = font.tile[code < 65536 ? font.index[code] : 0];
    uint32_t *row = pixels + (MARGIN_Y + y + UI_SCALE) * WIDTH + MARGIN_X + x;
    for (unsigned j = 0; j < GLYPH_SIZE; j++, row += WIDTH) {
        for (unsigned i = 0; i < width; i++)
            row[i] = ink[glyph_level(tile, i, j)];
    }
    x += width;
    if (code == ']' || code == '>') ink = text;
}

// Keep the cursor below the glyph so CR and BS never damage it.
static void cursor(uint32_t color) {
    if (x >= COLUMNS_PX) return;
    uint32_t *line = pixels + (MARGIN_Y + y + LINE - UI_SCALE) * WIDTH + MARGIN_X + x;
    for (unsigned j = 0; j < UI_SCALE; j++, line += WIDTH)
        for (unsigned i = 0; i < CELL; i++) line[i] = color;
}

uint64_t terminal_put(uint64_t byte) {
    static unsigned code, remaining;
    if (!pixels) return 0;
    changed = true;
    if (remaining && (byte & 0xc0) == 0x80) {
        code = (code << 6) | (byte & 63);
        if (--remaining) return 0;
    } else {
        remaining = 0;
        if (byte >= 0xc2 && byte < 0xf5) {
            remaining = byte < 0xe0 ? 1 : byte < 0xf0 ? 2 : 3;
            code = byte & (63 >> remaining);
            return 0;
        }
        code = byte < 128 ? byte : 0xfffd;
    }
    cursor(BG);
    if (code == '\r') x = 0;
    else if (code == '\n') newline();
    else if (code == '\b') {
        if (!x && y) { y -= LINE; x = COLUMNS_PX; }
        if (x) x -= CELL;
    } else if (code >= 32) glyph(code);
    cursor(label[3]);
    return 1;
}

// The shell keeps writing to history while the desktop owns ramfb.
uint64_t desktop_display(uint64_t enable) {
    if (enable && !desktop) {
        // Start a fresh viewport on entry, retain it across video and guest sessions.
        if (enable == 1) first_shell_row = y;
        terminal_suspend();
    }
    if (!enable && desktop) terminal_resume();
    desktop = enable;
    return desktop;
}

uint64_t desktop_changed(void) {
    bool dirty = changed;
    changed = false;
    return dirty;
}

void desktop_flush(const uint32_t *canvas) {
    if (desktop) memcpy(screen.pixels, canvas, sizeof screen.pixels);
}

void desktop_shell(uint32_t *canvas, unsigned left, unsigned top) {
    if (left + 480 * UI_SCALE > WIDTH || top + 11 * LINE > HEIGHT) return;
    unsigned first = y > 10 * LINE ? y - 10 * LINE : 0;
    if (first < first_shell_row) first = first_shell_row;
    for (unsigned i = 0; i < 11 * LINE && first + i < y + LINE; i++)
        memcpy(canvas + (top + i) * WIDTH + left,
               history + (MARGIN_Y + first + i) * WIDTH + MARGIN_X, 480 * UI_SCALE * sizeof *canvas);
}
