#include "web.h"
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <ctype.h>

// Layout, navigation and history belong to browser.long. The transport and
// tokenizer share a single document, never a live pointer to the NIC buffers.
static _Alignas(64) uint8_t workspace[32768 + 1024 * 2048];
static char body[PAGE_CAP + 1], current[URL_CAP];
static char *cursor, *document_end;
static bool plain;
static uint64_t title;
uint64_t web_title(void) { return title; }
uint64_t web_workspace(void) { return (uintptr_t)workspace; }
uint64_t web_document(void) { return (uintptr_t)body; }

// Accept ASCII HTTP(S) URLs, including relative references from links and redirects.
static bool resolve(char *dst, const char *base, const char *ref, size_t length) {
    while (length && *ref == ' ') { ref++; length--; }
    while (length && ref[length-1] == ' ') length--;
    if (!length || length >= URL_CAP) return false;
    char part[URL_CAP], joined[2 * URL_CAP];
    for (size_t i = 0; i < length; i++) {
        unsigned char c = ref[i];
        if (c < 33 || c >= 127 || c == '\\') return false;
        part[i] = c;
    }
    part[length] = 0;
    part[strcspn(part,"#")] = 0;
    if (!*part) return false;
    size_t scheme = !strncasecmp(part,"https://",8) ? 8 : !strncasecmp(part,"http://",7) ? 7 : 0;
    if (scheme) {
        snprintf(joined,sizeof joined,"%s%s",scheme == 8 ? "https://" : "http://", part+scheme);
    } else if (!base) {
        snprintf(joined,sizeof joined,"https://%s",part);
    } else {
        if (part[strcspn(part,"/:?")] == ':') return false;
        const char *host = base + (!strncmp(base,"https:",6) ? 8 : 7);
        const char *end = strchr(host,'/');
        if (!end) return false;
        if (part[0] == '/' && part[1] == '/') end = host - 2;
        else if (part[0] != '/') {
            end += strcspn(end,"?");
            if (part[0] != '?') while (end > host && end[-1] != '/') end--;
        }
        snprintf(joined,sizeof joined,"%.*s%s",(int)(end-base),base,part);
    }
    char *host = joined + (!strncmp(joined,"https:",6) ? 8 : 7);
    char *path = host + strcspn(host,"/?");
    size_t n = path - joined;
    if (path == host || path-host >= 256 || strlen(joined) + (*path != '/') >= URL_CAP) return false;
    char *port = memchr(host, ':', path-host);
    char *end = port ? port : path;
    if (end == host || host[0] == '.' || host[0] == '-') return false;
    for (char *p = host; p < end; p++)
        if (!isalnum((unsigned char)*p) && *p != '-' && *p != '.') return false;
    if (port) {
        if (path-port > 6 || port+1 == path) return false;
        for (char *p = port+1; p < path; p++) if (!isdigit((unsigned char)*p)) return false;
        unsigned long value = strtoul(port+1,NULL,10);
        if (!value || value > 65535) return false;
    }
    memcpy(dst,joined,n);
    dst[n++] = '/';
    size_t root = n;
    if (*path == '/') path++;
    while (*path && *path != '?') {
        size_t len = strcspn(path,"/?");
        if (len == 2 && !memcmp(path,"..",2)) {
            if (n > root) n--;
            while (n > root && dst[n-1] != '/') n--;
        } else if (len != 1 || *path != '.') {
            memcpy(dst+n,path,len);
            n += len;
            if (path[len] == '/') dst[n++] = '/';
        }
        path += len;
        if (*path == '/') path++;
    }
    strcpy(dst+n,path);
    return true;
}

uint64_t web_link(uint64_t offset, uint64_t length) {
    if (offset >= PAGE_CAP || length > PAGE_CAP-offset) return 0;
    char url[URL_CAP];
    if (!resolve(url,current,body+offset,length)) return 0;
    size_t n = strlen(url);
    memcpy(workspace+256,url,n);
    return n;
}

// High word = address length after redirects. Low word = page_status or HTTP status.
uint64_t web_fetch(uint64_t dev, uint64_t mac, uint64_t length) {
    if (!resolve(current,NULL,(char *)workspace+256,length)) return (length<<32) | PAGE_URL;
    uint64_t start = millis();
    page_wait(true);
    unsigned status = PAGE_NETWORK;
    if (!net_start(dev,(const uint8_t *)(uintptr_t)mac)) {
        for (int hop = 0; hop < 5; hop++) {
            char next[4096] = {0};
            struct page_response page = {.error=PAGE_NETWORK};
            int n = page_request(current,(uint8_t *)body,next,&page);
            if (cancelled()) break;
            if (n == -10) {
                status = PAGE_REDIRECT;
                if (!resolve(current,current,next,strlen(next))) break;
                continue;
            }
            if (n < 0) { status = page.error; break; }
            body[n] = 0;
            title = 0;
            cursor = body;
            document_end = body+n;
            if (n >= 3 && !memcmp(body,"\xef\xbb\xbf",3)) cursor += 3;
            plain = page.plain;
            status = PAGE_OK;
            break;
        }
    }
    if (cancelled()) status = millis()-start >= 30000 ? PAGE_TIMEOUT : PAGE_STOPPED;
    page_wait(false);
    size_t n = strlen(current);
    memcpy(workspace+256,current,n);
    return ((uint64_t)n<<32) | status;
}

// Decode in place. An entity always consumes at least as many bytes as it emits.
static unsigned entity(const char *s, const char *end, unsigned *used) {
    const char *semi = memchr(s,';',end-s > 12 ? 12 : (size_t)(end-s));
    if (!semi) return 0;
    *used = semi-s+1;
    static const struct { const char *name; unsigned value; } names[] = {
        {"&amp;",38},{"&lt;",60},{"&gt;",62},{"&quot;",34},{"&apos;",39},
        {"&nbsp;",32},{"&ndash;",0x2013},{"&mdash;",0x2014},{"&hellip;",0x2026}
    };
    if (s[1]=='#') {
        bool hex = s[2]=='x' || s[2]=='X';
        char *tail;
        unsigned long c = strtoul(s+2+hex,&tail,hex ? 16 : 10);
        if (tail == semi && c >= 32 && c <= 65535 && !(c >= 0xd800 && c < 0xe000)) return c;
    }
    for (unsigned i=0; i<sizeof names/sizeof *names; i++)
        if (strlen(names[i].name)==*used && !memcmp(s,names[i].name,*used)) return names[i].value;
    return 0;
}

static int decode(char *s, char *end) {
    char *start = s, *out = s;
    while (s < end) {
        unsigned used, c = *s == '&' ? entity(s,end,&used) : 0;
        if (!c) { *out++ = *s++; continue; }
        s += used;
        if (c < 128) *out++ = c;
        else {
            if (c >= 2048) { *out++ = 0xe0 | (c>>12); *out++ = 0x80 | ((c>>6)&63); }
            else *out++ = 0xc0 | (c>>6);
            *out++ = 0x80 | (c&63);
        }
    }
    return out - start;
}

static uint64_t token(unsigned type, char *start, unsigned length, unsigned cells) {
    return ((uint64_t)(start-body)<<32) | (cells<<20) | (length<<8) | type;
}

static uint64_t anchor(char *p, char *end) {
    while (p < end) {
        while (p < end && isspace((unsigned char)*p)) p++;
        char *name = p;
        while (p < end && !isspace((unsigned char)*p) && *p!='=') p++;
        bool href = p-name==4 && !strncasecmp(name,"href",4);
        while (p < end && isspace((unsigned char)*p)) p++;
        if (p==end || *p!='=') continue;
        p++;
        while (p < end && isspace((unsigned char)*p)) p++;
        if (p==end) break;
        char q = (*p=='\'' || *p=='"') ? *p++ : 0;
        char *v = p;
        while (p < end && (q ? *p != q : !isspace((unsigned char)*p))) p++;
        if (href && p>v && p-v < URL_CAP && *v!='#') return token(5,v,decode(v,p),0);
        if (p < end) p++;
    }
    return 6;
}

static inline bool space(char ch) { return (unsigned char)ch <= 32; }

// Token kinds: EOF, word, space, block, heading, href, /a, /heading, paragraph.
// Only a word or href exposes a byte range. Tags never supply guest pointers.
uint64_t web_next(void) {
    while (*cursor) {
        char *s = cursor;
        if (space(*s)) {
            if (plain && *s=='\n') { cursor++; return 3; }
            while (*cursor && space(*cursor) && !(plain && *cursor=='\n')) cursor++;
            return 2;
        }
        if (!plain && *s=='<' && (isalpha((unsigned char)s[1]) || s[1]=='/' || s[1]=='!' || s[1]=='?')) {
            if (!strncmp(s,"<!--",4)) {
                char *close = strstr(s+4,"-->");
                if (!close) return 0;
                cursor = close+3;
                continue;
            }
            char quote=0;
            char *end = s+1;
            for (; *end; end++) {
                if (quote) { if (*end == quote) quote=0; }
                else if (*end=='\'' || *end=='"') quote=*end;
                else if (*end=='>') break;
            }
            if (!*end) return 0;
            cursor=end+1;
            bool closing = s[1]=='/';
            s+=1+closing;
            char tag[16];
            size_t n=0;
            while (s<end && !space(*s) && *s!='/' && n<sizeof tag-1)
                tag[n++]=tolower((unsigned char)*s++);
            tag[n]=0;
            if (!closing && (!strcmp(tag,"script") || !strcmp(tag,"style") || !strcmp(tag,"title") ||
                !strcmp(tag,"svg") || !strcmp(tag,"template"))) {
                char *content = cursor;
                while ((cursor=strchr(cursor,'<')) != NULL) {
                    if (cursor[1]=='/' && !strncasecmp(cursor+2,tag,n) &&
                        (cursor[n+2]=='>' || space(cursor[n+2]))) break;
                    cursor++;
                }
                if (!cursor) return 0;
                if (!title && !strcmp(tag,"title") && cursor>content && cursor-content<512) {
                    int len = decode(content,cursor);
                    title = ((uint64_t)(content-body)<<32) | (unsigned)len;
                }
                continue;
            }
            if (!strcmp(tag,"a")) return closing ? 6 : anchor(s,end);
            if (n==2 && tag[0]=='h' && tag[1]>='1' && tag[1]<='6') return closing ? 7 : 4;
            if (!strcmp(tag,"p") || !strcmp(tag,"section") || !strcmp(tag,"article")) return 8;
            if (!strcmp(tag,"br") || !strcmp(tag,"div") || !strcmp(tag,"li") || !strcmp(tag,"tr") ||
                !strcmp(tag,"hr") || !strcmp(tag,"pre") || !strcmp(tag,"header") || !strcmp(tag,"footer")) return 3;
            if (!strcmp(tag,"td") || !strcmp(tag,"th")) return 2;
            continue;
        }
        unsigned cells=0;
        while (*cursor && !space(*cursor) && (plain || *cursor!='<' || cursor==s) && cells<60) {
            unsigned char c=*cursor;
            if ((c>=128 || c=='&') && cells>=59) break;
            if (c=='&' && !plain) {
                unsigned used;
                if (entity(cursor,document_end,&used)) { cursor+=used; cells+=2; continue; }
            }
            cursor++;
            if (c>=128) {
                unsigned more=c<192 ? 0 : c<224 ? 1 : c<240 ? 2 : 3;
                while (more && (*cursor&192)==128) { cursor++; more--; }
            }
            cells+=c<128 ? 1 : 2;
        }
        unsigned len=plain ? (unsigned)(cursor-s) : (unsigned)decode(s,cursor);
        cells=0;
        for (unsigned i=0; i<len; i++) {
            unsigned char c=s[i];
            if ((c&192)!=128) cells+=c<128 ? 1 : 2;
        }
        return token(1,s,len,cells ? cells : 1);
    }
    return 0;
}
