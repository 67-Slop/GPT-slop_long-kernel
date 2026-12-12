// The guest passes in the page source and one same-origin text loader.
// Keep the page bridge in this closure, outside the global object.
((html, url, get) => {
    const win = globalThis;
    const voidTags = new Set('area base br col embed hr img input link meta param source track wbr'.split(' '));
    const escaped = {'&':'&amp;', '<':'&lt;', '>':'&gt;', '"':'&quot;'};
    const escape = s => String(s).replace(/[&<>"]/g, c => escaped[c]);
    const decode = s => s.replace(/&(amp|lt|gt|quot|apos|nbsp|#\d+|#x[0-9a-f]+);/gi, (all, name) => {
        if (name[0] !== '#') return ({amp:'&',lt:'<',gt:'>',quot:'"',apos:"'",nbsp:' '})[name] ?? all;
        const n = name[1]==='x' ? parseInt(name.slice(2),16) : Number(name.slice(1));
        return n > 0 && n <= 0x10ffff ? String.fromCodePoint(n) : all;
    });
    let nodeCount = 0;
    let dirty = false;
    const clicks = [];
    const handlers = new WeakMap();
    function addEventListener(type, fn) {
        if (typeof fn !== 'function') return;
        if (!handlers.has(this)) handlers.set(this, Object.create(null));
        (handlers.get(this)[type] ??= new Set()).add(fn);
        if (type==='click') dirty=true;
    }
    function removeEventListener(type, fn) { handlers.get(this)?.[type]?.delete(fn); }
    function fire(target, type) {
        const e = {type, target, currentTarget:target, defaultPrevented:false,
            preventDefault(){ this.defaultPrevented=true; }};
        if (typeof target['on'+type]==='function') target['on'+type](e);
        else if (target.attrs?.['on'+type]) Function('event', target.attrs['on'+type]).call(target, e);
        for (const fn of handlers.get(target)?.[type] || []) fn.call(target,e);
    }
    class Node {
        constructor(tag, data='') {
            if (++nodeCount > 10000) throw new RangeError('Node limit');
            this.tag=tag;
            this.data=String(data);
            this.nodeType=tag==='#text' ? 3 : 1;
            this.tagName=tag.toUpperCase();
            this.attrs=Object.create(null);
            this.childNodes=[];
            this.parentNode=null;
        }
        get children() { return this.childNodes.filter(n => n.nodeType===1); }
        get firstChild() { return this.childNodes[0] || null; }
        get lastChild() { return this.childNodes.at(-1) || null; }
        get ownerDocument() { return document; }
        get textContent() { return this.nodeType===3 ? this.data : this.childNodes.map(n=>n.textContent).join(''); }
        set textContent(s) {
            if (this.nodeType===3) this.data=String(s);
            else this.replaceChildren(String(s ?? ''));
            dirty=true;
        }
        get innerText() { return this.textContent; }
        set innerText(s) { this.textContent=s; }
        get innerHTML() { return this.childNodes.map(n=>serialize(n,false)).join(''); }
        set innerHTML(s) { this.replaceChildren(); parse(String(s),this); }
        getAttribute(k) { return this.attrs[String(k).toLowerCase()] ?? null; }
        hasAttribute(k) { return this.getAttribute(k)!==null; }
        setAttribute(k,v) {
            if (!/^[\w:.-]+$/.test(k)) throw new Error('Invalid attribute');
            this.attrs[k.toLowerCase()]=String(v);
            dirty=true;
        }
        removeAttribute(k) { delete this.attrs[k.toLowerCase()]; dirty=true; }
        get style() {
            const el=this;
            const key=k=>String(k).replace(/[A-Z]/g,c=>'-'+c.toLowerCase());
            return new Proxy({}, {
                get(_,k) {
                    const css=el.attrs.style || '';
                    if (k==='cssText') return css;
                    if (k==='setProperty') return (prop,v)=>{el.style[prop]=v;};
                    return css.split(';').reverse().find(p=>p.split(':')[0].trim()===key(k))?.split(':')[1]?.trim() || '';
                },
                set(_,k,v) {
                    el.setAttribute('style',k==='cssText' ? v : (el.attrs.style || '')+';'+key(k)+':'+v);
                    return true;
                }
            });
        }
        get classList() {
            const list=new Set(this.className.split(/\s+/).filter(Boolean));
            const save=()=>{ this.className=[...list].join(' '); };
            return {contains:k=>list.has(k), add:(...a)=>{a.forEach(k=>list.add(k));save();},
                remove:(...a)=>{a.forEach(k=>list.delete(k));save();},
                toggle:k=>{if(!list.delete(k))list.add(k);save();return list.has(k);}};
        }
        insertBefore(n,ref) {
            if (!(n instanceof Node)) throw new TypeError('Node required');
            for (let p=this; p; p=p.parentNode) if (p===n) throw new Error('Cycle');
            if (n===ref) return n;
            n.remove();
            const index=ref===null ? this.childNodes.length : this.childNodes.indexOf(ref);
            if (index<0) throw new Error('Missing child');
            this.childNodes.splice(index,0,n);
            n.parentNode=this;
            dirty=true;
            return n;
        }
        appendChild(n) { return this.insertBefore(n,null); }
        append(...args) { for (const n of args) this.appendChild(n instanceof Node ? n : new Node('#text',n)); }
        removeChild(n) {
            const i=this.childNodes.indexOf(n);
            if (i<0) throw new Error('Missing child');
            this.childNodes.splice(i,1);
            n.parentNode=null;
            dirty=true;
            return n;
        }
        remove() { this.parentNode?.removeChild(this); }
        replaceChildren(...args) {
            this.childNodes.forEach(n=>n.parentNode=null);
            this.childNodes=[];
            this.append(...args);
            dirty=true;
        }
        querySelectorAll(q) {
            const found=[];
            const walk=p=>{
                for (const n of p.children) {
                    if (q==='*' || (q[0]==='#' ? n.id===q.slice(1) :
                        q[0]==='.' ? n.classList.contains(q.slice(1)) : n.tag===q.toLowerCase())) found.push(n);
                    walk(n);
                }
            };
            walk(this);
            return found;
        }
        querySelector(q) { return this.querySelectorAll(q)[0] || null; }
        getElementsByTagName(q) { return this.querySelectorAll(q); }
        getElementsByClassName(q) { return this.querySelectorAll('.'+q); }
        click() { fire(this,'click'); }
        set onclick(fn) { this.clickFn=fn; dirty=true; }
        get onclick() { return this.clickFn; }
    }
    for (const prop of ['src','href','id','className','type','value','alt']) {
        const key=prop==='className' ? 'class' : prop;
        Object.defineProperty(Node.prototype,prop,{
            get(){return this.attrs[key] || '';}, set(v){this.setAttribute(key,v);}
        });
    }
    Object.assign(Node.prototype,{addEventListener,removeEventListener});

    // Raw text elements must not turn quoted markup into additional scripts.
    function parse(source, root) {
        const token=/<!--[\s\S]*?-->|<![^>]*>|<\/?[a-zA-Z][\w:-]*(?:"[^"]*"|'[^']*'|[^"'>])*>|[^<]+|</gy;
        const stack=[root];
        let m;
        while ((m=token.exec(source))) {
            const part=m[0], parent=stack.at(-1);
            if (part.startsWith('<!')) continue;
            if (part[0]!=='<' || part==='<') { parent.append(decode(part)); continue; }
            const tag=part.match(/^<\/?([\w:-]+)/)[1].toLowerCase();
            if (part[1]==='/') {
                for(let j=stack.length-1;j>0;j--) if(stack[j].tag===tag) {stack.length=j;break;}
                continue;
            }
            const el=parent.appendChild(new Node(tag));
            const attr=/([^\s"'<>/=]+)(?:\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s>]+)))?/g;
            attr.lastIndex=tag.length+1;
            let a;
            while((a=attr.exec(part))) {
                if (/^[\w:.-]+$/.test(a[1])) el.attrs[a[1].toLowerCase()]=decode(a[2]??a[3]??a[4]??'');
            }
            if (['script','style','title','textarea','template','noscript','svg'].includes(tag) && !part.endsWith('/>')) {
                const close=new RegExp('</'+tag+'\\s*>','ig');
                close.lastIndex=token.lastIndex;
                const end=close.exec(source);
                const raw=source.slice(token.lastIndex,end?.index);
                el.append(tag==='title' ? decode(raw) : raw);
                if (!end) break;
                token.lastIndex=close.lastIndex;
            } else if (!voidTags.has(tag) && !part.endsWith('/>')) {
                if (stack.length>128) throw new RangeError('DOM depth');
                stack.push(el);
            }
        }
    }

    function serialize(n, render) {
        if (n.nodeType===3) return escape(n.data);
        if (render && ['script','template','noscript','svg'].includes(n.tag)) return '';
        const attrs=Object.keys(n.attrs).map(k=>' '+k+'="'+escape(n.attrs[k])+'"').join('');
        let content=n.tag==='style' || n.tag==='script' ? n.textContent :
            n.childNodes.map(c=>serialize(c,render)).join('');
        let tag=n.tag;
        let link='';
        if (render && (n.onclick || n.attrs.onclick || handlers.get(n)?.click?.size)) {
            link=' href="long-click:'+clicks.push(n)+'"';
            if (tag==='a') tag='span';
            content='<a'+link+'>'+content+'</a>';
        }
        return '<'+tag+attrs+'>'+(voidTags.has(tag) ? '' : content+'</'+tag+'>');
    }
    const doc=new Node('#document');
    parse(html,doc);
    let root=doc.querySelector('html');
    if (!root) {
        root=new Node('html');
        for (const child of [...doc.childNodes]) root.appendChild(child);
        doc.appendChild(root);
    }
    const scripts=root.querySelectorAll('script').filter(n=>!n.type || /^(application|text)\/(java|ecma)script$/i.test(n.type.trim()));
    const head=root.querySelector('head') || new Node('head');
    const body=root.querySelector('body') || new Node('body');
    for (const n of [...root.childNodes]) {
        if (n===head || n===body) continue;
        (['title','meta','style','link'].includes(n.tag) ? head : body).appendChild(n);
    }
    if (!head.parentNode) root.insertBefore(head,root.firstChild);
    if (!body.parentNode) root.appendChild(body);
    Object.assign(doc,{
        body,head,documentElement:root,readyState:'loading',currentScript:null,
        createElement(tag) {
            if(!/^[a-z][\w:-]*$/i.test(tag)) throw new Error('Invalid tag');
            return new Node(tag.toLowerCase());
        },
        createTextNode:s=>new Node('#text',s),
        getElementById:id=>doc.querySelector('#'+id),
        write(...args) { parse(args.join(''),body); },
        writeln(...args) { this.write(...args,'\n'); }
    });
    Object.defineProperty(doc,'title',{
        get(){ return doc.querySelector('title')?.textContent || ''; },
        set(v){ (doc.querySelector('title') || head.appendChild(new Node('title'))).textContent=v; }
    });
    const digits='ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
    function atob(value) {
        let input=String(value).replace(/[\t\n\f\r ]/g,'');
        if (!(input.length%4)) input=input.replace(/={1,2}$/,'');
        if (input.length%4===1 || /[^A-Za-z0-9+/]/.test(input)) throw new TypeError('Invalid base64');
        let bits=0, word=0, result='';
        for (const ch of input) {
            word=(word<<6)|digits.indexOf(ch);
            bits+=6;
            if (bits>=8) { bits-=8; result+=String.fromCharCode((word>>bits)&255); }
        }
        return result;
    }
    function btoa(value) {
        const input=String(value);
        let word=0, bits=0, result='';
        for (let i=0;i<input.length;i++) {
            const c=input.charCodeAt(i);
            if (c>255) throw new TypeError('Expected Latin-1');
            word=(word<<8)|c;
            bits+=8;
            while (bits>=6) { bits-=6; result+=digits[(word>>bits)&63]; }
        }
        if (bits) result+=digits[(word<<(6-bits))&63];
        return result.padEnd((result.length+3)&~3,'=');
    }
    const [,protocol,host,hostname,port='',pathname,search='']=
        url.match(/^(https?:)\/\/(([^/:]+)(?::(\d+))?)([^?]*)(\?.*)?$/);
    const location={href:url,origin:protocol+'//'+host,protocol,host,hostname,port,
                    pathname,search,hash:'',toString:()=>url};
    Object.assign(doc,{URL:url,referrer:'',domain:hostname,characterSet:'UTF-8'});
    Object.assign(win,{
        window:win,self:win,top:win,parent:win,document:doc,location,Node,HTMLElement:Node,atob,btoa,
        navigator:{userAgent:'Mozilla/5.0',language:'zh-CN'},
        addEventListener:addEventListener.bind(win),removeEventListener:removeEventListener.bind(win),
        console:{log(){},info(){},warn(){},error(){},debug(){}},
        queueMicrotask:fn=>Promise.resolve().then(fn),
        async fetch(ref, options={}) {
            if ((options.method || 'GET').toUpperCase()!=='GET') throw new TypeError('GET only');
            const text=get(String(ref));
            return {ok:true,status:200,text:async()=>text,json:async()=>JSON.parse(text)};
        }
    });
    doc.location=location;
    const timers=new Map();
    let serial=0;
    win.setTimeout=(fn,ms=0,...args)=>{
        if (typeof fn!=='function' || serial>=32) return 0;
        timers.set(++serial,{fn,args,at:Date.now()+Math.max(0,Number(ms)||0)});
        return serial;
    };
    win.clearTimeout=id=>timers.delete(id);
    dirty=!!doc.querySelectorAll('*').some(n=>n.attrs.onclick);
    return (op,i)=>{
        if (op==='count') return scripts.length;
        if (op==='source') {
            const n=doc.currentScript=scripts[i];
            return n.src ? '@'+n.src : ':'+n.textContent;
        }
        if (op==='ready') {
            doc.currentScript=null;
            doc.readyState='interactive';
            fire(doc,'DOMContentLoaded');
            fire(win,'DOMContentLoaded');
        }
        if (op==='load') { doc.readyState='complete';fire(win,'load'); }
        if (op==='delay') {
            if (!timers.size) return -1;
            return Math.min(2147483647,Math.max(0,Math.min(...[...timers.values()].map(t=>t.at))-Date.now()));
        }
        if (op==='timer') {
            for (const [id,t] of timers) if (Date.now()>=t.at) {
                timers.delete(id);
                t.fn(...t.args);
                return true;
            }
            return false;
        }
        if (op==='click') clicks[i-1]?.click();
        if (op==='render') {
            clicks.length=0;
            return dirty ? serialize(root,true) : html;
        }
    };
})
