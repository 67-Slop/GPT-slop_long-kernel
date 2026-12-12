#pragma once
#include "media.h"

#define URL_CAP 1024
#define PAGE_CAP (512 * 1024)

// Results shared with browser.long. HTTP errors retain their status code.
enum page_status {
    PAGE_OK = 1, PAGE_URL, PAGE_NETWORK, PAGE_TLS, PAGE_STOPPED,
    PAGE_FORMAT, PAGE_SIZE, PAGE_REDIRECT, PAGE_TIMEOUT
};
struct page_response {
    enum { DOCUMENT, STYLESHEET, IMAGE, SCRIPT, DATA } kind;
    bool plain, gzip, picture;
    unsigned error;
};
int page_request(const char *url, uint8_t *body, size_t limit, char *next, struct page_response *page);
void page_wait(bool active);

int web_inflate(uint8_t *bytes, size_t n, size_t limit);
int web_resource(const char *url, unsigned kind, uint8_t *data, unsigned limit);
uint64_t web_clear_images(void);
void web_css_reset(void);
void web_stylesheet(const char *begin, const char *end);
void web_select(const char *tag, const char *id, const char *classes, const char *style, const char *width);
void desk_bitmap(const uint8_t *rgba, unsigned width, unsigned height, unsigned x, unsigned y,
                 unsigned w, unsigned h, unsigned row);
uint64_t web_decode(const char *url, const uint8_t *bytes, int size);
