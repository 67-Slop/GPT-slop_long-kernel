#include "web.h"
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include "lwip/init.h"
#include "lwip/dns.h"
#include "lwip/etharp.h"
#include "lwip/tcp.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/ssl.h"
#include "mbedtls/error.h"

extern const unsigned char roots[];
static uint64_t nic;
static struct netif eth;
static mbedtls_ctr_drbg_context random_state;
static mbedtls_x509_crt ca;
static mbedtls_ssl_config config;
static bool ready;

u32_t sys_now(void) { return (u32_t)millis(); }

static err_t transmit(struct netif *net, struct pbuf *p) {
    (void)net;
    uint8_t frame[1514];
    if (p->tot_len > sizeof frame) return ERR_IF;
    pbuf_copy_partial(p, frame, p->tot_len, 0);
    uint64_t start = millis();
    do {
        if (long_tx(nic, (uintptr_t)frame, p->tot_len)) return ERR_OK;
    } while (millis() - start < 100);
    return ERR_IF;
}

static err_t setup(struct netif *net) {
    net->name[0] = 'e'; net->name[1] = 'n';
    net->mtu = 1500;
    net->hwaddr_len = 6;
    memcpy(net->hwaddr, net->state, 6);
    net->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
    net->output = etharp_output;
    net->linkoutput = transmit;
    return ERR_OK;
}

static int entropy(void *unused, unsigned char *bytes, size_t size) {
    (void)unused;
    return get_random(bytes, size);
}

int net_start(uint64_t dev, const uint8_t *mac) {
    if (ready) return 0;
    if (!dev) return -1;
    if (!nic) {
        uint32_t seed;
        if (get_random((unsigned char *)&seed, sizeof seed)) return -2;
        srand(seed);
        lwip_init();
        ip4_addr_t ip, mask, gateway, dns;
        IP4_ADDR(&ip,10,0,2,15);
        IP4_ADDR(&mask,255,255,255,0);
        IP4_ADDR(&gateway,10,0,2,2);
        IP4_ADDR(&dns,10,0,2,3);
        if (!netif_add(&eth,&ip,&mask,&gateway,(void *)mac,setup,ethernet_input)) return -3;
        nic = dev;
        netif_set_default(&eth);
        netif_set_up(&eth);
        netif_set_link_up(&eth);
        dns_setserver(0, &dns);
    }

    mbedtls_ctr_drbg_init(&random_state);
    mbedtls_x509_crt_init(&ca);
    mbedtls_ssl_config_init(&config);
    int rc = mbedtls_ctr_drbg_seed(&random_state, entropy, NULL, NULL, 0);
    if (!rc) {
        rc = mbedtls_x509_crt_parse(&ca, roots, strlen((const char *)roots) + 1);
        if (rc >= 0 && ca.raw.p) rc = 0;
    }
    if (!rc) rc = mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_CLIENT,
        MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (rc) {
        mbedtls_ctr_drbg_free(&random_state);
        mbedtls_x509_crt_free(&ca);
        mbedtls_ssl_config_free(&config);
        return rc;
    }
    mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&config, &ca, NULL);
    mbedtls_ssl_conf_rng(&config, mbedtls_ctr_drbg_random, &random_state);
    mbedtls_ssl_conf_max_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_2);
    ready = true;
    return 0;
}

static void pump(void) {
    uint8_t bytes[1514];
    for (int n = 0; n < 16; ++n) {
        unsigned len = long_rx(nic, (uintptr_t)bytes, sizeof bytes);
        if (!len) break;
        struct pbuf *p = pbuf_alloc(PBUF_RAW, len, PBUF_RAM);
        if (!p) break;
        pbuf_take(p, bytes, len);
        if (eth.input(p, &eth) != ERR_OK) pbuf_free(p);
    }
    sys_check_timeouts();
}

static ip_addr_t answer;
static uintptr_t query;
static int resolved;
static void found(const char *name, const ip_addr_t *addr, void *id) {
    (void)name;
    if ((uintptr_t)id != query) return;
    if (addr) answer = *addr;
    resolved = addr ? 1 : -1;
}

static uint8_t ring[TCP_WND];
struct stream {
    struct tcp_pcb *pcb;
    size_t available;
    bool open, eof;
    unsigned offset;
    uint64_t active;
};

static void failed(void *ctx, err_t err) {
    (void)err;
    struct stream *s = ctx;
    s->pcb = NULL;
    s->eof = true;
}
static err_t connected(void *ctx, struct tcp_pcb *pcb, err_t err) {
    (void)pcb;
    ((struct stream *)ctx)->open = err == ERR_OK;
    return err;
}
static err_t receive(void *ctx, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
    (void)pcb; (void)err;
    struct stream *s = ctx;
    if (!p) { s->eof = true; return ERR_OK; }
    if (p->tot_len > sizeof ring - s->available) return ERR_MEM;
    size_t tail = (s->offset + s->available) % sizeof ring;
    size_t first = sizeof ring - tail;
    if (first > p->tot_len) first = p->tot_len;
    pbuf_copy_partial(p, ring + tail, first, 0);
    if (first < p->tot_len) pbuf_copy_partial(p, ring, p->tot_len - first, first);
    s->available += p->tot_len;
    pbuf_free(p);
    return ERR_OK;
}

static int send_bytes(void *ctx, const unsigned char *buf, size_t len) {
    struct stream *s = ctx;
    while (s->pcb && !cancelled() && millis() - s->active < 15000) {
        size_t n = tcp_sndbuf(s->pcb);
        if (n > len) n = len;
        if (n && tcp_write(s->pcb, buf, n, TCP_WRITE_FLAG_COPY) == ERR_OK) {
            tcp_output(s->pcb);
            s->active = millis();
            return n;
        }
        pump();
    }
    return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static int read_bytes(void *ctx, unsigned char *buf, size_t len) {
    struct stream *s = ctx;
    while (!s->available) {
        if (s->eof) return 0;
        if (cancelled() || millis() - s->active > 15000) return MBEDTLS_ERR_SSL_TIMEOUT;
        pump();
    }
    size_t n = sizeof ring - s->offset;
    if (n > s->available) n = s->available;
    if (n > len) n = len;
    memcpy(buf, ring + s->offset, n);
    s->offset = (s->offset + n) % sizeof ring;
    s->available -= n;
    if (s->pcb) tcp_recved(s->pcb, n);
    s->active = millis();
    return n;
}

static int dial(struct stream *s, const char *host, uint16_t port) {
    uint64_t start = millis();
    resolved = 0;
    query++;
    err_t err = dns_gethostbyname(host, &answer, found, (void *)query);
    if (err == ERR_INPROGRESS) {
        while (!resolved && !cancelled() && millis() - start < 8000) pump();
        if (resolved != 1) return -1;
    } else if (err != ERR_OK) return -1;
    s->pcb = tcp_new();
    if (!s->pcb) return -2;
    tcp_arg(s->pcb, s);
    tcp_err(s->pcb, failed);
    tcp_recv(s->pcb, receive);
    if (tcp_connect(s->pcb, &answer, port, connected) != ERR_OK) return -3;
    s->active = millis();
    while (s->pcb && !s->open && !cancelled() && millis() - s->active < 12000) pump();
    return s->open ? 0 : -4;
}

static void disconnect(struct stream *s) {
    if (s->pcb) {
        tcp_arg(s->pcb, NULL);
        tcp_err(s->pcb, NULL);
        tcp_recv(s->pcb, NULL);
        if (!s->open || tcp_close(s->pcb) != ERR_OK) tcp_abort(s->pcb);
    }
}

struct reader {
    struct stream *stream;
    mbedtls_ssl_context *tls;
    uint8_t buf[16384];
    size_t pos, count;
};

static int refill(struct reader *r) {
    if (cancelled()) return -1;
    int n = r->tls ? mbedtls_ssl_read(r->tls, r->buf, sizeof r->buf)
                   : read_bytes(r->stream, r->buf, sizeof r->buf);
    if (n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
    if (n > 0) { r->pos = 0; r->count = n; }
    return n;
}

static int line(struct reader *r, char *buf, size_t limit) {
    size_t len = 0;
    while (len + 1 < limit) {
        if (r->pos == r->count && refill(r) <= 0) return -1;
        int c = r->buf[r->pos++];
        if (c == '\n') { buf[len] = 0; return len; }
        if (c != '\r') buf[len++] = c;
    }
    return -1;
}

static int response(struct reader *r, uint8_t *dest, size_t limit, char *next, progress_fn progress, struct page_response *page) {
    char header[8192];
    if (line(r, header, sizeof header) < 12 || strncmp(header, "HTTP/1.", 7)) return -1;
    int status = atoi(header + 9);
    bool redirect = status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
    if (!redirect && status != 200) {
        if (page) page->error = status >= 100 && status <= 599 ? status : PAGE_NETWORK;
        else report("[HTTP] %d", status);
        return -2;
    }
    bool chunked = false, nosniff = false, javascript = false;
    size_t left = SIZE_MAX;
    for (;;) {
        int n = line(r, header, sizeof header);
        if (n < 0) return -3;
        if (!n) break;
        char *value = strchr(header, ':');
        if (!value) continue;
        *value++ = 0;
        value += strspn(value, " \t");
        if (redirect && !strcasecmp(header, "Location") && strlen(value) < 4096)
            strcpy(next, value);
        if (!strcasecmp(header, "Content-Length")) left = strtoul(value,NULL,10);
        if (!strcasecmp(header, "Transfer-Encoding") && !strcasecmp(value,"chunked")) chunked = true;
        if (!redirect && !strcasecmp(header, "Content-Encoding") && strcasecmp(value, "identity")) {
            if (page && !strcasecmp(value,"gzip")) page->gzip = true;
            else {
                if (page) page->error = PAGE_FORMAT;
                return -4;
            }
        }
        if (!strcasecmp(header,"X-Content-Type-Options") && !strcasecmp(value,"nosniff")) nosniff=true;
        if (page && !redirect && !strcasecmp(header, "Content-Type")) {
            value[strcspn(value, "; \t")] = 0;
            page->plain = !strcasecmp(value, "text/plain");
            page->picture = !strcasecmp(value,"image/png") || !strcasecmp(value,"image/jpeg");
            javascript = !strcasecmp(value,"text/javascript") || !strcasecmp(value,"application/javascript") ||
                         !strcasecmp(value,"application/x-javascript") || !strcasecmp(value,"text/ecmascript");
            bool allowed = page->kind == SCRIPT ? (javascript || page->plain) :
                           page->kind == DATA ? (page->plain || !strcasecmp(value,"application/json") ||
                            !strcasecmp(value,"text/html")) :
                           page->kind == IMAGE ? page->picture :
                           page->kind == STYLESHEET ? !strcasecmp(value,"text/css") :
                           page->picture || page->plain || !strcasecmp(value,"text/html") || !strcasecmp(value,"application/xhtml+xml");
            if (!allowed) {
                page->error = PAGE_FORMAT;
                return -4;
            }
        }
    }
    if (redirect) return *next ? -10 : -2;
    if (page && page->kind==SCRIPT && !javascript && (nosniff || !page->plain)) return -4;
    size_t total = 0;
    do {
        if (chunked) {
            if (line(r,header,sizeof header) <= 0) return -5;
            char *end;
            left = strtoul(header,&end,16);
            if (end == header) return -5;
            if (!left) break;
        }
        bool until_eof = left == SIZE_MAX && !chunked;
        if (!until_eof && left > limit - total) return -6;
        while (left) {
            if (cancelled()) return -7;
            if (r->pos == r->count) {
                int n = refill(r);
                if (n == 0 && until_eof) return total;
                if (n <= 0) return -8;
            }
            size_t n = r->count - r->pos;
            if (n > left) n = left;
            if (n > limit-total) return -6;
            memcpy(dest + total, r->buf+r->pos, n);
            r->pos += n;
            total += n;
            if (progress) progress(total,limit);
            left -= n;
        }
        if (chunked && line(r,header,sizeof header) != 0) return -9;
    } while (chunked);
    return total;
}

static int request_url(const char *url, uint8_t *dest, size_t limit, const char *referer, char *next, progress_fn progress, struct page_response *page) {
    bool secure = !strncmp(url, "https://", 8);
    if (!secure && (!page || strncmp(url, "http://", 7))) return -1;
    const char *authority = url + (secure ? 8 : 7);
    const char *path = strchr(authority, '/');
    char host[256], request[8192];
    if (!path || path == authority || (size_t)(path-authority) >= sizeof host || strpbrk(url,"\r\n ")) return -1;
    memcpy(host, authority, path-authority);
    host[path-authority] = 0;
    unsigned port = secure ? 443 : 80;
    char *suffix = strchr(host, ':');
    if (page && suffix) {
        *suffix++ = 0;
        if (strlen(suffix) > 5 || suffix[strspn(suffix, "0123456789")]) return -1;
        port = strtoul(suffix, NULL, 10);
        if (!port || port > 65535) return -1;
    }
    if (!host[0] || host[strspn(host,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.-")])
        return -1;
    int len = snprintf(request,sizeof request,
        "GET %s HTTP/1.1\r\nHost: %.*s\r\nUser-Agent: Mozilla/5.0\r\n%s%s%s"
        "Accept: %s\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
        path, (int)(path-authority), authority, referer ? "Referer: " : "", referer ? referer : "",
        referer ? "\r\n" : "", !page || page->kind == SCRIPT || page->kind == DATA ? "*/*" : page->kind == IMAGE ? "image/png, image/jpeg" :
        page->kind == STYLESHEET ? "text/css" : "text/html, text/plain, application/xhtml+xml, image/png, image/jpeg");
    if (len <= 0 || (size_t)len >= sizeof request) return -1;

    struct stream s = {0};
    mbedtls_ssl_context tls;
    mbedtls_ssl_init(&tls);
    int rc = dial(&s, host, port);
    if (rc) {
        if (!page && !cancelled()) report("[TCP] %s %d",host,rc);
        goto end;
    }
    if (secure) {
        rc = mbedtls_ssl_setup(&tls,&config);
        if (!rc) rc = mbedtls_ssl_set_hostname(&tls,host);
        mbedtls_ssl_set_bio(&tls,&s,send_bytes,read_bytes,NULL);
        if (!rc) rc = mbedtls_ssl_handshake(&tls);
        if (rc) {
            if (page) { page->error = PAGE_TLS; goto end; }
            if (cancelled()) goto end;
            char reason[160];
            mbedtls_strerror(rc,reason,sizeof reason);
            report("[TLS] %s %d %s",host,rc,reason);
            goto end;
        }
    }
    for (int sent = 0; sent < len; sent += rc) {
        rc = secure ? mbedtls_ssl_write(&tls,(unsigned char *)request + sent,len-sent)
                    : send_bytes(&s, (unsigned char *)request + sent, len-sent);
        if (rc <= 0) goto end;
    }
    struct reader r = {.stream=&s, .tls=secure ? &tls : NULL};
    rc = response(&r,dest,limit,next,progress,page);
    if (page && rc == -6) page->error = PAGE_SIZE;
    if (!page && rc < 0 && rc != -10 && !cancelled()) report("[HTTP] %s 读取失败 %d",host,rc);
end:
    mbedtls_ssl_free(&tls);
    disconnect(&s);
    return rc;
}

int download(const char *url, uint8_t *dest, size_t limit, const char *referer, progress_fn progress) {
    char next[4096], current[4096];
    if (strlen(url) >= sizeof current) return -1;
    strcpy(current,url);
    for (int hop=0; hop<5; hop++) {
        next[0] = 0;
        int rc = request_url(current,dest,limit,referer,next,progress,NULL);
        if (rc != -10) return rc;
        strcpy(current,next);
    }
    return -10;
}

int page_request(const char *url, uint8_t *body, size_t limit, char *next, struct page_response *page) {
    int n = request_url(url, body, limit, NULL, next, NULL, page);
    if (n > 0 && page->gzip) {
        n = web_inflate(body, n, limit);
        if (n < 0) page->error = n == -6 ? PAGE_SIZE : PAGE_FORMAT;
    }
    return n;
}
