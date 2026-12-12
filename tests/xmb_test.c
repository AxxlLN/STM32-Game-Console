#include "xmb_render.h"
#include "xmb_storage.h"
#include "locale.h"
#include "overlay.h"
#include "persistence.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static bool mounted;
static bool games, missing, no_games, invalid, read_error, close_error, pictures, partial_write;
static uint8_t settings_data[2][XMB_PREF_BYTES+16];
static size_t settings_len[2];
static const char *const pictures_names[]={
    "z.bmp","y.png","c.JPEG","v.bmp","a.bmp","n.txt","u.bmp","T.bmp","b.bmp","m.bmp","Directory"
};
static uint8_t photo_file[62]={'B','M',[10]=54,[14]=40,[18]=2,[22]=1,[26]=1,[28]=24,
                             [56]=255,[58]=255};
static unsigned position, yields, photo_position;
static unsigned entries_count=300;
static const char valid_json[]="{\"name\":\"Sea & Sky\",\"version\":\"1.0\",\"description\":\"Test\\nEscape\","
    "\"executable\":\"test.ELF\",\"icon\":\"icon.bmp\",\"format\":\"elf\"}";
static XmbStorageReply reply;

bool storage_get_status(void) { return mounted; }
void storage_detach(void) { mounted=false; }

StorageResult storage_directory_open(StorageHandle *handle,const char *path)
{
    games=!strcmp(path,"/games");
    pictures=!strcmp(path,"/pictures");
    if (games && missing) return ST_NOT_FOUND;
    *handle=1;
    position=0;
    return ST_OK;
}

StorageResult storage_directory_next(StorageHandle handle, StorageEntry *entry)
{
    assert(handle==1);
    if (read_error) return ST_CRC;
    if (pictures) {
        if (position>=sizeof pictures_names/sizeof *pictures_names) return ST_EOF;
        entry->directory=position==10;
        entry->size=1000+position;
        strcpy(entry->name,pictures_names[position++]);
        return ST_OK;
    }
    if (position++>=(games?(no_games?0U:2U):entries_count)) return ST_EOF;
    entry->directory=games;
    entry->size=1234;
    if (games) strcpy(entry->name,position==1?"sea":"bad");
    else {
        memset(entry->name,'s',sizeof entry->name-1);
        entry->name[sizeof entry->name-1]=0;
    }
    return ST_OK;
}

StorageResult storage_directory_close(StorageHandle handle)
{
    assert(handle==1);
    return close_error?ST_IO:ST_OK;
}

StorageResult storage_open(StorageHandle *handle,const char *path,StorageMode mode)
{
    if (!strcmp(path,"/pictures/a.bmp")) {
        assert(mode==ST_READ);
        photo_position=0; *handle=4; return ST_OK;
    }
    if (!strncmp(path,"/system/config/.xmb-",20)) {
        unsigned i=path[20]=='a'?0:1;
        if (mode==ST_CREATE_NEW && settings_len[i]) return ST_EXISTS;
        if (mode==ST_CREATE_NEW) settings_len[i]=1;
        if (!settings_len[i]) return ST_NOT_FOUND;
        *handle=5+i;
        return ST_OK;
    }
    assert(mode==ST_READ);
    if (!strcmp(path,"/games/sea/manifest.json")) *handle=2;
    else if (!strcmp(path,"/games/sea/test.ELF")) *handle=3;
    else return ST_NOT_FOUND;
    return ST_OK;
}

StorageResult storage_read(StorageHandle handle,void *data,size_t cap,size_t *done)
{
    if (handle>=5) {
        unsigned i=handle-5;
        *done=settings_len[i]<cap?settings_len[i]:cap;
        memcpy(data,settings_data[i],*done);
    } else if (handle==4) {
        *done=sizeof photo_file-photo_position;
        if (*done>cap) *done=cap;
        memcpy(data,photo_file+photo_position,*done);
        photo_position+=(unsigned)*done;
    } else if (handle==2) {
        assert(cap>XMB_MANIFEST_BYTES);
        const char *value=invalid?"{}":valid_json;
        *done=strlen(value);
        memcpy(data,value,*done);
    } else {
        assert(handle==3 && cap==52);
        uint8_t h[52]={0x7f,'E','L','F',1,1,1,[16]=2,[18]=40,[20]=1,[40]=52};
        memcpy(data,h,sizeof h);
        *done=sizeof h;
    }
    return ST_OK;
}

StorageResult storage_close(StorageHandle h) { assert(h>=2 && h<=6); return ST_OK; }
StorageResult storage_seek(StorageHandle h,int64_t at,StorageWhence mode)
{
    assert(h==4 && mode==ST_SEEK_SET && at>=0 && at<=(int64_t)sizeof photo_file);
    photo_position=(unsigned)at;
    return ST_OK;
}
StorageResult storage_size(StorageHandle h,uint32_t *bytes) { assert(h==4); *bytes=sizeof photo_file; return ST_OK; }
StorageResult storage_sync(StorageHandle h) { assert(h>=5 && h<=6); return ST_OK; }
StorageResult storage_mkdir(const char *p) { assert(!strcmp(p,"/system") || !strcmp(p,"/system/config")); return ST_EXISTS; }
StorageResult storage_stat(const char *p,StorageEntry *e)
{
    e->size=(uint32_t)settings_len[p[20]=='a'?0:1]; e->directory=false; return ST_OK;
}
StorageResult storage_remove(const char *p)
{
    settings_len[p[20]=='a'?0:1]=0; return ST_OK;
}
StorageResult storage_write(StorageHandle h,const void *p,size_t n,size_t *used)
{
    assert(h>=5 && h<=6 && n==XMB_PREF_BYTES);
    *used=partial_write?4:n;
    memcpy(settings_data[h-5],p,*used);
    if (settings_len[h-5]<*used) settings_len[h-5]=*used;
    return ST_OK;
}
static void yield(void) { ++yields; }

static XmbAction key(XmbState *state,unsigned button,uint32_t now)
{
    return xmb_move(state,(InputEvent){.button=(uint8_t)button,.type=BUTTON_PRESS},0,now);
}

static void navigation(void)
{
    XmbState x;
    xmb_init(&x);
    assert(x.screen==XMB_BOOT && x.category==XMB_GAME);
    xmb_open(&x,XMB_HOME,UINT32_MAX-10U);
    assert(xmb_offset(&x.opening,39)==8);
    assert(xmb_offset(&x.opening,139)==0);
    x.games=2;
    assert(key(&x,BUTTON_R,200)==XMB_NO_ACTION && x.selected[XMB_GAME]==2);
    assert(xmb_offset(&x.vertical,200)==68 && xmb_offset(&x.vertical,260)==17);
    key(&x,BUTTON_A,261);
    assert(x.screen==XMB_GAME_INFO);
    key(&x,BUTTON_LEFT,270);
    assert(x.category==XMB_GAME);
    assert(key(&x,BUTTON_A,271)==XMB_LAUNCH);
    assert(xmb_launch(&reply.catalog.games[0])==XMB_LOADER_UNAVAILABLE);
    xmb_dialog(&x,XMB_LOADER_UNAVAILABLE,271);
    assert(xmb_offset(&x.opening,331)==4 && xmb_offset(&x.opening,391)==0);
    key(&x,BUTTON_B,392);
    assert(x.screen==XMB_GAME_INFO);
    key(&x,BUTTON_B,393);
    assert(x.screen==XMB_HOME && x.selected[XMB_GAME]==2);
    key(&x,BUTTON_RIGHT,400);
    assert(x.category==XMB_SYSTEM && xmb_offset(&x.horizontal,400)==65);
    assert(xmb_offset(&x.horizontal,490)==16 && xmb_offset(&x.horizontal,580)==0);
    for (unsigned i=0;i<200;++i) key(&x,BUTTON_RIGHT,401+i);
    assert(x.category==XMB_SYSTEM);
    for (unsigned i=0;i<200;++i) key(&x,BUTTON_LEFT,800+i);
    assert(x.category==XMB_SETTINGS && xmb_offset(&x.horizontal,980)>=-130);
    assert(key(&x,BUTTON_A,1001)==XMB_OPEN_SETTING);
    xmb_open(&x,XMB_SETTINGS_VIEW,1001);
    InputEvent chord={.button=BUTTON_START,.type=BUTTON_PRESS};
    assert(xmb_move(&x,chord,(1U<<BUTTON_START)|(1U<<BUTTON_SELECT),1002)==XMB_NO_ACTION);
    assert(x.exit_requested && x.screen==XMB_SETTINGS_VIEW);
}

static void metadata(void)
{
    XmbManifest m;
    assert(xmb_manifest_parse(&m,valid_json,strlen(valid_json)));
    assert(!strcmp(m.description,"Test Escape") && m.sdk==0 && m.arena_bytes==0);
    const char supported[]="{\"name\":\"Demo\",\"version\":\"1\",\"sdk\":1,\"arena_bytes\":1024}";
    assert(xmb_manifest_parse(&m,supported,sizeof supported-1U));
    XmbGame runnable={.manifest=m};
    assert(runnable.manifest.arena_bytes==1024 && xmb_launch(&runnable)==XMB_MESSAGE_NONE);
    const char *malformed[]={"{}", "{\"name\":\"A\"}", "{\"name\":\"A\",\"version\":\"1\",}",
        "{\"name\":\"A\",\"version\":\"1\",\"executable\":\"../a.elf\"}",
        "{\"name\":\"A\",\"version\":\"1\",\"format\":\"bin\"}",
        "{\"name\":\"A\",\"name\":\"B\",\"version\":\"1\"}",
        "{\"name\":\"A\",\"version\":\"1\",\"sdk\":01}",
        "{\"name\":\"A\",\"version\":\"1\",\"arena_bytes\":4294967296}",
        "{\"name\":\"A\",\"version\":\"1\",\"icon\":\"a.png\"}"};
    for (unsigned i=0;i<sizeof malformed/sizeof *malformed;++i)
        assert(!xmb_manifest_parse(&m,malformed[i],strlen(malformed[i])));
    assert(!xmb_manifest_parse(&m,valid_json,XMB_MANIFEST_BYTES+1));
    char path[STORAGE_PATH]="/";
    assert(xmb_join(path,path,"Cafe") && !strcmp(path,"/Cafe"));
    assert(!xmb_join(path,path,".."));
    char line[6];
    xmb_ascii(line,sizeof line,"Résumé");
    assert(!strcmp(line,"R?..."));
    uint8_t bmp[58]={'B','M',[10]=54,[14]=40,[18]=1,[22]=1,[26]=1,[28]=24};
    unsigned w,h,start,stride;
    bool bottom;
    assert(xmb_bmp_valid(bmp,sizeof bmp,&w,&h,&start,&stride,&bottom));
    assert(w==1 && h==1 && start==54 && stride==4 && bottom);
    assert(!xmb_bmp_valid(bmp,sizeof bmp-1,&w,&h,&start,&stride,&bottom));
}

static void storage(void)
{
    XmbStorageRequest req={.operation=XMB_STORAGE_CATALOG};
    xmb_storage_execute(&req,&reply,yield);
    assert(reply.status.result==ST_NOT_MOUNTED);
    assert(xmb_storage_message(reply.status.result,true)==XMB_NO_CARD);
    mounted=missing=true;
    xmb_storage_execute(&req,&reply,yield);
    assert(reply.status.result==ST_OK && reply.catalog.count==0);
    missing=false;
    no_games=true;
    xmb_storage_execute(&req,&reply,yield);
    assert(reply.status.result==ST_OK && reply.catalog.count==0);
    no_games=false;
    xmb_storage_execute(&req,&reply,yield);
    assert(reply.status.result==ST_OK && reply.catalog.count==1 && reply.catalog.rejected==1);
    assert(!strcmp(reply.catalog.games[0].path,"/games/sea"));
    invalid=true;
    xmb_storage_execute(&req,&reply,yield);
    assert(reply.catalog.count==0 && reply.catalog.rejected==2);
    invalid=false;
    req=(XmbStorageRequest){.operation=XMB_STORAGE_DIRECTORY,.path="/",.offset=245};
    xmb_storage_execute(&req,&reply,yield);
    assert(reply.status.result==ST_OK && reply.directory.count==7 && reply.directory.more);
    assert(strlen(reply.directory.entries[0].name)==STORAGE_PATH-1);
    req.offset=252;
    xmb_storage_execute(&req,&reply,yield);
    assert(reply.directory.count==4 && !reply.directory.more && reply.directory.limited);
    assert(yields>0);
    read_error=true;
    xmb_storage_execute(&req,&reply,yield);
    assert(reply.status.result==ST_CRC && xmb_storage_message(ST_CRC,false)==XMB_READ_ERROR);
    read_error=false;
    close_error=true;
    xmb_storage_execute(&req,&reply,yield);
    assert(reply.status.result==ST_IO && !mounted);
    assert(xmb_storage_message(ST_FILESYSTEM,true)==XMB_MOUNT_ERROR);
}

static void stage201(void)
{
    XmbPreferences p={.theme=3,.language=1,.hour12=1,.overlay=2,.waves_off=1,.clock_left=1,
                      .wallpaper_system=2}, out;
    assert(xmb_wallpaper_select(&p,"/pictures/sea/Пляж.BMP"));
    assert(!xmb_wallpaper_select(&p,"/pictures/../safe.bmp"));
    assert(!xmb_wallpaper_select(&p,"/Pictures/safe.bmp"));
    assert(!xmb_wallpaper_select(&p,"/pictures/sea.jpg"));
    uint8_t raw[XMB_PREF_BYTES];
    uint32_t seq;
    xmb_preferences_pack(raw,&p,UINT32_MAX);
    assert(xmb_preferences_unpack(&out,&seq,raw,sizeof raw));
    assert(seq==UINT32_MAX && !memcmp(&p,&out,sizeof p) && xmb_sequence_after(0,seq));
    raw[4]^=1;
    assert(!xmb_preferences_unpack(&out,&seq,raw,sizeof raw));
    assert(!xmb_preferences_unpack(&out,&seq,raw,sizeof raw-1));
    uint8_t v1[16]={'X','M','B',1,3,1,3,2,4};
    uint32_t old_crc=storage_crc32(0,v1,12);
    for (unsigned i=0;i<4;++i) v1[12+i]=(uint8_t)(old_crc>>(i*8));
    assert(xmb_preferences_unpack(&out,&seq,v1,sizeof v1));
    assert(out.clock_left==0 && out.theme==3 && out.wallpaper_system==3 && !out.wallpaper_custom);
    assert(!*out.wallpaper_path && seq==4);
    xmb_wallpaper_default(&p);
    assert(p.theme==3 && p.clock_left && !p.wallpaper_custom && p.wallpaper_system==0);
    assert(xmb_wallpaper_select(&p,"/pictures/sea/Пляж.BMP"));
    XmbDate date={24,2,29,0,5};
    assert(xmb_date_valid(date));
    xmb_date_change(&date,0,1);
    assert(date.year==25 && date.day==28);
    date.day=29;
    assert(!xmb_date_valid(date));
    date.day=28;
    char text[10];
    xmb_time_text(text,date,true,true);
    assert(!strcmp(text,"12:05 AM"));
    date.hour=23;
    xmb_time_text(text,date,true,true);
    assert(!strcmp(text,"11:05 PM"));
    xmb_time_text(text,date,true,false);
    assert(!strcmp(text,"23:05"));
    xmb_time_text(text,date,false,false);
    assert(!strcmp(text,"--:--"));
    assert(!strcmp(xmb_translate(1,"Settings"),"Настройки"));
    assert(xmb_text_width("Ёжик 32")==7 && xmb_text_width("AÐ")==2);

    XmbChord chord={0};
    bool toggle;
    const unsigned l=1U<<BUTTON_L,r=1U<<BUTTON_R,s=1U<<BUTTON_SELECT;
    InputEvent e={.button=BUTTON_L,.type=BUTTON_PRESS};
    assert(!xmb_chord_event(&chord,&e,l,&toggle) && !toggle);
    e=(InputEvent){.button=BUTTON_R,.type=BUTTON_PRESS};
    assert(!xmb_chord_event(&chord,&e,l|r,&toggle) && !toggle);
    e=(InputEvent){.button=BUTTON_SELECT,.type=BUTTON_PRESS};
    assert(!xmb_chord_event(&chord,&e,l|r|s,&toggle) && toggle);
    e=(InputEvent){.button=BUTTON_R,.type=BUTTON_RELEASE};
    assert(!xmb_chord_event(&chord,&e,l|s,&toggle) && !toggle);
    e=(InputEvent){.button=BUTTON_SELECT,.type=BUTTON_RELEASE};
    assert(!xmb_chord_event(&chord,&e,0,&toggle) && !toggle);
    e=(InputEvent){.button=BUTTON_SELECT,.type=BUTTON_PRESS};
    assert(!xmb_chord_event(&chord,&e,s,&toggle));
    e.type=BUTTON_RELEASE;
    assert(xmb_chord_event(&chord,&e,0,&toggle) && e.type==BUTTON_PRESS && !toggle);

    close_error=false;
    mounted=true;
    XmbStorageRequest q={.operation=XMB_STORAGE_MEDIA,.path="/pictures",.category=XMB_PHOTO};
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_OK && reply.directory.count==XMB_PAGE && reply.directory.more);
    assert(!strcmp(reply.directory.entries[0].name,"a.bmp"));
    assert(!strcmp(reply.directory.entries[3].name,"Directory"));
    strcpy(q.anchor,reply.directory.entries[XMB_PAGE-1].name);
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_OK && reply.directory.count==3 && !reply.directory.more);
    strcpy(q.anchor,reply.directory.entries[0].name);
    q.reverse=true;
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.directory.count==XMB_PAGE && !strcmp(reply.directory.entries[0].name,"a.bmp"));
    assert(xmb_music_play("/music/x.wav")==XMB_AUDIO_OFF && xmb_music_play("")==XMB_READ_ERROR);

    q=(XmbStorageRequest){.operation=XMB_STORAGE_PHOTO,.path="/pictures/a.bmp"};
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_OK && reply.photo.rows==XMB_PHOTO_ROWS);
    assert(reply.photo.width==320 && reply.photo.height==160);
    assert(reply.photo.pixels[0][0]==0xf800 && reply.photo.pixels[0][319]==0x07e0);
    photo_file[28]=32;
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_INVALID);
    photo_file[28]=24;
    uint8_t bmp[70]={'B','M',[10]=66,[14]=40,[18]=1,[22]=255,[23]=255,[24]=255,[25]=255,
                     [26]=1,[28]=16,[30]=3,[55]=248,[58]=224,[59]=7,[62]=31,[67]=248};
    XmbBitmap bitmap;
    assert(xmb_bitmap_parse(&bitmap,bmp,sizeof bmp,sizeof bmp) && !bitmap.bottom_up);
    uint16_t row[320];
    xmb_bitmap_scale_row(&bitmap,row,bmp+66);
    assert(row[0]==0xf800 && xmb_bitmap_row(&bitmap,1)==66);
    assert(!xmb_bitmap_parse(&bitmap,bmp,sizeof bmp,68));
    bmp[55]=0;
    assert(!xmb_bitmap_parse(&bitmap,bmp,sizeof bmp,sizeof bmp));
    XmbBitmap cover={.width=80,.height=40,.offset=54,.stride=240,.bottom_up=true};
    xmb_bitmap_cover(&cover);
    assert(cover.crop_w==53 && cover.crop_x==13 && cover.crop_h==40 && cover.crop_y==0);
    assert(cover.out_height==240 && cover.out_width==320 && xmb_bitmap_row(&cover,0)==54+39*240);
    cover=(XmbBitmap){.width=40,.height=80};
    xmb_bitmap_cover(&cover);
    assert(cover.crop_x==0 && cover.crop_y==25 && cover.crop_h==30);
    q=(XmbStorageRequest){.operation=XMB_STORAGE_WALLPAPER,.path="/pictures/a.bmp"};
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_OK && reply.photo.height==240);
    q.operation=XMB_STORAGE_WALL_CHECK;
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_OK && !reply.photo.rows);
    photo_file[28]=32;
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_INVALID);
    photo_file[28]=24;
    strcpy(q.path,"/pictures/missing.bmp");
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_NOT_FOUND);

    q=(XmbStorageRequest){.operation=XMB_STORAGE_PREF_LOAD};
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_OK && reply.prefs.theme==0);
    q.operation=XMB_STORAGE_PREF_SAVE;
    memcpy(q.prefs,&p,sizeof q.prefs);
    strcpy(q.path,p.wallpaper_path);
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_OK && settings_len[0]==XMB_PREF_BYTES);
    q.prefs[0]=2;
    partial_write=true;
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_NO_SPACE);
    partial_write=false;
    q.operation=XMB_STORAGE_PREF_LOAD;
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_OK && reply.prefs.theme==3 && reply.prefs.clock_left==1 &&
           reply.prefs.wallpaper_custom && !strcmp(reply.prefs.wallpaper_path,p.wallpaper_path));
    q.operation=XMB_STORAGE_PREF_SAVE;
    settings_len[1]=sizeof settings_data[1];
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_OK && settings_len[1]==XMB_PREF_BYTES);
    q.operation=XMB_STORAGE_PREF_LOAD;
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.prefs.theme==2 && reply.prefs.clock_left==1);
    xmb_wallpaper_default(&p);
    q.operation=XMB_STORAGE_PREF_SAVE;
    memcpy(q.prefs,&p,sizeof q.prefs);
    q.path[0]=0;
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_OK);
    q.operation=XMB_STORAGE_PREF_LOAD;
    xmb_storage_execute(&q,&reply,yield);
    assert(!reply.prefs.wallpaper_custom && !reply.prefs.wallpaper_path[0] && reply.prefs.clock_left);
    settings_data[0][0]=0;
    settings_data[1][0]=0;
    xmb_storage_execute(&q,&reply,yield);
    assert(reply.status.result==ST_INTEGRITY && reply.prefs.theme==0);
}

static void persistence_and_rtc(void)
{
    XmbPersistence p={0};
    uint32_t now=UINT32_MAX-50;
    xmb_persistence_edit(&p,now);
    assert(xmb_persistence_due(&p,now));
    xmb_persistence_sent(&p);
    assert(p.dirty && !xmb_persistence_due(&p,now));
    assert(!xmb_persistence_finish(&p,ST_BUSY,now));
    assert(!xmb_persistence_due(&p,48) && xmb_persistence_due(&p,49));
    xmb_persistence_sent(&p);
    xmb_persistence_edit(&p,60);
    assert(!xmb_persistence_finish(&p,ST_OK,61) && p.dirty);
    assert(xmb_persistence_due(&p,61));
    xmb_persistence_sent(&p);
    assert(!xmb_persistence_finish(&p,ST_NOT_MOUNTED,62) && p.dirty);
    xmb_persistence_retry(&p,63);
    xmb_persistence_sent(&p);
    assert(!xmb_persistence_finish(&p,ST_OK,64) && !p.dirty);

    xmb_persistence_edit(&p,1000);
    for (unsigned i=0;i<3;++i) {
        assert(xmb_persistence_due(&p,1000U+i*250U));
        xmb_persistence_sent(&p);
        assert(xmb_persistence_finish(&p,ST_TIMEOUT,1000U+i*250U)==(i==2));
    }
    assert(p.dirty && !xmb_persistence_due(&p,3000));
    xmb_persistence_retry(&p,3000);
    assert(xmb_persistence_due(&p,3000));

    XmbDate date;
    assert(xmb_rtc_decode(&date,0x235900,0x240229,false));
    assert(date.year==24 && date.month==2 && date.day==29 && date.hour==23 && date.minute==59);
    assert(xmb_rtc_decode(&date,0,0x000229,false) && date.year==0);
    assert(!xmb_rtc_decode(&date,0x235a00,0x240229,false));
    assert(!xmb_rtc_decode(&date,0x235900,0x250229,false));
    assert(!xmb_rtc_decode(&date,0x235900,0x240229,true));
}

static void render(void)
{
    static uint8_t pixels[153600+64];
    static XmbCatalog catalog;
    static XmbDirectory directory;
    GfxSurface surface;
    assert(gfx_surface(&surface,pixels+32,153600,480,320,240,GFX_RGB565_WIRE,true));
    memset(pixels,0x5a,sizeof pixels);
    XmbView view={.catalog=&catalog,.directory=&directory,.path="/",.firmware="v0.4.0-xmb-shell",
                  .media_item=&directory.entries[0],.clock_field=-1};
    XmbState x;
    xmb_init(&x);
    xmb_paint(&surface,&x,&view,0);
    for (unsigned screen=XMB_HOME;screen<XMB_DIAGNOSTICS;++screen) {
        x.screen=(XmbScreen)screen;
        for (unsigned cat=0;cat<XMB_CATEGORIES;++cat) {
            x.category=(uint8_t)cat;
            x.games=1;
            x.selected[XMB_GAME]=1;
            xmb_paint(&surface,&x,&view,510);
        }
    }
    view.prefs=(XmbPreferences){.theme=2,.language=1,.hour12=1,.overlay=2,.waves_off=1,.clock_left=1};
    view.clock_valid=true; view.clock=(XmbDate){26,12,15,1,7};
    for (unsigned screen=XMB_MEDIA;screen<=XMB_WALL_PREVIEW;++screen) {
        x.screen=(XmbScreen)screen;
        xmb_paint(&surface,&x,&view,520);
    }
    static uint8_t original[XMB_PHOTO_UNDERLAY_BYTES], restored[XMB_PHOTO_UNDERLAY_BYTES];
    xmb_photo_underlay(&surface,original,true);
    xmb_dim(&surface,(GfxRect){6,21,166,132});
    xmb_photo_underlay(&surface,original,false);
    xmb_photo_underlay(&surface,restored,true);
    assert(!memcmp(original,restored,sizeof original));
    x.screen=XMB_HOME;
    x.category=XMB_GAME;
    view.wallpaper_visible=true;
    view.prefs.clock_left=1;
    gfx_clear(&surface,0xfffb0000);
    xmb_paint(&surface,&x,&view,800);
    const uint32_t wallpaper=gfx_color_at(&surface,239,0);
    assert(gfx_rgb565(wallpaper)==gfx_rgb565(0xfffb0000));
    assert(gfx_color_at(&surface,0,319)==wallpaper);
    bool left_text=false;
    for (unsigned y=8;y<16;++y)
        for (unsigned x=11;x<75;++x)
            if (gfx_color_at(&surface,239-y,x)!=wallpaper) left_text=true;
    assert(left_text);
    assert(gfx_rgb565(gfx_color_at(&surface,229,300))==gfx_rgb565(0xff080b13U));
    assert(gfx_color_at(&surface,230,318)==wallpaper);
    view.prefs.clock_left=0;
    view.battery=(BatteryReading){.status=BATTERY_ESTIMATE,.adc_status=BATTERY_ADC_OK,.percent=100};
    gfx_clear(&surface,0xfffb0000);
    xmb_paint(&surface,&x,&view,800);
    bool right_text=false;
    for (unsigned y=8;y<16;++y) {
        for (unsigned x=11;x<75;++x) assert(gfx_color_at(&surface,239-y,x)==wallpaper);
        for (unsigned x=200;x<265;++x)
            if (gfx_color_at(&surface,239-y,x)!=wallpaper) right_text=true;
    }
    assert(right_text);
    assert(gfx_rgb565(gfx_color_at(&surface,229,300))==gfx_rgb565(0xff6be0a0U));
    assert(gfx_color_at(&surface,230,318)==wallpaper);
    xmb_dialog(&x,XMB_WALL_CONTEXT,801);
    assert(key(&x,BUTTON_A,802)==XMB_PREVIEW_WALL);
    for (unsigned i=0;i<32;++i)
        assert(pixels[i]==0x5a && pixels[sizeof pixels-1U-i]==0x5a);
}

int main(void)
{
    navigation();
    metadata();
    storage();
    stage201();
    persistence_and_rtc();
    render();
    puts("XMB navigation, metadata, storage and framebuffer bounds passed");
}
