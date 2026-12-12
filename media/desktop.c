#include "web.h"

static _Alignas(64) uint32_t workspace[1024];
static uint32_t canvas[WIDTH * HEIGHT];

uint64_t desk_workspace(void) { return (uintptr_t)workspace; }
uint64_t desk_wait(void) { wait_us(4000); return 0; }

uint64_t desk_rect(uint64_t x, uint64_t y, uint64_t w, uint64_t h, uint64_t color) {
    if (x >= WIDTH / UI_SCALE || y >= HEIGHT / UI_SCALE) return 0;
    x *= UI_SCALE;
    y *= UI_SCALE;
    w *= UI_SCALE;
    h *= UI_SCALE;
    if (w > WIDTH - x) w = WIDTH - x;
    if (h > HEIGHT - y) h = HEIGHT - y;
    for (unsigned j = y; j < y + h; j++)
        for (unsigned i = x; i < x + w; i++) canvas[j * WIDTH + i] = color;
    return 0;
}

static uint32_t tint(uint32_t a, uint32_t b, unsigned t) {
    uint32_t rb = ((a & 0xff00ff) * (3 - t) + (b & 0xff00ff) * t);
    return (((rb >> 16) / 3) << 16) | ((rb & 0xffff) / 3) |
           (((((a >> 8) & 255) * (3-t) + ((b >> 8) & 255) * t) / 3) << 8);
}

// Draw the visible tail for editable fields. Byte limits are enforced by the caller.
uint64_t desk_text(uint64_t left, uint64_t top, uint64_t address, uint64_t len,
                   uint64_t color, uint64_t width, uint64_t lines, uint64_t caret) {
    bool bold = color & 0x1000000;
    color &= 0xffffff;
    const uint8_t *bytes = (const uint8_t *)address;
    if (len > 512 || width < 8 || left >= WIDTH / UI_SCALE || top >= HEIGHT / UI_SCALE || !lines) return 0;
    unsigned x = 0, y = 0, count = 0;
    struct { uint16_t code, x, y, w; } cells[512];
    for (unsigned i = 0; i < len;) {
        unsigned c = bytes[i++], n = c < 128 ? 0 : c < 224 ? 1 : c < 240 ? 2 : 3;
        if (n) c &= 127 >> (n + 1);
        while (n && i < len && (bytes[i] & 192) == 128) {
            c = (c << 6) | (bytes[i++] & 63);
            n--;
        }
        if (n || c > 65535) c = 0x25a1;
        unsigned w = c < 128 ? 8 : 16;
        if (x + w > width) { x = 0; y++; }
        cells[count++] = (typeof(cells[0])){c, x, y, w};
        x += w;
    }
    if (caret && x + 2 > width) { x = 0; y++; }
    unsigned skip = y >= lines ? y + 1 - lines : 0;
    for (unsigned i = 0; i < count; i++) {
        if (cells[i].y < skip) continue;
        unsigned px = (left + cells[i].x) * UI_SCALE;
        unsigned py = (top + 18 * (cells[i].y - skip)) * UI_SCALE;
        if (px + cells[i].w * UI_SCALE > WIDTH || py + GLYPH_SIZE > HEIGHT) continue;
        const uint8_t *tile = font.tile[font.index[cells[i].code]];
        for (unsigned j = 0; j < GLYPH_SIZE; j++) {
            uint32_t *row = canvas + (py+j) * WIDTH + px;
            unsigned previous = 0;
            for (unsigned k = 0; k < cells[i].w * UI_SCALE; k++) {
                unsigned a = (tile[j*GLYPH_STRIDE + k/4] >> (2 * (k%4))) & 3;
                unsigned opacity = bold && previous > a ? previous : a;
                if (opacity) row[k] = tint(row[k], color, opacity);
                previous = a;
            }
        }
    }
    if (caret) desk_rect(left+x, top+18*(y-skip), 2, 16, 0x86cdff);
    return 0;
}

uint64_t desk_number(uint64_t x, uint64_t y, uint64_t n, uint64_t digits, uint64_t color) {
    char buf[24];
    int length = snprintf(buf, sizeof buf, "%0*lu", (int)(digits % 21), (unsigned long)n);
    return desk_text(x, y, (uintptr_t)buf, length, color, 184, 1, 0);
}

uint64_t desk_shell(uint64_t left, uint64_t top) {
    desktop_shell(canvas, left * UI_SCALE, top * UI_SCALE);
    return 0;
}

static const char *const folder[] = {
    "................", ".#####..........", "#BBBBB#.........", "#Bbbbb#########.",
    "#bbbbbbbbbbbbb#.", "#b##############", "#B#BBBBBBBBBBBB#", "#b#Bbbbbbbbbbbb#",
    "#b#Bbbbbbbbbbbb#", "#b#Bbbbbbbbbbbb#", "#b#Bbbbbbbbbbbb#", "#b#Bbbbbbbbbbbb#",
    "#b#Bbbbbbbbbbbb#", ".##############.", "................", NULL
};
static const char *const terminal[] = {
    ".##############.", "#WWWWWWWWWWWWWW#", "#w############w#", "#w#LLLLLLLLLL#w#",
    "#w#LGLLLLLLLL#w#", "#w#LLGLLLLLLL#w#", "#w#LLLGLLLLLL#w#", "#w#LLGLLLLLLL#w#",
    "#w#LGLLLLLLLL#w#", "#w#LLLLGGGGLL#w#", "#w#LLLLLLLLLL#w#", "#w############w#",
    "#wwwwwwwwwwwwww#", ".##############.", NULL
};
static const char *const paper[] = {
    "..##########....", ".#WWWWWWWWwW#...", ".#WWWWWWWWwWW#..", ".#WWWWWWWW####..",
    ".#WWWWWWWWWWW#..", ".#WpppppppWWW#..", ".#WWWWWWWWW#Y#..", ".#WppppppW#Yy#..",
    ".#WWWWWWW#Yy#...", ".#WppppW#Yy#W#..", ".#WWWWW#Yy#WW#..", ".#WWWW#Wy#WWW#..",
    ".#WWWW###WWWW#..", ".#wwwwwwwwwww#..", "..###########...", NULL
};
static const char *const arrow[] = {
    "##...........", "#W#..........", "#WW#.........", "#WWW#........", "#WWWW#.......",
    "#WWWWW#......", "#WWWWWW#.....", "#WWWWWWW#....", "#WWWWWWWW#...", "#WWWWWWWWW#..",
    "#WWWWW######.", "#WW#WW#......", "#W#.#WW#.....", "##..#WW#.....", ".....#WW#....",
    ".....#WW#....", "......##.....", NULL
};
static const char *const leave[] = {
    "WWWWWWWW........", "WW....WW........", "WW........W.....",
    "WW........WW....", "WW.........WW...", "WW..........WW..",
    "WW...WWWWWWWWWW.", "WW...WWWWWWWWWW.", "WW..........WW..",
    "WW.........WW...", "WW........WW....", "WW........W.....",
    "WW....WW........", "WWWWWWWW........", NULL
};

static const char *const reload[] = {
    "................",".....WWWWW...WW.","...WWWWWWWWW.WW.","..WWW.....WWWWW.",
    ".WWW.......WWWW.",".WW......WWWWWW.",".WW.............",".WW.............",
    ".WW.............",".WW..........WW.",".WWW........WWW.","..WWW......WWW..",
    "...WWWWWWWWWW...",".....WWWWWW.....","................",NULL
};
static const char *const globe[] = {
    "......BBBB......","....BBbBBbBB....","...Bb.b..b.bB...","..Bb.b....b.bB..",
    ".Bb..b....b..bB.",".BBBBBBBBBBBBBB.","Bb..b......b..bB","Bb..b......b..bB",
    "Bb..b......b..bB","Bb..b......b..bB",".BBBBBBBBBBBBBB.",".Bb..b....b..bB.",
    "..Bb.b....b.bB..","...Bb.b..b.bB...","....BBbBBbBB....","......BBBB......",NULL
};

uint64_t desk_sprite(uint64_t id, uint64_t x, uint64_t y, uint64_t size) {
    static const char *const *const icons[] = {leave,folder,terminal,paper,arrow,reload,globe};
    if (id >= sizeof icons / sizeof *icons || !size || size > 6) return 0;
    for (unsigned j=0; icons[id][j]; j++) {
        const char *row=icons[id][j];
        for (unsigned i=0; row[i]; i++) {
            unsigned c;
            switch (row[i]) {
            case '#': c=0x090a12; break;
            case 'L': c=0x161424; break;
            case 'W': c=0xf6f1ff; break;
            case 'w': c=0xa5a6ba; break;
            case 'p': c=0x9070c3; break;
            case 'B': c=0xc1e9ff; break;
            case 'b': c=0x7ec8fa; break;
            case 'G': c=0x88e0c4; break;
            case 'Y': c=0xffc891; break;
            case 'y': c=0xe98a67; break;
            default: continue;
            }
            desk_rect(x+i*size,y+j*size,size,size,c);
        }
    }
    return 0;
}

uint64_t desk_flip(uint64_t x, uint64_t y) {
    desk_sprite(4,x,y,1);
    desktop_flush(canvas);
    return 0;
}

// Each call draws the intersection with one logical line of the page.
void desk_bitmap(const uint8_t *rgba, unsigned width, unsigned height, unsigned x, unsigned y,
                 unsigned w, unsigned h, unsigned row) {
    unsigned rows = h-row < 19 ? h-row : 19;
    if (x+w > WIDTH/UI_SCALE || y+rows > HEIGHT/UI_SCALE) return;
    for (unsigned j=0; j<rows*UI_SCALE; j++) {
        unsigned sy = (row*UI_SCALE+j)*height/(h*UI_SCALE);
        uint32_t *out = canvas + (y*UI_SCALE+j)*WIDTH + x*UI_SCALE;
        for (unsigned i=0; i<w*UI_SCALE; i++) {
            const uint8_t *p = rgba + 4*(sy*width + i*width/(w*UI_SCALE));
            unsigned a = p[3], b = 255-a, bg = out[i];
            out[i] = (((p[0]*a+((bg>>16)&255)*b)/255)<<16) |
                     (((p[1]*a+((bg>>8)&255)*b)/255)<<8) |
                     ((p[2]*a+(bg&255)*b)/255);
        }
    }
}
