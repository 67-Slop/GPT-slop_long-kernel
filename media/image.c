#include "web.h"
#include <stdlib.h>
#include <string.h>

// Bound both the output cache and the decoder's transient allocations.
static size_t used;
static void *reserve(size_t n) {
    if (n > 32 * 1024 * 1024 - used) return NULL;
    size_t *p = malloc(n + 16);
    if (!p) return NULL;
    used += n;
    *p = n;
    return p + 2;
}
static void release(void *p) {
    if (!p) return;
    size_t *base = (size_t *)p - 2;
    used -= *base;
    free(base);
}
static void *resize(void *p, size_t n) {
    if (!p) return reserve(n);
    void *q = reserve(n);
    if (q) {
        size_t prev = ((size_t *)p)[-2];
        memcpy(q, p, prev < n ? prev : n);
        release(p);
    }
    return q;
}
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_MAX_DIMENSIONS 4096
#define STBI_MALLOC reserve
#define STBI_REALLOC resize
#define STBI_FREE release
#define STBI_ASSERT(x) ((void)0)
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define IMAGE_LIMIT (1024 * 1024)
static uint8_t scratch[IMAGE_LIMIT];

static uint32_t le32(const uint8_t *p) {
    return p[0] | p[1]<<8 | p[2]<<16 | (uint32_t)p[3]<<24;
}

// Some servers send a gzip member even for Accept-Encoding: identity.
int web_inflate(uint8_t *bytes, size_t n, size_t limit) {
    if (n < 18 || memcmp(bytes,"\x1f\x8b\x08",3) || (bytes[3]&224)) return -1;
    size_t end = n - 8, start = 10;
    if (bytes[3]&4) {
        if (start+2 > end) return -1;
        start += 2 + bytes[10] + 256u*bytes[11];
    }
    for (int bit=8; bit<=16; bit*=2) if (bytes[3]&bit) {
        while (start < end && bytes[start]) start++;
        start++;
    }
    if (bytes[3]&2) start+=2;
    if (start >= end) return -1;
    unsigned size = le32(bytes+end+4);
    if (size > limit || size > sizeof scratch) return -6;
    int count = stbi_zlib_decode_noheader_buffer((char *)scratch,size,(char *)bytes+start,end-start);
    if (count < 0 || (unsigned)count != size) return -1;
    uint32_t crc = ~0u;
    for (unsigned i=0; i<size; ++i) {
        crc ^= scratch[i];
        for (int b=0; b<8; b++) crc = (crc>>1) ^ (0xedb88320u & -(crc&1));
    }
    if (~crc != le32(bytes+end)) return -1;
    memcpy(bytes,scratch,size);
    return count;
}

static struct picture {
    char url[URL_CAP];
    uint8_t *pixels;
    int w, h;
} pictures[8];
static unsigned count, pixels;

uint64_t web_clear_images(void) {
    while (count) release(pictures[--count].pixels);
    pixels = 0;
    return 0;
}

uint64_t web_decode(const char *url, const uint8_t *bytes, int n) {
    unsigned i=0;
    while (i<count && strcmp(pictures[i].url,url)) i++;
    if (i >= sizeof pictures/sizeof *pictures) return 0;
    struct picture *pic = &pictures[i];
    if (i == count) {
        count++;
        strcpy(pic->url,url);
        pic->pixels = NULL;
        static uint8_t data[IMAGE_LIMIT];
        if (!bytes) {
            n = web_resource(url,IMAGE,data,sizeof data);
            bytes = data;
        }
        int channels;
        if (n <= 0 || !stbi_info_from_memory(bytes,n,&pic->w,&pic->h,&channels) ||
            pic->w <= 0 || pic->h <= 0 || (unsigned)pic->w*pic->h > 4*1024*1024 - pixels) return 0;
        pic->pixels = stbi_load_from_memory(bytes,n,&pic->w,&pic->h,&channels,4);
        if (pic->pixels) pixels += pic->w*pic->h;
    }
    if (!pic->pixels) return 0;
    return ((uint64_t)pic->w<<32) | (pic->h<<8) | (i+1);
}

uint64_t web_paint(uint64_t id, uint64_t x, uint64_t y, uint64_t w, uint64_t h, uint64_t row) {
    if (!id || id>count || !w || w>480 || !h || h>190 || row>=h) return 0;
    struct picture *p=&pictures[id-1];
    if (p->pixels) desk_bitmap(p->pixels,p->w,p->h,x,y,w,h,row);
    return 0;
}
