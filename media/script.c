#include "script.h"
#include <quickjs.h>
#include <string.h>

// One runtime per page. The only native callback is a bounded same-origin GET.
// No quickjs-libc, module loader, eval of bytecode or native object handles.
extern const char dom_js[];
static JSRuntime *runtime;
static JSContext *ctx;
static JSValue bridge;
static unsigned requests, fuel;
static uint64_t deadline, wake_at;
static bool interrupted;
static char resource[PAGE_CAP+1];

static int interrupt(JSRuntime *rt, void *opaque) {
    (void)rt;
    (void)opaque;
    if (!fuel || millis() >= deadline || cancelled()) interrupted=true;
    if (fuel) fuel--;
    return interrupted;
}

static JSValue get_text(JSContext *c, JSValueConst receiver, int argc, JSValueConst *argv) {
    (void)receiver;
    if (!argc || !JS_IsString(argv[0]) || requests>=6 || interrupted)
        return JS_ThrowTypeError(c,"Request unavailable");
    size_t size;
    const char *url=JS_ToCStringLen(c,&size,argv[0]);
    if (!url) return JS_EXCEPTION;
    requests++;
    uint64_t start=millis();
    int n=script_request(url,size,true,resource);
    deadline+=millis()-start;
    JS_FreeCString(c,url);
    if (n<0) return JS_ThrowTypeError(c,"GET failed or blocked");
    return JS_NewStringLen(c,resource,n);
}

static bool success(JSValue v) {
    if (!JS_IsException(v)) {
        JS_FreeValue(ctx,v);
        return true;
    }
    JS_FreeValue(ctx,JS_GetException(ctx));
    return false;
}

static JSValue call(const char *name, unsigned index) {
    JSValue args[]={JS_NewString(ctx,name),JS_NewUint32(ctx,index)};
    JSValue result=JS_Call(ctx,bridge,JS_UNDEFINED,2,args);
    JS_FreeValue(ctx,args[0]);
    JS_FreeValue(ctx,args[1]);
    return result;
}

uint64_t script_close(void) {
    if (ctx) {
        JS_FreeValue(ctx,bridge);
        JS_FreeContext(ctx);
    }
    if (runtime) JS_FreeRuntime(runtime);
    wake_at=0;
    runtime=NULL;
    ctx=NULL;
    bridge=JS_UNDEFINED;
    return 0;
}

// Return 1 + number of scripts, or zero on initialization failure.
uint64_t script_open(const char *html, const char *url) {
    interrupted=false;
    requests=0;
    fuel=1000;
    deadline=millis()+10000;
    runtime=JS_NewRuntime();
    if (!runtime) return 0;
    JS_SetMemoryLimit(runtime,16*1024*1024);
    JS_SetMaxStackSize(runtime,384*1024);
    JS_SetInterruptHandler(runtime,interrupt,NULL);
    ctx=JS_NewContext(runtime);
    if (!ctx) goto error;
    JSValue init=JS_Eval(ctx,dom_js,strlen(dom_js),"dom.js",JS_EVAL_TYPE_GLOBAL);
    if (!JS_IsFunction(ctx,init)) { success(init); goto error; }
    JSValue args[]={JS_NewString(ctx,html), JS_NewString(ctx,url),
                    JS_NewCFunction(ctx,get_text,"get",1)};
    bridge=JS_Call(ctx,init,JS_UNDEFINED,3,args);
    for (int i=0;i<3;i++) JS_FreeValue(ctx,args[i]);
    JS_FreeValue(ctx,init);
    if (!JS_IsFunction(ctx,bridge)) goto error;
    JSValue count=call("count",0);
    int n=JS_IsNumber(count) ? JS_VALUE_GET_INT(count) : -1;
    success(count);
    if (n>=0) return 1u+n;
error:
    script_close();
    return 0;
}

// op 0 executes one classic script. 1 and 2 signal DOM readiness and load.
// 3 runs one pending job, 4 one due timer, 5 a click in the current document.
// 6 starts a new foreground turn for a delayed callback.
// Result codes are idle, complete, exception, and interrupted.
uint64_t script_step(uint64_t op, uint64_t index) {
    if (!ctx || interrupted) return 3;
    if (op==5 || op==6) {
        if (op==6) op=4;
        page_wait(true);
        JS_UpdateStackTop(runtime);
        deadline=millis()+1500;
        requests=0;
    }
    fuel=300;
    if (interrupt(runtime,NULL)) return 3;
    JSValue result;
    if (op==0) {
        JSValue source=call("source",index);
        if (!JS_IsString(source)) { success(source); return 2; }
        size_t n;
        const char *s=JS_ToCStringLen(ctx,&n,source);
        result=JS_UNDEFINED;
        bool loaded=false;
        if (s && n && s[0]=='@') {
            static char code[PAGE_CAP+1];
            uint64_t start=millis();
            int len=script_request(s+1,n-1,false,code);
            deadline+=millis()-start;
            if (len>=0) {
                loaded=true;
                code[len]=0;
                result=JS_Eval(ctx,code,len,"external.js",JS_EVAL_TYPE_GLOBAL);
            }
        } else if (s && n) {
            loaded=true;
            result=JS_Eval(ctx,s+1,n-1,"inline.js",JS_EVAL_TYPE_GLOBAL);
        }
        JS_FreeCString(ctx,s);
        JS_FreeValue(ctx,source);
        if (!loaded) return 2;
    } else if (op==3) {
        JSContext *owner=NULL;
        int rc=JS_ExecutePendingJob(runtime,&owner);
        if (rc<0 && owner) JS_FreeValue(owner,JS_GetException(owner));
        return interrupted ? 3 : rc<0 ? 2 : rc;
    } else {
        const char *event=op==1 ? "ready" : op==2 ? "load" : op==4 ? "timer" : "click";
        result=call(event,index);
        if (JS_IsBool(result) && !JS_ToBool(ctx,result)) return 0;
    }
    bool ok=success(result);
    return interrupted ? 3 : ok ? 1 : 2;
}

// Commit only a complete snapshot. Failure leaves the previous document intact.
int script_markup(char *html, size_t capacity) {
    if (!ctx || interrupted) return -1;
    JSValue delay=call("delay",0);
    int ms=JS_VALUE_GET_TAG(delay)==JS_TAG_INT ? JS_VALUE_GET_INT(delay) : -1;
    success(delay);
    wake_at=ms<0 ? 0 : millis()+ms;
    JSValue value=call("render",0);
    if (!JS_IsString(value)) { success(value); return -1; }
    size_t n;
    const char *str=JS_ToCStringLen(ctx,&n,value);
    int length=-1;
    if (str && n<capacity && !memchr(str,0,n)) {
        memcpy(html,str,n+1);
        length=n;
    }
    JS_FreeCString(ctx,str);
    JS_FreeValue(ctx,value);
    return length;
}

uint64_t script_due(void) {
    return wake_at && millis()>=wake_at;
}
