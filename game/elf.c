#include "elf.h"
#include <string.h>

static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0]|(uint32_t)p[1]<<8; }
static uint32_t u32(const uint8_t *p) { return u16(p)|u16(p+2)<<16; }

static bool fits(uint32_t start,uint32_t size,uint32_t bound)
{
    return start<=bound && size<=bound-start;
}

unsigned game_elf_validate(GameImage *out,GameRead read,void *ctx,uint32_t bytes,uint32_t arena)
{
    uint8_t h[52];
    GameImage image={0};
    *out=image;
    if (arena>GAME_ARENA_BYTES) return GAME_ELF_MEMORY;
    if (bytes<sizeof h) return GAME_ELF_HEADER;
    if (!read(ctx,0,h,sizeof h)) return GAME_ELF_IO;
    if (memcmp(h,"\177ELF\1\1\1\0",8) || h[8] || u16(h+16)!=2 || u16(h+18)!=40 ||
        u32(h+20)!=1 || u16(h+40)!=52) return GAME_ELF_HEADER;
    /* EABI5 hard-float. Reject BE8, soft-float, and other execution flags. */
    if (u32(h+36)!=UINT32_C(0x05000400)) return GAME_ELF_ABI;
    uint32_t ph=u32(h+28), count=u16(h+44);
    if (ph<52 || ph%4U || u16(h+42)!=32 || !count || count>8 || !fits(ph,count*32,bytes))
        return GAME_ELF_TABLE;
    image.entry=u32(h+24);
    uint32_t entry=image.entry&~1U;
    bool executable=false, writable=false, entry_valid=false;
    uint32_t code_offset=0;
    for (uint32_t i=0;i<count;++i) {
        uint8_t p[32];
        if (!read(ctx,ph+i*32,p,sizeof p)) return GAME_ELF_IO;
        uint32_t type=u32(p), offset=u32(p+4), address=u32(p+8), filesz=u32(p+16), memsz=u32(p+20);
        uint32_t flags=u32(p+24), align=u32(p+28);
        if (!type) continue;
        if (type!=1 || (flags!=5 && flags!=6)) return GAME_ELF_SEGMENT;
        if (!memsz && !filesz) continue;
        if (image.count==2 || filesz>memsz ||
            !fits(offset,filesz,bytes) || address!=u32(p+12) || (address&3U) ||
            (align>1 && ((align&(align-1U)) || ((offset^address)&(align-1U)))))
            return GAME_ELF_SEGMENT;
        for (uint32_t j=0;j<image.count;++j) {
            GameSegment other=image.segment[j];
            if (address>=other.address?address-other.address<other.memsz:other.address-address<memsz)
                return GAME_ELF_OVERLAP;
        }
        uint32_t base=flags==5?GAME_CODE_BASE:GAME_DATA_BASE;
        if (address<base || !fits(address-base,memsz,GAME_SEGMENT_BYTES)) return GAME_ELF_RANGE;
        if ((flags==5 && executable) || (flags==6 && writable)) return GAME_ELF_SEGMENT;
        if (flags==5) {
            executable=true;
            code_offset=offset;
            entry_valid=(image.entry&1U) && entry>=address && entry-address>=4U &&
                fits(entry-address,2,filesz);
        } else writable=true;
        image.segment[image.count++]=(GameSegment){offset,address,filesz,memsz};
    }
    if (!entry_valid) return GAME_ELF_ENTRY;
    uint8_t magic[4];
    if (!read(ctx,code_offset,magic,sizeof magic)) return GAME_ELF_IO;
    if (u32(magic)!=GAME_ABI_MAGIC) return GAME_ELF_ABI;
    *out=image;
    return GAME_ELF_OK;
}

/* A validated plan is private to the loader. Failed partial loads are scrubbed. */
unsigned game_elf_load(const GameImage *image,GameWrite write,GameZero zero,void *ctx)
{
    for (uint32_t i=0;i<image->count;++i) {
        GameSegment s=image->segment[i];
        if (s.filesz && !write(ctx,s.address,s.offset,s.filesz)) {
            for (uint32_t j=0;j<image->count;++j)
                zero(ctx,image->segment[j].address,image->segment[j].memsz);
            return GAME_ELF_IO;
        }
        if (s.memsz>s.filesz) zero(ctx,s.address+s.filesz,s.memsz-s.filesz);
    }
    return GAME_ELF_OK;
}
