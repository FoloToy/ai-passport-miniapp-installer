#include "install_layout.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t table[INSTALL_TABLE_SIZE];
static void put32(uint8_t *p,unsigned v) { for(unsigned i=0;i<4;i++) p[i]=v>>(8*i); }
static void entry(unsigned i,unsigned type,unsigned sub,unsigned offset,unsigned size,const char *name)
{
    uint8_t *p=table+i*32; memset(p,0,32);p[0]=0xaa;p[1]=0x50;p[2]=type;p[3]=sub;
    put32(p+4,offset);put32(p+8,size);strcpy((char*)p+12,name);
    table[(i+1)*32]=0xeb;table[(i+1)*32+1]=0xeb;
}
static void base(void)
{
    memset(table,0xff,sizeof(table));
    entry(0,1,2,0x9000,0x6000,"nvs");entry(1,1,1,0xf000,0x1000,"phy_init");
    entry(2,0,0,0x10000,0x300000,"factory");
}
static const install_part_t *find(const install_layout_t *p,const char *name)
{
    for(unsigned i=0;i<p->count;i++)if(!strcmp(p->parts[i].label,name))return &p->parts[i];
    return NULL;
}
int main(void)
{
    install_layout_t p;
    /* Small app: the identity stays in place and other addresses are kept. */
    base();entry(3,1,0,0x310000,0x2000,"otadata");entry(4,1,2,0x356000,0x4000,"cardid");
    entry(5,0,0x10,0x360000,0x300000,"ota_0");entry(6,1,2,0x660000,0x4000,"store");
    entry(7,0,0x20,0x700000,0x100000,"recovery");
    assert(install_layout_build_for_app(table,0x10000,0x200000,0x210000,&p) && !p.vault_identity);
    assert(!find(&p,"otadata")->copy && find(&p,"cardid")->preserve);
    assert(find(&p,"ota_0")->target==0x360000 && find(&p,"store")->target==0x660000);
    /* No identity entry: one is added. */
    base();assert(install_layout_build(table,&p) && find(&p,"legacy_cardid")->preserve);
    assert(find(&p,"legacy_cardid")->target==PASSPORT_ID_START);
    /* The vault is used exactly when the app no longer fits below the identity. */
    base();entry(2,0,0,0x10000,0x7f0000,"factory");
    assert(install_layout_build_for_app(table,0x10000,INSTALL_DIRECT_APP_LIMIT,0x400000,&p));
    assert(!p.vault_identity && p.app_size==INSTALL_DIRECT_APP_LIMIT);
    assert(install_layout_build_for_app(table,0x10000,INSTALL_DIRECT_APP_LIMIT+1,0x400000,&p));
    assert(p.vault_identity && p.app_size==INSTALL_APP_LIMIT && !find(&p,"legacy_cardid"));
    assert(!install_layout_build_for_app(table,0x10000,INSTALL_APP_LIMIT+1,0x700000,&p));
    /* Data partitions past the usable range move; data that cannot fit is refused. */
    base();entry(3,1,0x82,0x6b0000,0x100000,"assets");
    assert(install_layout_build_for_app(table,0x10000,0x2f0000,0x7b0000,&p));
    assert(install_writable(find(&p,"assets")->target,0x100000));
    base();entry(3,1,0x82,0x310000,0x4f0000,"assets");
    assert(!install_layout_build_for_app_ex(table,0x10000,0x2f0000,0x800000,15,true,&p));
    /* The same partition, empty, is shrunk instead. */
    assert(install_layout_build_for_app_ex(table,0x10000,0x2f0000,0x300000,7,true,&p));
    assert(find(&p,"assets")->size<0x4f0000 && !find(&p,"assets")->copy);
    /* App at 0x20000 and a 16 MiB table with an empty tail. */
    base();entry(2,0,0x10,0x20000,0x3f0000,"ota_0");entry(3,0,0x11,0x410000,0x3f0000,"ota_1");
    entry(4,1,0x82,0x800000,0x800000,"assets");
    assert(install_layout_build_for_app(table,0x20000,0x3ea8a0,0x40a8a0,&p));
    assert(p.vault_identity && find(&p,"ota_0")->target==0x10000 && !find(&p,"assets"));
    /* Malformed tables. */
    base();entry(3,1,2,0x300000,0x4000,"store");assert(!install_layout_build(table,&p));
    base();entry(3,1,2,0x310000,0x4000,"nvs");assert(!install_layout_build(table,&p));
    base();table[28]=1;assert(!install_layout_build(table,&p));

    assert(install_writable(0x9000,0x1000) && install_writable(0x35a000,0x35a000));
    assert(!install_writable(0x8000,0x1000) && !install_writable(0x10000,0x346001));
    assert(!install_writable(0x356000,0x1000) && install_writable_vaulted(0x356000,0x1000));
    assert(install_writable_vaulted(0x10000,0x6a4000) && !install_writable_vaulted(0x10000,0x6a5000));
    assert(!install_writable_vaulted(0x6b4000,0x1000) && !install_writable_vaulted(0x10000,0));
    assert(!install_writable_vaulted(0x10000,0xfffff000u));
    puts("Recovery layout tests: PASS");
    return 0;
}
