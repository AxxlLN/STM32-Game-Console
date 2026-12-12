#ifndef CONSOLE_GAME_FIXTURE_H
#define CONSOLE_GAME_FIXTURE_H
#include "elf.h"
#include <string.h>

enum { FIXTURE_BYTES=140 };
static void word(uint8_t *p,uint32_t value)
{
    for (unsigned i=0;i<4;++i) p[i]=(uint8_t)(value>>(i*8U));
}
static void game_fixture(uint8_t *p)
{
    memset(p,0,FIXTURE_BYTES);
    memcpy(p,"\177ELF\1\1\1",7);
    word(p+16,2U|(40U<<16)); word(p+20,1); word(p+24,GAME_CODE_BASE+5U);
    word(p+28,52); word(p+36,0x05000400); word(p+40,52U|(32U<<16)); word(p+44,2);
    const uint32_t code[]={1,128,GAME_CODE_BASE,GAME_CODE_BASE,8,8,5,4};
    const uint32_t data[]={1,136,GAME_DATA_BASE,GAME_DATA_BASE,4,8,6,4};
    for (unsigned i=0;i<8;++i) { word(p+52+i*4,code[i]); word(p+84+i*4,data[i]); }
    word(p+128,GAME_ABI_MAGIC);
    word(p+132,0x47704770);
    word(p+136,0xdeadbeef);
}
#endif
