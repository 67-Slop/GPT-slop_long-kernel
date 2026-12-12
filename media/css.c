#include "web.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// A matched declaration carries property, specificity and value. style.long
// resolves source order, inheritance and display for each element.
enum { INK, PAPER, BOLD, UNDERLINE, ALIGN, HIDE, WIDTH_PX, BLOCK, PROPERTIES };
#define PRESENT 0x1000000u
#define RULE_LIMIT 256
struct rule {
    char tag[16], name[64], kind;
    unsigned rank, value[PROPERTIES];
};
static struct rule rules[RULE_LIMIT];
static unsigned count, next, length;
static uint64_t matched[(RULE_LIMIT+2)*PROPERTIES];
void web_css_reset(void) { count=0; }
uint64_t web_declaration(void) { return next<length ? matched[next++] : 0; }

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    size_t n=strlen(s);
    while (n && isspace((unsigned char)s[n-1])) s[--n]=0;
    return s;
}

static unsigned color(const char *s) {
    static const struct { const char *name; unsigned rgb; } palette[] = {
        {"black",0},{"white",0xffffff},{"red",0xff0000},{"green",0x008000},
        {"blue",0x0000ff},{"yellow",0xffff00},{"gray",0x808080},{"grey",0x808080},
        {"purple",0x800080},{"pink",0xffc0cb},{"orange",0xffa500},{"teal",0x008080}
    };
    if (*s=='#') {
        size_t n=strspn(++s,"0123456789abcdefABCDEF");
        if (s[n] || (n!=3 && n!=6)) return 0;
        unsigned c=strtoul(s,NULL,16);
        if (n==3) c=((c&0xf00)<<8 | (c&0xf0)<<4 | (c&15))*17;
        return PRESENT | c;
    }
    if (!strncasecmp(s,"rgb(",4)) {
        unsigned c=0;
        s+=4;
        for (int k=0;k<3;k++) {
            char *tail;
            unsigned long v=strtoul(s,&tail,10);
            if (tail==s || v>255) return 0;
            c=c*256+v;
            s=tail+strspn(tail," \t");
            if (*s++ != (k==2 ? ')' : ',')) return 0;
        }
        return *s ? 0 : PRESENT | c;
    }
    for (unsigned i=0;i<sizeof palette/sizeof *palette;i++)
        if (!strcasecmp(s,palette[i].name)) return PRESENT | palette[i].rgb;
    return 0;
}

static unsigned pixels(const char *s) {
    char *end;
    unsigned long n=strtoul(s,&end,10);
    return n && n<=4096 && (!*end || !strcasecmp(end,"px")) ? n : 0;
}

static void declarations(unsigned *v, char *s) {
    for (char *end; s; s=end) {
        end=strchr(s,';');
        if (end) *end++=0;
        char *value=strchr(s,':');
        if (!value) continue;
        *value++=0;
        char *key=trim(s);
        value=trim(value);
        if (!strcasecmp(key,"color")) v[INK]=color(value);
        else if (!strcasecmp(key,"background-color") || !strcasecmp(key,"background")) v[PAPER]=color(value);
        else if (!strcasecmp(key,"width")) v[WIDTH_PX]=pixels(value);
        else if (!strcasecmp(key,"font-weight")) {
            if (!strcasecmp(value,"bold") || atoi(value)>=600) v[BOLD]=1;
            else if (!strcasecmp(value,"normal") || atoi(value)>0) v[BOLD]=2;
        } else if (!strcasecmp(key,"text-decoration")) {
            if (!strcasecmp(value,"underline")) v[UNDERLINE]=1;
            else if (!strcasecmp(value,"none")) v[UNDERLINE]=2;
        } else if (!strcasecmp(key,"text-align")) {
            if (!strcasecmp(value,"center")) v[ALIGN]=1;
            if (!strcasecmp(value,"right")) v[ALIGN]=2;
            if (!strcasecmp(value,"left")) v[ALIGN]=3;
        } else if (!strcasecmp(key,"display")) {
            v[HIDE]=!strcasecmp(value,"none") ? 1 : 2;
            v[BLOCK]=!strcasecmp(value,"block") ? 1 : 2;
        }
    }
}

static void selector(char *s, const unsigned *values) {
    if (count>=RULE_LIMIT || !*s) return;
    struct rule r={.rank=1};
    if (strcmp(s,"*")) {
        size_t n=strcspn(s,".#");
        if (n>=sizeof r.tag) return;
        for (size_t i=0;i<n;i++) if (!isalnum((unsigned char)s[i]) && s[i]!='-') return;
        memcpy(r.tag,s,n);
        s+=n;
        if (n) r.rank++;
        if (*s) {
            r.kind=*s++;
            r.rank+=r.kind=='#' ? 8 : 4;
            if (!*s || strlen(s)>=sizeof r.name) return;
            for (char *p=s; *p; p++)
                if (!isalnum((unsigned char)*p) && *p!='-' && *p!='_') return;
            strcpy(r.name,s);
        }
    }
    memcpy(r.value,values,sizeof r.value);
    rules[count++]=r;
}

void web_stylesheet(const char *begin,const char *end) {
    static char buf[128*1024+1];
    char *out=buf;
    while (begin<end && out<buf+sizeof buf-1) {
        if (end-begin>=2 && !memcmp(begin,"/*",2)) {
            begin+=2;
            while (end-begin>=2 && memcmp(begin,"*/",2)) begin++;
            if (end-begin<2) break;
            begin+=2;
        } else *out++=*begin++;
    }
    *out=0;
    char *p=buf;
    while (*p && count<RULE_LIMIT) {
        char *sel=p;
        while (*p && *p!='{' && *p!=';') p++;
        if (!*p) break;
        if (*p==';') { p++; continue; }
        *p++=0;
        char *props=p;
        int depth=1;
        while (*p && depth) {
            if (*p=='{') depth++;
            if (*p=='}') depth--;
            p++;
        }
        if (depth) break;
        p[-1]=0;
        if (*trim(sel)=='@') continue;
        unsigned values[PROPERTIES]={0};
        declarations(values,props);
        for (char *q; sel; sel=q) {
            q=strchr(sel,',');
            if (q) *q++=0;
            selector(trim(sel),values);
        }
    }
}

static bool has_class(const char *classes,const char *name) {
    while (*classes) {
        classes+=strspn(classes," \n\r\t");
        size_t n=strcspn(classes," \n\r\t");
        if (n==strlen(name) && !memcmp(classes,name,n)) return true;
        classes+=n;
    }
    return false;
}

static void emit(unsigned rank,const unsigned *values) {
    for (unsigned i=0;i<PROPERTIES;i++)
        if (values[i]) matched[length++]=((uint64_t)values[i]<<32) | (rank<<8) | i;
}

void web_select(const char *tag,const char *id,const char *classes,const char *style,const char *width) {
    next=length=0;
    unsigned defaults[PROPERTIES]={0};
    if (!strcmp(tag,"strong") || !strcmp(tag,"b")) defaults[BOLD]=1;
    if (!strcmp(tag,"u")) defaults[UNDERLINE]=1;
    defaults[WIDTH_PX]=pixels(width);
    emit(0,defaults);
    for (unsigned i=0;i<count;i++) {
        const struct rule *r=&rules[i];
        if (r->tag[0] && strcasecmp(tag,r->tag)) continue;
        if (r->kind=='#' && strcmp(id,r->name)) continue;
        if (r->kind=='.' && !has_class(classes,r->name)) continue;
        emit(r->rank,r->value);
    }
    if (*style) {
        unsigned values[PROPERTIES]={0};
        char copy[2048];
        snprintf(copy,sizeof copy,"%s",style);
        declarations(values,copy);
        emit(16,values);
    }
}
