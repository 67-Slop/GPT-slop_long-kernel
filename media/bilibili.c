#include "media.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#define JSMN_PARENT_LINKS
#include "jsmn.h"

#define SITE "https://www.bilibili.com/"
#define API "https://api.bilibili.com/x/"
#define TOKENS 24576
static jsmntok_t token[TOKENS];
static char json[512 * 1024];
static int count;

static int child(int parent, const char *key, int index) {
    if (parent < 0 || parent >= count) return -1;
    for (int i=parent+1; i<count && token[i].start < token[parent].end; i++) {
        if (token[i].parent != parent) continue;
        if (!key) {
            if (!index--) return i;
        } else if (token[i].type == JSMN_STRING && (int)strlen(key) == token[i].end-token[i].start &&
                   !memcmp(json+token[i].start,key,strlen(key)) && i+1 < count && token[i+1].parent == i)
            return i+1;
    }
    return -1;
}

static int field(int obj, const char *key) { return child(obj,key,0); }

static long number(int obj, const char *key) {
    int i = field(obj,key);
    if (i < 0 || token[i].type != JSMN_PRIMITIVE) return -1;
    char *end;
    long value = strtol(json+token[i].start,&end,10);
    return end == json+token[i].end ? value : -1;
}

static int query(const char *url) {
    int n = download(url,(uint8_t *)json,sizeof json - 1,SITE,NULL);
    if (n <= 0) return -1;
    json[n] = 0;
    jsmn_parser p;
    jsmn_init(&p);
    count = jsmn_parse(&p,json,n,token,TOKENS);
    if (count < 1) { report("[播放] 无法解析视频信息 %d",count); return -1; }
    long code = number(0,"code");
    if (code) { report("[播放] B 站返回 %ld",code); return -1; }
    return field(0,"data");
}

static bool url_value(int i, char out[4096]) {
    if (i<0 || token[i].type != JSMN_STRING || token[i].end-token[i].start > 4094) return false;
    char *to = out;
    for (int j=token[i].start; j<token[i].end; j++) {
        if (json[j] == '\\') {
            if (!strncmp(json+j,"\\u0026",6)) { *to++='&'; j+=5; continue; }
            if (json[++j] != '/') return false;
        }
        *to++ = json[j];
    }
    *to=0;
    return !strncmp(out,"https://",8);
}

int fetch_video(const uint8_t *input, uint8_t **out) {
    char text[1024], url[4096], bvid[13];
    unsigned len = input[0] + 256u * input[1];
    if (len >= sizeof text) return -1;
    memcpy(text,input+2,len);
    text[len]=0;
    char *id = strstr(text,"BV");
    if (!id || strspn(id,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789") != 12) {
        report("[播放] 请提供 BV 号或含 BV 号的 B 站链接。");
        return -1;
    }
    memcpy(bvid,id,12); bvid[12]=0;
    int page = 1;
    for (const char *q = strchr(id,'?'); q; q=strchr(q+1,'&')) {
        if (!strncmp(q+1,"p=",2)) { page = atoi(q+3); break; }
    }
    if (page < 1 || page > 10000) return -1;
    report("[播放] %s P%d - 正在核对分集，按 q 取消。", bvid, page);
    snprintf(url,sizeof url,API "web-interface/view?bvid=%s",bvid);
    int data = query(url);
    if (data < 0) return -1;
    int part = child(field(data,"pages"),NULL,page-1);
    long cid = number(part,"cid");
    if (cid <= 0) { report("[播放] 未找到这一分集。"); return -1; }
    snprintf(url,sizeof url,API "player/playurl?bvid=%s&cid=%ld&qn=16&fnval=1&platform=html5",bvid,cid);
    data = query(url);
    if (data < 0) return -1;
    int streams = field(data,"durl");
    int first = child(streams,NULL,0);
    if (first < 0 || child(streams,NULL,1) >= 0) {
        report("[播放] 本次未取得单文件 MP4 播放地址。"); return -1;
    }
    long size = number(first,"size");
    if (size <= 0 || size > 384L*1024*1024) {
        report("[播放] 视频大小超出本次内存预算 %ld", size); return -1;
    }
    uint8_t *buf = malloc(size);
    if (!buf) return -1;
    report("[播放] 正在接收 %ld 字节音画数据。",size);
    for (int i=0; i<4 && !cancelled(); i++) {
        int value = i ? child(field(first,"backup_url"),NULL,i-1) : field(first,"url");
        if (value < 0) break;
        if (!url_value(value,url)) continue;
        video_progress(0, size);
        int received = download(url,buf,size,SITE,video_progress);
        if (received == size) { *out = buf; return received; }
    }
    free(buf);
    return -1;
}
