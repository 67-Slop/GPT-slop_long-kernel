#pragma once
#include "web.h"

uint64_t script_open(const char *html, const char *url);
uint64_t script_close(void);
int script_markup(char *html, size_t capacity);
int script_request(const char *ref, size_t size, bool is_data, char *output);
