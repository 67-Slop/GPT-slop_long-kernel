#include "script.h"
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
static void prepare_page(void);
static uint64_t title, bitmap;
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
    if (length>11 && length<=16 && !memcmp(body+offset,"long-click:",11)) {
        unsigned id=0;
        for (unsigned i=11;i<length;i++) {
            unsigned digit=(unsigned char)body[offset+i]-'0';
            if (digit>9) return 0;
            id=id*10+digit;
        }
        return id && id<=10000 ? 65536+id : 0;
    }
    char url[URL_CAP];
    if (!resolve(url,current,body+offset,length)) return 0;
    size_t n = strlen(url);
    memcpy(workspace+256,url,n);
    return n;
}

// High word = address length after redirects. Low word = page_status or HTTP status.
uint64_t web_fetch(uint64_t dev, uint64_t mac, uint64_t length) {
    script_close();
    web_clear_images();
    if (!resolve(current,NULL,(char *)workspace+256,length)) return (length<<32) | PAGE_URL;
    uint64_t start = millis();
    page_wait(true);
    unsigned status = PAGE_NETWORK;
    if (!net_start(dev,(const uint8_t *)(uintptr_t)mac)) {
        for (int hop = 0; hop < 5; hop++) {
            char next[4096] = {0};
            struct page_response page = {.error=PAGE_NETWORK};
            int n = page_request(current,(uint8_t *)body,PAGE_CAP,next,&page);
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
            bitmap = page.picture ? web_decode(current,(const uint8_t *)body,n) : 0;
            if (page.picture && !bitmap) { status=PAGE_FORMAT; break; }
            plain = page.plain;
            status = PAGE_OK;
            break;
        }
    }
    if (cancelled()) status = millis()-start >= 30000 ? PAGE_TIMEOUT : PAGE_STOPPED;
    if (status!=PAGE_OK) page_wait(false);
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

struct part { char *s; size_t len; };
struct attrs {
    struct part id, classes, style, href, src, alt, width, prop, content, rel;
    bool hidden;
};
static uint64_t summary, poster, alternate, pending;
static char names[129][16];
static unsigned depth, sheets;
static bool pop, collect;
static uint64_t range(struct part p) {
    if (!p.len || p.len>=URL_CAP) return 0;
    return ((uint64_t)(p.s-body)<<32) | (unsigned)decode(p.s,p.s+p.len);
}
uint64_t web_meta(uint64_t index) { return index==0 ? poster : index==1 ? summary : alternate; }

static bool equals(struct part p,const char *s) {
    return p.len==strlen(s) && !strncasecmp(p.s,s,p.len);
}
static void copy(char *dst, size_t size, struct part p) {
    if (p.len>=size) p.len=0;
    if (p.len) memcpy(dst,p.s,p.len);
    dst[p.len]=0;
}

static struct attrs attributes(char *p,char *end) {
    struct attrs a={0};
    while (p<end) {
        while (p<end && isspace((unsigned char)*p)) p++;
        char *start=p;
        while (p<end && !isspace((unsigned char)*p) && *p!='=') p++;
        struct part key={start,p-start};
        if (equals(key,"hidden")) a.hidden=true;
        while (p<end && isspace((unsigned char)*p)) p++;
        if (p==end || *p!='=') continue;
        p++;
        while (p<end && isspace((unsigned char)*p)) p++;
        if (p==end) break;
        char q=(*p=='\'' || *p=='"') ? *p++ : 0;
        char *v=p;
        while (p<end && (q ? *p!=q : !isspace((unsigned char)*p))) p++;
        struct part val={v,p-v};
        if (equals(key,"href")) a.href=val;
        if (equals(key,"rel")) a.rel=val;
        if (equals(key,"style")) a.style=val;
        if (equals(key,"class")) a.classes=val;
        if (equals(key,"id")) a.id=val;
        if (equals(key,"width")) a.width=val;
        if (equals(key,"src") || (!a.src.len && equals(key,"data-src"))) a.src=val;
        if (equals(key,"alt")) a.alt=val;
        if (equals(key,"content")) a.content=val;
        if (equals(key,"property") || equals(key,"name")) a.prop=val;
        if (p<end) p++;
    }
    return a;
}

static bool same_origin(const char *url) {
    const char *a=strchr(current+8,'/'), *b=strchr(url+8,'/');
    return a && b && a-current==b-url && !strncasecmp(current,url,b-url);
}

// Enforce origin and transport restrictions again after each redirect.
int web_resource(const char *url,unsigned kind,uint8_t *data,unsigned limit) {
    char dest[URL_CAP], next[4096];
    strcpy(dest,url);
    for (int hop=0;hop<3 && !cancelled();hop++) {
        if (!strncmp(current,"https:",6) && strncmp(dest,"https:",6)) break;
        if (kind==DATA && !same_origin(dest)) break;
        struct page_response page={.kind=kind};
        next[0]=0;
        int n=page_request(dest,data,limit,next,&page);
        if (kind==SCRIPT && page.plain && !same_origin(dest)) return -1;
        if (n!=-10) return n;
        if (!resolve(dest,dest,next,strlen(next))) break;
    }
    return -1;
}

int script_request(const char *ref, size_t size, bool is_data, char *output) {
    char url[URL_CAP];
    if (!resolve(url,current,ref,size)) return -1;
    return web_resource(url,is_data ? DATA : SCRIPT,(uint8_t *)output,PAGE_CAP);
}

uint64_t web_scripts(void) {
    if (plain || bitmap) return 0;
    for (char *s=body; *s; s++) {
        if ((*s=='<' && !strncasecmp(s,"<script",7)) ||
            ((*s=='o'||*s=='O') && !strncasecmp(s,"onclick",7))) {
            uint64_t count=script_open(body,current);
            return count ? count : 0xffffffffu;
        }
    }
    return 0;
}

uint64_t web_layout(uint64_t mode) {
    if (mode) {
        int n=script_markup(body,sizeof body);
        if (n<0) {
            script_close();
            if (mode==2) return 0;
            prepare_page();
            return 0;
        }
        cursor=body;
        document_end=body+n;
        title=0;
    }
    prepare_page();
    return 1;
}

uint64_t web_picture(uint64_t offset,uint64_t len) {
    char url[URL_CAP];
    if (bitmap) return bitmap;
    if (offset>=PAGE_CAP || len>PAGE_CAP-offset || !resolve(url,current,body+offset,len)) return 0;
    return web_decode(url,NULL,0);
}

static void metadata(const char *tag,struct attrs a) {
    if (!strcmp(tag,"meta")) {
        if (!poster && equals(a.prop,"og:image")) poster=range(a.content);
        if (!summary && (equals(a.prop,"description") || equals(a.prop,"og:description")))
            summary=range(a.content);
    }
    if (sheets<2 && !strcmp(tag,"link") && equals(a.rel,"stylesheet")) {
        uint64_t ref=range(a.href);
        char url[URL_CAP];
        if (!ref || !resolve(url,current,body+(ref>>32),(unsigned)ref)) return;
        sheets++;
        static char css[128*1024];
        int n=web_resource(url,STYLESHEET,(uint8_t *)css,sizeof css);
        if (n>0) web_stylesheet(css,css+n);
    }
}

static bool is_void(const char *tag) {
    static const char *tags[]={"img","link","meta","br","hr","input","source","area",
                               "base","col","embed","param","track","wbr"};
    for (unsigned i=0;i<sizeof tags/sizeof *tags;i++) if (!strcmp(tag,tags[i])) return true;
    return false;
}

static uint64_t marker(const char *tag,bool closing,struct attrs a) {
    if (!strcmp(tag,"img")) {
        // Keep fallback text within one span and cut only at a glyph boundary.
        uint64_t text=range(a.alt);
        unsigned width=0, bytes=0;
        while (bytes<(unsigned)text) {
            unsigned char c=a.alt.s[bytes];
            unsigned cells=(c&192)==128 ? 0 : c<128 ? 1 : 2;
            if (width+cells>60 || bytes>=512) break;
            width+=cells;
            bytes++;
        }
        alternate=width ? token(1,body+(text>>32),bytes,width) : 0;
        uint64_t src=range(a.src);
        return token(9,body+(src>>32),(unsigned)src,0);
    }
    if (!strcmp(tag,"a")) {
        if (closing || !a.href.len || *a.href.s=='#') return 6;
        uint64_t ref=range(a.href);
        return ref ? token(5,body+(ref>>32),(unsigned)ref,0) : 6;
    }
    if (tag[0]=='h' && tag[1]>='1' && tag[1]<='6' && !tag[2]) return closing ? 7 : 4;
    if (!strcmp(tag,"p") || !strcmp(tag,"section") || !strcmp(tag,"article")) return 8;
    if (!strcmp(tag,"br") || !strcmp(tag,"div") || !strcmp(tag,"li") || !strcmp(tag,"tr") ||
        !strcmp(tag,"hr") || !strcmp(tag,"pre") || !strcmp(tag,"header") || !strcmp(tag,"footer")) return 3;
    if (!strcmp(tag,"td") || !strcmp(tag,"th")) return 2;
    return 0;
}

static uint64_t element(const char *tag,bool closing,struct attrs a) {
    if (!tag[0] || tag[0]=='!' || tag[0]=='?') return 0;
    if (closing) {
        unsigned level=depth;
        while (level && strcmp(tag,names[level])) level--;
        if (!level) return 0;
        depth=level-1;
        uint64_t token=marker(tag,true,a);
        uint64_t restore=((uint64_t)depth<<32) | 11;
        if (!token) return restore;
        pending=restore;
        return token;
    }
    if (depth>=128) return 0;
    strcpy(names[++depth],tag);
    pop=is_void(tag);
    char id[96], classes[512], style[2048], width[16];
    copy(id,sizeof id,a.id);
    copy(classes,sizeof classes,a.classes);
    copy(style,sizeof style,a.style);
    copy(width,sizeof width,a.width);
    web_select(tag,id,classes,a.hidden ? "display:none" : style,width);
    pending=marker(tag,false,a);
    return ((uint64_t)depth<<32) | (!strcmp(tag,"body") || !strcmp(tag,"html") ? 12 : 10);
}

static inline bool space(char ch) { return (unsigned char)ch <= 32; }

// Token kinds: EOF, word, space, block, heading, href, /a, /heading, paragraph.
// 9 image, 10 enter element, 11 restore parent, 12 enter html/body.
uint64_t web_next(void) {
    if (pending) { uint64_t t=pending; pending=0; return t; }
    if (pop) { pop=false; return ((uint64_t)--depth<<32) | 11; }
    while (cursor && *cursor) {
        if (collect && *cursor!='<') {
            cursor=strchr(cursor,'<');
            if (!cursor) return 0;
        }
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
            if (collect && (!strcmp(tag,"meta") || !strcmp(tag,"link"))) metadata(tag,attributes(s,end));
            if (!closing && (!strcmp(tag,"script") || !strcmp(tag,"style") || !strcmp(tag,"title") ||
                !strcmp(tag,"svg") || !strcmp(tag,"template"))) {
                char *content = cursor;
                while ((cursor=strchr(cursor,'<')) != NULL) {
                    if (cursor[1]=='/' && !strncasecmp(cursor+2,tag,n) &&
                        (cursor[n+2]=='>' || space(cursor[n+2]))) break;
                    cursor++;
                }
                if (!cursor) return 0;
                if (collect && !strcmp(tag,"style")) web_stylesheet(content,cursor);
                if (collect && !title && !strcmp(tag,"title") && cursor>content && cursor-content<512) {
                    int len = decode(content,cursor);
                    title = ((uint64_t)(content-body)<<32) | (unsigned)len;
                }
                continue;
            }
            if (!collect) {
                uint64_t t=element(tag,closing,attributes(s,end));
                if (t) return t;
            }
            continue;
        }
        if (collect) { cursor++; continue; }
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

// Collect styles and metadata before the layout pass, without changing text offsets.
static void prepare_page(void) {
    depth=sheets=0;
    pop=false;
    pending=summary=poster=alternate=0;
    web_css_reset();
    if (bitmap) {
        pending=9;
        cursor=document_end;
        return;
    }
    if (plain) return;
    char *start=cursor;
    collect=true;
    web_next();
    collect=false;
    cursor=start;
}

uint64_t web_finish(void) {
    bool stopped=cancelled();
    page_wait(false);
    return stopped;
}
