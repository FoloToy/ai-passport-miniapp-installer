#include "install_layout.h"
#include <string.h>

static uint32_t u32(const uint8_t *p)
{ return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24; }
static void put32(uint8_t *p, uint32_t v)
{ for (unsigned i=0; i<4; i++) p[i] = v >> (8*i); }
static bool overlap(uint32_t a, uint32_t n, uint32_t b, uint32_t m)
{ return a < b+m && b < a+n; }
bool install_writable(uint32_t at, uint32_t size)
{ return at>=0x9000 && at<INSTALL_DATA_END && size && size<=INSTALL_DATA_END-at; }
static void encode(uint8_t *out, const install_part_t *p)
{
    memset(out, 0, 32); out[0]=0xaa; out[1]=0x50;
    out[2]=p->type; out[3]=p->subtype;
    put32(out+4,p->target); put32(out+8,p->size);
    memcpy(out+12,p->label,strlen(p->label));
}
bool install_layout_build(const uint8_t *table, install_layout_t *plan)
{
    memset(plan,0,sizeof(*plan));
    install_part_t all[INSTALL_MAX_PARTS]; unsigned count=0;
    bool main=false, nvs=false;
    for (unsigned at=0; at<INSTALL_TABLE_SIZE; at+=32) {
        const uint8_t *e=table+at;
        if (e[0]==0xeb && e[1]==0xeb) break;
        if (e[0]!=0xaa || e[1]!=0x50 || count==INSTALL_MAX_PARTS) return false;
        install_part_t p={.source=u32(e+4),.target=u32(e+4),.size=u32(e+8),
            .type=e[2],.subtype=e[3],.copy=true};
        memcpy(p.label,e+12,16); p.label[16]=0;
        if (!p.label[0] || !memchr(e+12,0,16) || u32(e+28)!=0 ||
            p.type>1 || p.source<0x9000 || p.source>=0x800000 ||
            !p.size || p.size>0x800000-p.source || p.source%0x1000 || p.size%0x1000 ||
            (p.type==0 && p.source%0x10000)) return false;
        for (unsigned i=0;i<count;i++) if (!strcmp(p.label,all[i].label) ||
            overlap(p.source,p.size,all[i].source,all[i].size)) return false;
        all[count++]=p;
    }
    for (unsigned i=0;i<count;i++) {
        install_part_t p=all[i];
        if (!strcmp(p.label,"recovery")) {
            if (p.type!=0 || p.subtype!=0x20) return false;
            continue;
        }
        if (!strcmp(p.label,"netcfg")) {
            if (p.type!=1 || p.subtype!=2) return false;
            continue;
        }
        if (p.type==0 && p.source==0x10000 && (p.subtype==0 || p.subtype==0x10)) {
            main=true; p.subtype=0;
            if (p.size>INSTALL_APP_LIMIT) p.size=INSTALL_APP_LIMIT;
            plan->app_size=p.size;
        } else if (p.type==0 && (p.subtype<0x10 || p.subtype>0x1f)) return false;
        if (p.type==1 && p.subtype==2 && !strcmp(p.label,"nvs")) nvs=true;
        if (p.type==1 && p.subtype==0) p.copy=false;
        if (p.target+p.size>INSTALL_DATA_END) {
            if (p.type==0) return false;
            p.target=0; /* relocate data by partition label, after retaining other addresses */
        }
        plan->parts[plan->count++]=p;
    }
    if (!main || !nvs || plan->count+2>=INSTALL_MAX_PARTS) return false;
    for (unsigned i=0;i<plan->count;i++) {
        install_part_t *p=&plan->parts[i];
        if (p->target) continue;
        uint32_t target=0x10000;
        for (;;) {
            uint32_t next=target;
            for (unsigned j=0;j<plan->count;j++) {
                install_part_t *q=&plan->parts[j];
                if (q->target && overlap(target,p->size,q->target,q->size))
                    if (q->target+q->size>next) next=q->target+q->size;
            }
            if (next==target) break;
            target=next;
            if (target>INSTALL_DATA_END) return false;
        }
        if (p->size>INSTALL_DATA_END-target) return false;
        p->target=target;
    }
    memset(plan->table,0xff,sizeof(plan->table));
    for (unsigned i=0;i<plan->count;i++) encode(plan->table+i*32,&plan->parts[i]);
    const install_part_t net={.target=0x6bc000,.size=0x4000,.type=1,.subtype=2,.label="netcfg"};
    const install_part_t rec={.target=0x6c0000,.size=0x140000,.type=0,.subtype=0x20,.label="recovery"};
    encode(plan->table+plan->count*32,&net);
    encode(plan->table+(plan->count+1)*32,&rec);
    plan->table[(plan->count+2)*32]=0xeb; plan->table[(plan->count+2)*32+1]=0xeb;
    return true;
}
