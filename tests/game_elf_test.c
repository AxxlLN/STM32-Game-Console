#include "game_fixture.h"
#include <assert.h>
#include <stdio.h>

static uint8_t source[65536], memory[GAME_IMAGE_BYTES];
static uint32_t length=FIXTURE_BYTES;
static bool fail_data,fail_read;
static unsigned writes;

static bool read_at(void *context,uint32_t offset,void *out,uint32_t size)
{
    (void)context;
    if (fail_read || offset>length || size>length-offset) return false;
    memcpy(out,source+offset,size);
    return true;
}
static bool write_at(void *context,uint32_t at,uint32_t offset,uint32_t size)
{
    ++writes;
    if (fail_data && at==GAME_DATA_BASE) return false;
    assert(at>=GAME_CODE_BASE && size<=sizeof memory-(at-GAME_CODE_BASE));
    return read_at(context,offset,memory+(at-GAME_CODE_BASE),size);
}
static void zero(void *context,uint32_t at,uint32_t size)
{
    (void)context;
    assert(at>=GAME_CODE_BASE && size<=sizeof memory-(at-GAME_CODE_BASE));
    memset(memory+(at-GAME_CODE_BASE),0,size);
}
static void reject(uint32_t offset,uint32_t value,unsigned expected)
{
    GameImage plan;
    game_fixture(source);
    word(source+offset,value);
    assert(game_elf_validate(&plan,read_at,NULL,length,0)==expected);
    assert(plan.count==0 && plan.entry==0 && !writes);
}
int main(int argc,char **argv)
{
    GameImage plan;
    if (argc==2) {
        FILE *file=fopen(argv[1],"rb");
        assert(file);
        length=(uint32_t)fread(source,1,sizeof source,file);
        assert(!ferror(file) && feof(file));
        fclose(file);
        assert(game_elf_validate(&plan,read_at,NULL,length,4)==GAME_ELF_OK);
        assert(plan.count==2);
        assert(game_elf_load(&plan,write_at,zero,NULL)==GAME_ELF_OK);
        return 0;
    }
    reject(0,0,GAME_ELF_HEADER);
    reject(16,2U|(62U<<16),GAME_ELF_HEADER);
    reject(16,3U|(40U<<16),GAME_ELF_HEADER);
    reject(36,0x05000200U,GAME_ELF_ABI);
    reject(28,UINT32_MAX-3U,GAME_ELF_TABLE);
    reject(44,0xffff,GAME_ELF_TABLE);
    reject(56,UINT32_MAX-3U,GAME_ELF_SEGMENT);
    reject(56,136,GAME_ELF_SEGMENT);
    reject(68,9,GAME_ELF_SEGMENT);
    reject(72,UINT32_MAX,GAME_ELF_RANGE);
    reject(76,7,GAME_ELF_SEGMENT);
    reject(80,3,GAME_ELF_SEGMENT);
    reject(84,3,GAME_ELF_SEGMENT);
    reject(92,0x08000000,GAME_ELF_SEGMENT);
    reject(24,GAME_CODE_BASE+4U,GAME_ELF_ENTRY);
    reject(24,GAME_CODE_BASE+9U,GAME_ELF_ENTRY);
    reject(24,GAME_DATA_BASE+1U,GAME_ELF_ENTRY);
    reject(128,0,GAME_ELF_ABI);
    game_fixture(source);
    word(source+92,GAME_CODE_BASE+4U);
    word(source+96,GAME_CODE_BASE+4U);
    assert(game_elf_validate(&plan,read_at,NULL,length,0)==GAME_ELF_OVERLAP);
    word(source+92,0x08000000U); word(source+96,0x08000000U);
    assert(game_elf_validate(&plan,read_at,NULL,length,0)==GAME_ELF_RANGE);
    game_fixture(source);
    assert(game_elf_validate(&plan,read_at,NULL,51,0)==GAME_ELF_HEADER);
    assert(game_elf_validate(&plan,read_at,NULL,length,GAME_ARENA_BYTES+1U)==GAME_ELF_MEMORY);
    fail_read=true;
    assert(game_elf_validate(&plan,read_at,NULL,length,0)==GAME_ELF_IO);
    fail_read=false;
    assert(game_elf_validate(&plan,read_at,NULL,length,GAME_ARENA_BYTES)==GAME_ELF_OK);
    memset(memory,0x5a,sizeof memory);
    fail_data=true;
    assert(game_elf_load(&plan,write_at,zero,NULL)==GAME_ELF_IO);
    for (unsigned i=0;i<8;++i) assert(!memory[i] && !memory[GAME_SEGMENT_BYTES+i]);
    fail_data=false;
    for (unsigned run=0;run<2;++run) {
        memset(memory+GAME_SEGMENT_BYTES+4,0xff,4);
        assert(game_elf_load(&plan,write_at,zero,NULL)==GAME_ELF_OK);
        assert(!memcmp(memory,source+128,8));
        assert(!memcmp(memory+GAME_SEGMENT_BYTES,source+136,4));
        for (unsigned i=4;i<8;++i) assert(!memory[GAME_SEGMENT_BYTES+i]);
        assert(memory[GAME_SEGMENT_BYTES+8]==0x5a);
    }
}
