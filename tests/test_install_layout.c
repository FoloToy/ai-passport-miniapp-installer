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
int main(void)
{
    install_layout_t p;
    base();entry(3,1,0,0x310000,0x2000,"otadata");entry(4,1,2,0x356000,0x4000,"cardid");
    entry(5,0,0x10,0x360000,0x300000,"ota_0");entry(6,1,2,0x660000,0x4000,"store");
    entry(7,0,0x20,0x700000,0x100000,"recovery");
    assert(install_layout_build(table,&p));assert(p.count==7);assert(!p.parts[3].copy);
    assert(p.parts[5].target==0x360000 && p.parts[5].size==0x300000);
    assert(p.parts[6].target==0x660000);
    base();entry(2,0,0,0x10000,0x7ec000,"factory");entry(3,1,2,0x7fc000,0x4000,"cardid");
    assert(install_layout_build(table,&p));assert(p.app_size==0x600000);assert(p.parts[3].target==0x610000);
    base();entry(3,1,0x82,0x310000,0x100000,"assets");assert(install_layout_build(table,&p));
    entry(3,1,0x82,0x310000,0x4f0000,"assets");assert(!install_layout_build(table,&p));
    base();entry(3,1,2,0x300000,0x4000,"store");assert(!install_layout_build(table,&p));
    base();entry(3,1,2,0x310000,0x4000,"nvs");assert(!install_layout_build(table,&p));
    base();table[28]=1;assert(!install_layout_build(table,&p));
    base();entry(3,0,0x10,0x360000,0x400000,"ota_0");assert(!install_layout_build(table,&p));
    assert(install_writable(0x9000,0x1000) && install_writable(0x10000,0x6a8000));
    assert(!install_writable(0x8000,0x1000) && !install_writable(0x6b8000,0x1000));
    assert(!install_writable(0x6b7000,0x2000) && !install_writable(0x10000,0));
    assert(!install_writable(0x10000,0xfffff000u));
    puts("Recovery layout tests: PASS");
    return 0;
}
