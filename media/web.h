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
    bool plain;
    unsigned error;
};
int page_request(const char *url, uint8_t *body, char *next, struct page_response *page);
void page_wait(bool active);
