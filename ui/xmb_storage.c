#include "xmb_storage.h"
#include <string.h>

enum { CATALOG_SCAN_LIMIT=64 };
#ifdef CONSOLE_RTOS
#define STORAGE_SCRATCH __attribute__((section(".rtos_ram.xmb")))
#else
#define STORAGE_SCRATCH
#endif
static STORAGE_SCRATCH char scratch[STORAGE_PATH];
static STORAGE_SCRATCH char metadata[XMB_MANIFEST_BYTES+1];
static STORAGE_SCRATCH StorageEntry entry;

static StorageResult read_prefix(const char *path,void *bytes,size_t capacity,size_t *count)
{
    StorageHandle handle;
    StorageResult result=storage_open(&handle,path,ST_READ);
    if (result!=ST_OK) return result;
    result=storage_read(handle,bytes,capacity,count);
    StorageResult close=storage_close(handle);
    if (close!=ST_OK) {
        storage_detach();
        if (result==ST_OK) result=close;
    }
    return result;
}

static StorageResult game_metadata(XmbGame *game)
{
    if (!xmb_join(scratch,game->path,"manifest.json")) return ST_PATH;
    size_t bytes;
    StorageResult result=read_prefix(scratch,metadata,sizeof metadata,&bytes);
    if (result!=ST_OK) return result;
    if (!xmb_manifest_parse(&game->manifest,metadata,bytes)) return ST_INVALID;
    if (!xmb_join(scratch,game->path,game->manifest.executable)) return ST_PATH;
    uint8_t header[52];
    result=read_prefix(scratch,header,sizeof header,&bytes);
    if (result!=ST_OK) return result;
    /* Recognize the package format. Stage 21 must independently validate all ELF headers. */
    if (bytes!=sizeof header || memcmp(header,"\177ELF\1\1\1",7) ||
        (header[16]!=2 && header[16]!=3) || header[17] || header[18]!=40 || header[19] ||
        header[20]!=1 || header[21] || header[22] || header[23] ||
        header[40]!=sizeof header || header[41]) return ST_INVALID;
    return ST_OK;
}

static bool bad_package(StorageResult error)
{
    return error==ST_NOT_FOUND || error==ST_INVALID || error==ST_PATH ||
           error==ST_NAME_LONG || error==ST_ACCESS;
}

static StorageResult scan_games(StorageHandle directory,XmbCatalog *catalog,void (*yield)(void))
{
    for (unsigned i=0;i<CATALOG_SCAN_LIMIT;++i) {
        StorageResult result=storage_directory_next(directory,&entry);
        if (result==ST_EOF) return ST_OK;
        if (result==ST_NAME_LONG) {
            ++catalog->rejected;
            if (yield && (i&3U)==3U) yield();
            continue;
        }
        if (result!=ST_OK) return result;
        if (entry.directory) {
            if (catalog->count==XMB_GAMES) { catalog->limited=true; return ST_OK; }
            XmbGame *game=&catalog->games[catalog->count];
            result=xmb_join(game->path,"/games",entry.name)?game_metadata(game):ST_PATH;
            if (result==ST_OK) {
                unsigned i=catalog->count++;
                while (i && xmb_name_compare(catalog->games[i].manifest.name,catalog->games[i-1].manifest.name)<0) {
                    XmbGame current=catalog->games[i];
                    catalog->games[i]=catalog->games[i-1];
                    catalog->games[--i]=current;
                }
            }
            else if (bad_package(result)) ++catalog->rejected;
            else return result;
        }
        if (yield && (i&3U)==3U) yield();
    }
    catalog->limited=true;
    return ST_OK;
}

static StorageResult list_directory(StorageHandle directory,unsigned offset,XmbDirectory *page,void (*yield)(void))
{
    for (unsigned i=0;i<=offset+XMB_PAGE;++i) {
        StorageResult result=storage_directory_next(directory,&entry);
        if (result==ST_EOF) return ST_OK;
        if (result!=ST_OK) return result;
        if (i>=XMB_LIST_LIMIT) { page->limited=true; return ST_OK; }
        if (page->count==XMB_PAGE) {
            page->more=xmb_page_more(offset,page->count);
            return ST_OK;
        }
        if (i>=offset) page->entries[page->count++]=entry;
        if (yield && (i&7U)==7U) yield();
    }
    return ST_OK;
}

static STORAGE_SCRATCH uint8_t bitmap_row[XMB_BMP_MAX_WIDTH*3U];
static const char *const settings_paths[]={"/system/config/.xmb-a.dat","/system/config/.xmb-b.dat"};

static StorageResult load_settings(XmbPreferences *prefs,uint32_t *seq,int *last)
{
    *prefs=(XmbPreferences){0};
    *last=-1;
    *seq=0;
    StorageResult error=ST_OK;
    for (int i=0;i<2;++i) {
        uint8_t raw[XMB_PREF_BYTES+1];
        size_t bytes=0;
        XmbPreferences value;
        uint32_t version;
        StorageResult status=read_prefix(settings_paths[i],raw,sizeof raw,&bytes);
        if (status==ST_OK && !xmb_preferences_unpack(&value,&version,raw,bytes)) status=ST_INTEGRITY;
        if (status==ST_OK && (*last<0 || xmb_sequence_after(version,*seq))) {
            *prefs=value;
            *last=i;
            *seq=version;
        } else if (status!=ST_OK && status!=ST_NOT_FOUND && (error==ST_OK || error==ST_INTEGRITY))
            error=status;
    }
    return *last<0?error:ST_OK;
}

static StorageResult save_settings(const XmbPreferences *prefs)
{
    if (!xmb_preferences_valid(prefs)) return ST_INVALID;
    XmbPreferences previous;
    uint32_t seq;
    int last;
    StorageResult result=load_settings(&previous,&seq,&last);
    if (result!=ST_OK && result!=ST_INTEGRITY) return result;
    if (last>=0 && !memcmp(&previous,prefs,offsetof(XmbPreferences,wallpaper_path)) && !strcmp(previous.wallpaper_path,prefs->wallpaper_path)) return ST_OK;
    result=storage_mkdir("/system");
    if (result!=ST_OK && result!=ST_EXISTS) return result;
    result=storage_mkdir("/system/config");
    if (result!=ST_OK && result!=ST_EXISTS) return result;
    const char *target=settings_paths[last==0?1:0];
    StorageHandle file;
    result=storage_open(&file,target,ST_CREATE_NEW);
    if (result==ST_EXISTS) {
        StorageEntry info;
        result=storage_stat(target,&info);
        if (result!=ST_OK) return result;
        if (info.directory) return ST_ACCESS;
        if (info.size>XMB_PREF_BYTES) {
            /* Only the inactive, reserved slot is ever replaced. */
            result=storage_remove(target);
            if (result!=ST_OK) return result;
            result=storage_open(&file,target,ST_CREATE_NEW);
        } else result=storage_open(&file,target,ST_UPDATE);
    }
    if (result!=ST_OK) return result;
    uint8_t raw[XMB_PREF_BYTES];
    xmb_preferences_pack(raw,prefs,seq+1U);
    size_t wrote=0;
    result=storage_write(file,raw,sizeof raw,&wrote);
    if (result==ST_OK) result=wrote==sizeof raw?storage_sync(file):ST_NO_SPACE;
    StorageResult closed=storage_close(file);
    if (closed!=ST_OK) {
        storage_detach();
        if (result==ST_OK) result=closed;
    }
    if (result!=ST_OK) return result;
    uint8_t readback[XMB_PREF_BYTES+1];
    size_t bytes=0;
    result=read_prefix(target,readback,sizeof readback,&bytes);
    if (result==ST_OK && (bytes!=sizeof raw || memcmp(raw,readback,sizeof raw))) return ST_INTEGRITY;
    return result;
}

static StorageResult photo_strip(const XmbStorageRequest *q,XmbPhotoStrip *strip,void (*yield)(void))
{
    StorageHandle file;
    StorageResult status=storage_open(&file,q->path,ST_READ);
    if (status!=ST_OK) return status;
    uint32_t bytes=0;
    XmbBitmap bmp;
    size_t have=0;
    uint8_t header[66];
    status=storage_size(file,&bytes);
    if (status==ST_OK) status=storage_read(file,header,sizeof header,&have);
    if (status==ST_OK && !xmb_bitmap_parse(&bmp,header,have,bytes)) status=ST_INVALID;
    if (status==ST_OK && q->operation!=XMB_STORAGE_PHOTO) xmb_bitmap_cover(&bmp);
    if (status==ST_OK && q->offset>=bmp.out_height) status=ST_INVALID;
    if (status==ST_OK && q->operation!=XMB_STORAGE_WALL_CHECK) {
        strip->width=bmp.out_width;
        strip->height=bmp.out_height;
        strip->first=q->offset;
        uint32_t last=UINT32_MAX;
        for (unsigned i=q->offset;i<bmp.out_height && strip->rows<XMB_PHOTO_ROWS;++i) {
            uint32_t at=xmb_bitmap_row(&bmp,i);
            if (at!=last) {
                status=storage_seek(file,at,ST_SEEK_SET);
                if (status==ST_OK) status=storage_read(file,bitmap_row,bmp.stride,&have);
                if (status==ST_OK && have!=bmp.stride) status=ST_IO;
                if (status!=ST_OK) break;
                last=at;
            }
            xmb_bitmap_scale_row(&bmp,strip->pixels[strip->rows++],bitmap_row);
            if (yield && (i&3U)==3U) yield();
        }
    }
    StorageResult closed=storage_close(file);
    if (closed!=ST_OK) {
        storage_detach();
        if (status==ST_OK) status=closed;
    }
    return status;
}

static int sort_direction(const char *a,const char *b,bool reverse)
{
    int order=xmb_name_compare(a,b);
    return reverse?(order<0?1:order>0?-1:0):order;
}

static StorageResult sorted_page(StorageHandle dir,const XmbStorageRequest *q,
                                 XmbDirectory *page,void (*yield)(void))
{
    unsigned eligible=0, examined=0;
    for (;examined<1024U;++examined) {
        StorageResult status=storage_directory_next(dir,&entry);
        if (status==ST_EOF) break;
        if (status!=ST_OK && status!=ST_NAME_LONG) return status;
        if (yield && (examined&31U)==31U) yield();
        if (status==ST_NAME_LONG || !xmb_media_visible(q->category,&entry) ||
            (*q->anchor && sort_direction(entry.name,q->anchor,q->reverse)<=0)) continue;
        ++eligible;
        unsigned index=0;
        while (index<page->count &&
               sort_direction(page->entries[index].name,entry.name,q->reverse)<=0) ++index;
        if (index==XMB_PAGE) continue;
        if (page->count<XMB_PAGE) ++page->count;
        for (unsigned i=page->count-1U;i>index;--i) page->entries[i]=page->entries[i-1U];
        page->entries[index]=entry;
    }
    page->more=eligible>XMB_PAGE;
    page->limited=examined==1024U;
    if (q->reverse)
        for (unsigned i=0;i<page->count/2;++i) {
            unsigned other=page->count-1U-i;
            entry=page->entries[i];
            page->entries[i]=page->entries[other];
            page->entries[other]=entry;
        }
    return ST_OK;
}

void xmb_storage_execute(const XmbStorageRequest *request,XmbStorageReply *reply,void (*yield)(void))
{
    memset(reply,0,sizeof *reply);
    reply->status.operation=request->operation;
    if (!storage_get_status()) { reply->status.result=ST_NOT_MOUNTED; return; }
    if (!memchr(request->path,0,sizeof request->path)) { reply->status.result=ST_INVALID; return; }
    switch (request->operation) {
    case XMB_STORAGE_PREF_LOAD: {
        uint32_t seq;
        int last;
        reply->status.result=load_settings(&reply->prefs,&seq,&last);
        reply->status.persisted=last>=0;
        return;
    }
    case XMB_STORAGE_PREF_SAVE:
        memcpy(&reply->prefs,request->prefs,sizeof request->prefs);
        strcpy(reply->prefs.wallpaper_path,request->path);
        reply->status.result=save_settings(&reply->prefs);
        return;
    case XMB_STORAGE_PHOTO: case XMB_STORAGE_WALLPAPER: case XMB_STORAGE_WALL_CHECK:
        reply->status.result=photo_strip(request,&reply->photo,yield);
        return;
    case XMB_STORAGE_GAME:
        strcpy(reply->game.path,request->path);
        reply->status.result=game_metadata(&reply->game);
        return;
    default: break;
    }
    bool media=request->operation==XMB_STORAGE_MEDIA;
    bool games=request->operation==XMB_STORAGE_CATALOG;
    if (!games && ((!media && (request->operation!=XMB_STORAGE_DIRECTORY || request->offset>=XMB_LIST_LIMIT)) ||
                   (media && (request->category>=XMB_SYSTEM || !memchr(request->anchor,0,sizeof request->anchor))) ||
                   !memchr(request->path,0,sizeof request->path))) {
        reply->status.result=ST_INVALID;
        return;
    }
    StorageHandle directory;
    reply->status.result=storage_directory_open(&directory,games?"/games":request->path);
    if ((media || games) && reply->status.result==ST_NOT_FOUND) reply->status.result=ST_OK;
    else if (reply->status.result==ST_OK) {
        reply->status.result=games?scan_games(directory,&reply->catalog,yield):
                           media?sorted_page(directory,request,&reply->directory,yield):
                           list_directory(directory,request->offset,&reply->directory,yield);
        StorageResult close=storage_directory_close(directory);
        if (close!=ST_OK) {
            storage_detach();
            if (reply->status.result==ST_OK) reply->status.result=close;
        }
    }
}
