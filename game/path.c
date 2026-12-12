#include "internal.h"
#include <string.h>

bool game_relative_path(const char *path)
{
    if (!path || !*path) return false;
    unsigned n=0;
    char last=0;
    for (unsigned i=0;i<sizeof game_io.name;++i) {
        unsigned c=(unsigned char)path[i];
        if (!c || c=='/') {
            if (!n || last=='.' || last==' ') return false;
            if (!c) return true;
            n=0;
        } else {
            if (c<32 || strchr("\\:\"*?<>|",c)) return false;
            ++n;
        }
        last=(char)c;
    }
    return false;
}
