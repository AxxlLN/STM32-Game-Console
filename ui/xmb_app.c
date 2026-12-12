#include "xmb_app.h"
#include "xmb_render.h"
#include "xmb_storage.h"
#include "overlay.h"
#include "persistence.h"
#include "../firmware/storage_diagnostics.h"
#include "../firmware/platform.h"
#include "record.h"
#include "xmb_record.h"
#include "../game/runtime.h"
#include <string.h>

#define XMB_RAM __attribute__((section(".rtos_ram.xmb"))) _Alignas(8)
static XmbState state={.screen=XMB_BOOT,.category=XMB_GAME};
static XMB_RAM XmbView view;
static bool view_started;
static XMB_RAM XmbCatalog catalog;
static XMB_RAM XmbDirectory entries;
static XMB_RAM XmbStorageRequest request;
static XMB_RAM SystemReadRequest icon_request;
static XMB_RAM XmbPhotoStrip strip;
static XMB_RAM XmbGame game;
static XMB_RAM uint8_t icon[3200];
static XMB_RAM char path[STORAGE_PATH], asset[STORAGE_PATH], wall_asset[STORAGE_PATH];
static const char *const roots[]={"/system/config","/pictures","/music","/games"};
static unsigned cursor,offset,boot_step,media=XMB_CATEGORIES,cached=XMB_CATEGORIES;
static unsigned photo_phase,photo_row,photo_serial,asked_serial;
static unsigned setting,choice,developer_choice,theme_panel,clock_choice;
static unsigned wall_phase,wall_rows,wall_serial,wall_asked,wall_system_preview;
static bool wall_picker,wall_procedural,wall_loan;
static uint8_t *wall_memory;
static uint32_t wall_checked;
static XmbScreen wall_back;
enum { WALL_EMPTY, WALL_LOADING, WALL_READY, WALL_FAILED };
static uint32_t icon_token,clock_poll,battery_toast_since;
static size_t icon_bytes;
static bool nested_game,return_developer,prefs_needed,prefs_loading,prefs_loaded,restart_pending;
static XmbPersistence persistence;
static unsigned storage_job;
static bool icon_pending,icon_needed,awaiting,mount_pending,catalog_needed,scan_pending;
static bool dirty=true,boot_painted,overlay_dirty;
static int painted_opening, photo_page_step;
static bool photo_page_requested;
static StorageResult directory_error;
static XMB_RAM XmbPreferences loaded;
static XmbChord chord;
static GfxFrame *photo_frame;
enum { PHOTO_WAIT, PHOTO_BUILD, PHOTO_READY, PHOTO_SHOWN, PHOTO_FAILED };

static void message(XmbMessage value)
{
    xmb_dialog(&state,value,console_ms());
    dirty=true;
}

static void open(XmbScreen screen)
{
    xmb_open(&state,screen,console_ms());
    dirty=true;
}

bool xmb_app_active(void) { return state.screen!=XMB_DIAGNOSTICS; }

void xmb_app_return(void)
{
    if (state.screen==XMB_DIAGNOSTICS) open(XMB_DEVELOPER);
    else open(XMB_HOME);
}

static bool send_request(XmbStorageOperation operation)
{
    if (awaiting) return false;
    request.operation=operation;
    awaiting=system_xmb_submit(&request);
    return awaiting;
}

static void changed(void)
{
    xmb_persistence_edit(&persistence,console_ms());
    dirty=true;
}

static void cancel_photo(void)
{
    ++photo_serial;
    if (photo_frame) {
        console_discard_frame(photo_frame);
        photo_frame=NULL;
    }
    photo_row=0;
}

static void start_photo(void)
{
    if (!xmb_join(asset,path,entries.entries[cursor].name)) { message(XMB_LIMIT); return; }
    cancel_photo();
    photo_phase=PHOTO_WAIT;
    open(XMB_PHOTO_VIEW);
}

static void wall_invalidate(void)
{
    ++wall_serial;
    wall_phase=WALL_EMPTY;
    wall_rows=0;
    dirty=true;
}

static void wall_begin(const char *name)
{
    if (wall_loan || !view.mounted || !xmb_wallpaper_path_valid(name)) {
        wall_invalidate();
        return;
    }
    if ((wall_phase==WALL_READY || wall_phase==WALL_LOADING) && !strcmp(name,wall_asset)) return;
    strcpy(wall_asset,name);
    wall_invalidate();
    wall_memory=console_wallpaper_memory();
    wall_phase=WALL_LOADING;
}

static void wall_restore(void)
{
    if (view.prefs.wallpaper_custom) wall_begin(view.prefs.wallpaper_path);
    else wall_invalidate();
}

void *xmb_app_release_wallpaper(size_t *bytes)
{
    /* Future applications may borrow this span from GraphicsTask only. */
    if (!bytes || state.screen==XMB_PHOTO_VIEW || state.screen==XMB_WALL_PREVIEW) return NULL;
    wall_loan=true;
    wall_invalidate();
    *bytes=XMB_WALL_BYTES+XMB_PHOTO_UNDERLAY_BYTES;
    return console_wallpaper_yield();
}

void xmb_app_resume_wallpaper(void)
{
    wall_loan=false;
    wall_restore();
}

void xmb_app_game_done(unsigned error,StorageResult storage)
{
    xmb_app_resume_wallpaper();
    if (error==GAME_ELF_CANCEL) return;
    if (storage!=ST_OK) message(xmb_storage_message(storage,false));
    else if (error==GAME_ELF_MEMORY) message(XMB_GAME_MEMORY);
    else if (error>=0x100U) message(XMB_GAME_CALLBACK);
    else if (error) message(XMB_GAME_INVALID);
}

static void wall_preview_file(const char *name,XmbScreen back)
{
    if (!xmb_wallpaper_path_valid(name)) { message(XMB_BAD_IMAGE); return; }
    wall_begin(name);
    wall_back=back;
    wall_procedural=false;
    open(XMB_WALL_PREVIEW);
}

static void wall_preview_end(bool apply)
{
    if (apply) {
        if (wall_procedural) {
            xmb_wallpaper_default(&view.prefs);
            view.prefs.wallpaper_system=wall_system_preview;
        } else if (wall_phase!=WALL_READY) {
            message(wall_phase==WALL_LOADING?XMB_WAIT:XMB_BAD_IMAGE);
            return;
        } else if (!xmb_wallpaper_select(&view.prefs,wall_asset)) return;
        changed();
    }
    wall_restore();
    if (wall_back==XMB_PHOTO_VIEW) start_photo();
    else open(wall_back);
}

bool xmb_app_filter_event(InputEvent *event)
{
    bool toggle;
    bool dispatch=xmb_chord_event(&chord,event,console_input().stable,&toggle);
    if (toggle && !prefs_needed && !prefs_loading && state.screen!=XMB_BOOT) {
        view.prefs.overlay=(view.prefs.overlay+1U)%XMB_OVERLAY_COUNT;
        overlay_dirty=true;
        changed();
    }
    return dispatch;
}

void xmb_app_overlay(GfxSurface *surface)
{
    xmb_overlay_draw(surface,view.prefs.overlay,view.prefs.clock_left);
}

bool xmb_app_overlay_dirty(void)
{
    bool changed_now=overlay_dirty;
    overlay_dirty=false;
    return changed_now;
}

static void browse(unsigned page,const char *anchor,bool reverse)
{
    if (awaiting) { message(XMB_WAIT); return; }
    strcpy(request.path,path);
    request.offset=page;
    request.reverse=reverse;
    request.category=media;
    if (anchor) strcpy(request.anchor,anchor);
    else request.anchor[0]=0;
    if (!send_request(media<XMB_SYSTEM?XMB_STORAGE_MEDIA:XMB_STORAGE_DIRECTORY)) {
        directory_error=ST_BUSY;
        message(XMB_WAIT);
        return;
    }
    offset=page;
    cursor=0;
    directory_error=ST_OK;
    dirty=true;
}

static bool card_ready(void)
{
    if (view.mounted) return true;
    message(xmb_storage_message(view.storage_error==ST_OK?ST_NOT_MOUNTED:view.storage_error,true));
    return false;
}

static void open_browser(bool category)
{
    if (!card_ready()) return;
    unsigned target=category?state.category:XMB_CATEGORIES;
    wall_picker=false;
    if (category && target==cached && !strcmp(path,roots[target])) {
        open(XMB_MEDIA);
        return;
    }
    if (awaiting) { message(XMB_WAIT); return; }
    media=target;
    cached=XMB_CATEGORIES;
    strcpy(path,category?roots[target]:"/");
    open(category?XMB_MEDIA:XMB_BROWSER);
    browse(0,NULL,false);
}

static void open_wall_picker(void)
{
    if (!card_ready()) return;
    if (awaiting) { message(XMB_WAIT); return; }
    media=XMB_PHOTO;
    cached=XMB_CATEGORIES;
    wall_picker=true;
    strcpy(path,roots[XMB_PHOTO]);
    open(XMB_MEDIA);
    browse(0,NULL,false);
}

static void browser_event(InputEvent e)
{
    if (e.type!=BUTTON_PRESS && e.type!=BUTTON_REPEAT) return;
    unsigned key=e.button;
    bool tap=e.type==BUTTON_PRESS;
    bool category=state.screen==XMB_MEDIA;
    if (key==BUTTON_B && tap) {
        photo_page_step=0;
        if (wall_picker) { wall_picker=false; choice=2; open(XMB_SETTINGS_VIEW); }
        else open(XMB_HOME);
        return;
    }
    if (awaiting) return;
    if (tap && key==BUTTON_SELECT) {
        bool file=category && media==XMB_PHOTO && directory_error==ST_OK &&
                  cursor<entries.count && !entries.entries[cursor].directory;
        message(file?XMB_WALL_CONTEXT:XMB_CONTEXT);
        return;
    }
    if (directory_error==ST_OK && key==BUTTON_UP && cursor) --cursor;
    else if (directory_error==ST_OK && key==BUTTON_DOWN && cursor+1U<entries.count) ++cursor;
    else if (key==BUTTON_L && offset && (!category || entries.count))
        browse(offset-XMB_PAGE,category?entries.entries[0].name:NULL,category);
    else if (key==BUTTON_R && directory_error==ST_OK && entries.more)
        browse(offset+XMB_PAGE,category?entries.entries[entries.count-1U].name:NULL,false);
    else if (key==BUTTON_LEFT && tap && strcmp(path,category?roots[media]:"/")) {
        char *last=strrchr(path,'/');
        last[last==path?1:0]=0;
        cached=XMB_CATEGORIES;
        browse(0,NULL,false);
    } else if (key==BUTTON_A && tap && directory_error==ST_OK && cursor<entries.count) {
        const StorageEntry *selected=&entries.entries[cursor];
        if (selected->directory) {
            if (!xmb_join(asset,path,selected->name)) message(XMB_LIMIT);
            else if (category && media==XMB_GAME) {
                strcpy(request.path,asset);
                if (!send_request(XMB_STORAGE_GAME)) message(XMB_WAIT);
            } else {
                strcpy(path,asset);
                cached=XMB_CATEGORIES;
                browse(0,NULL,false);
            }
        } else if (category && media==XMB_PHOTO) {
            if (!wall_picker) start_photo();
            else if (xmb_join(asset,path,selected->name)) wall_preview_file(asset,XMB_MEDIA);
            else message(XMB_LIMIT);
        }
        else if (category && (media==XMB_MUSIC || media==XMB_SETTINGS)) {
            if (!xmb_join(asset,path,selected->name)) message(XMB_LIMIT);
            else open(XMB_MUSIC_INFO);
        }
    }
    dirty=true;
}

static const XmbGame *chosen_game(void)
{
    if (nested_game) return &game;
    unsigned item=state.selected[XMB_GAME];
    return item && item<=catalog.count?&catalog.games[item-1U]:NULL;
}

static void load_icon(void)
{
    icon_bytes=0;
    ++icon_token;
    const XmbGame *selected=chosen_game();
    icon_needed=selected && selected->manifest.icon[0] &&
                xmb_join(icon_request.path,selected->path,selected->manifest.icon);
}

static void settings_event(InputEvent e)
{
    if (e.type!=BUTTON_PRESS && e.type!=BUTTON_REPEAT) return;
    bool tap=e.type==BUTTON_PRESS;
    unsigned key=e.button;
    if (key==BUTTON_B && tap) {
        if (view.clock_field>=0) { view.clock_field=-1; dirty=true; }
        else if (state.screen==XMB_SETTINGS_VIEW && setting==XMB_SET_THEME && theme_panel) {
            choice=theme_panel-1U;
            theme_panel=0;
            dirty=true;
        } else open(XMB_HOME);
        return;
    }
    if (state.screen==XMB_DEVELOPER) {
        if (key==BUTTON_UP && developer_choice) --developer_choice;
        if (key==BUTTON_DOWN && developer_choice<2) ++developer_choice;
        if (key==BUTTON_A && tap) {
            if (!developer_choice) {
                view.prefs.overlay=(view.prefs.overlay+1U)%XMB_OVERLAY_COUNT;
                changed();
            } else if (developer_choice==1) open(XMB_DIAGNOSTICS);
            else { return_developer=true; open(XMB_INFO); }
        }
    } else if (setting==XMB_SET_THEME || setting==XMB_SET_LANGUAGE) {
        unsigned limit=setting==XMB_SET_THEME?XMB_THEME_COUNT:XMB_LANG_COUNT;
        if ((key==BUTTON_UP || key==BUTTON_LEFT) && choice) --choice;
        if ((key==BUTTON_DOWN || key==BUTTON_RIGHT) && choice+1U<limit) ++choice;
        if (key==BUTTON_A && tap) {
            if (setting==XMB_SET_LANGUAGE) { view.prefs.language=choice; changed(); }
            else if (theme_panel==1) { view.prefs.theme=choice; changed(); }
            else if (theme_panel==2) {
                wall_procedural=true;
                wall_system_preview=choice;
                wall_back=XMB_SETTINGS_VIEW;
                open(XMB_WALL_PREVIEW);
            } else if (choice<2) {
                theme_panel=choice+1U;
                choice=theme_panel==1?view.prefs.theme:view.prefs.wallpaper_system;
            } else if (choice==2) open_wall_picker();
            else {
                xmb_wallpaper_default(&view.prefs);
                wall_invalidate();
                changed();
            }
        }
    } else if (setting==XMB_SET_CLOCK) {
        if (view.clock_field<0) {
            if (key==BUTTON_UP && clock_choice) --clock_choice;
            if (key==BUTTON_DOWN && clock_choice<2) ++clock_choice;
            if (tap && (key==BUTTON_L || key==BUTTON_R ||
                        ((key==BUTTON_LEFT || key==BUTTON_RIGHT) && clock_choice==1))) {
                view.prefs.hour12=!view.prefs.hour12;
                changed();
            }
            if (tap && ((key==BUTTON_A && clock_choice==2) ||
                        ((key==BUTTON_LEFT || key==BUTTON_RIGHT) && clock_choice==2))) {
                view.prefs.clock_left=!view.prefs.clock_left;
                changed();
            } else if (tap && key==BUTTON_A) {
                if (clock_choice==1) { view.prefs.hour12=!view.prefs.hour12; changed(); }
                else {
                    view.draft=view.clock_valid?view.clock:(XmbDate){26,1,1,0,0};
                    view.clock_field=0;
                }
            }
        } else if (view.clock_field>=0) {
            if (key==BUTTON_UP || key==BUTTON_DOWN)
                xmb_date_change(&view.draft,(unsigned)view.clock_field,key==BUTTON_UP?1:-1);
            if (key==BUTTON_LEFT && view.clock_field>0) --view.clock_field;
            if (key==BUTTON_RIGHT && view.clock_field<4) ++view.clock_field;
            if (tap && key==BUTTON_A && ++view.clock_field==5) {
                view.clock_field=-1;
                if (!xmb_clock_write(view.draft)) message(XMB_RTC_ERROR);
            }
        }
    } else if (setting==XMB_SET_DISPLAY && tap && key==BUTTON_A) {
        view.prefs.waves_off=!view.prefs.waves_off;
        changed();
    } else if (setting==XMB_SET_RESET && tap && key==BUTTON_A) {
        view.prefs=(XmbPreferences){0};
        wall_invalidate();
        changed();
        open(XMB_HOME);
    }
    dirty=true;
}

static void photo_event(InputEvent event)
{
    if (event.type!=BUTTON_PRESS) return;
    if (event.button==BUTTON_B) { cancel_photo(); open(XMB_MEDIA); return; }
    if (event.button==BUTTON_SELECT && photo_phase==PHOTO_SHOWN) { message(XMB_WALL_CONTEXT); return; }
    if (event.button!=BUTTON_LEFT && event.button!=BUTTON_RIGHT) return;
    int step=event.button==BUTTON_LEFT?-1:1;
    for (int i=(int)cursor+step;i>=0 && (unsigned)i<entries.count;i+=step) {
        if (!entries.entries[i].directory) { cursor=(unsigned)i; start_photo(); return; }
    }
    if ((step>0 && entries.more) || (step<0 && offset)) {
        photo_page_step=step;
        photo_page_requested=false;
        cancel_photo();
        open(XMB_MEDIA);
    }
}

void xmb_app_event(InputEvent event)
{
    if (state.screen==XMB_BOOT || prefs_loading || prefs_needed) return;
    if (restart_pending) {
        if (event.type==BUTTON_PRESS && event.button==BUTTON_B) {
            restart_pending=false;
            message(XMB_MESSAGE_NONE);
        }
        return;
    }
    XmbScreen from=state.screen;
    uint16_t stable=console_input().stable;
    const unsigned exit_keys=(1U<<BUTTON_START)|(1U<<BUTTON_SELECT);
    if (state.message==XMB_WALL_CONTEXT && from==XMB_MEDIA &&
        event.type==BUTTON_PRESS && event.button==BUTTON_RIGHT) {
        message(XMB_MESSAGE_NONE);
        browse(0,NULL,false);
        return;
    }
    if (!state.message && (stable&exit_keys)!=exit_keys) {
        if (from==XMB_WALL_PREVIEW && event.type==BUTTON_PRESS) {
            if (event.button==BUTTON_B || event.button==BUTTON_A)
                wall_preview_end(event.button==BUTTON_A);
            return;
        }
        if (from==XMB_BROWSER || from==XMB_MEDIA) { browser_event(event); return; }
        if (from==XMB_PHOTO_VIEW) { photo_event(event); return; }
        if (from==XMB_MUSIC_INFO && event.type==BUTTON_PRESS) {
            if (event.button==BUTTON_B) open(XMB_MEDIA);
            if (event.button==BUTTON_A && media==XMB_MUSIC) message(xmb_music_play(asset));
            return;
        }
        if (from==XMB_SETTINGS_VIEW || from==XMB_DEVELOPER) { settings_event(event); return; }
        if (event.type==BUTTON_PRESS && event.button==BUTTON_B) {
            if (from==XMB_INFO && return_developer) {
                return_developer=false;
                open(XMB_DEVELOPER);
                return;
            }
            if (from==XMB_GAME_INFO && nested_game) {
                nested_game=false;
                icon_needed=false;
                ++icon_token;
                open(XMB_MEDIA);
                return;
            }
        }
    }
    XmbAction action=xmb_move(&state,event,stable,console_ms());
    if (state.screen==XMB_GAME_INFO && from!=XMB_GAME_INFO) { nested_game=false; load_icon(); }
    if (from==XMB_GAME_INFO && state.screen!=from) { icon_needed=false; ++icon_token; }
    if (action==XMB_OPEN_SETTING) {
        setting=state.selected[XMB_SETTINGS];
        theme_panel=clock_choice=0;
        choice=setting==XMB_SET_LANGUAGE?view.prefs.language:0;
        open(setting==XMB_SET_DEVELOPER?XMB_DEVELOPER:XMB_SETTINGS_VIEW);
    } else if (action==XMB_PREVIEW_WALL) {
        if (from==XMB_PHOTO_VIEW) wall_preview_file(asset,from);
        else if (cursor<entries.count && xmb_join(asset,path,entries.entries[cursor].name))
            wall_preview_file(asset,from);
        else message(XMB_LIMIT);
    } else if (action==XMB_BROWSE || action==XMB_OPEN_MEDIA) open_browser(action==XMB_OPEN_MEDIA);
    else if (action==XMB_REFRESH) {
        cached=XMB_CATEGORIES;
        if (state.screen==XMB_MEDIA || state.screen==XMB_BROWSER) browse(0,NULL,false);
        else if (awaiting || mount_pending || !system_storage_command(SYS_MOUNT)) message(XMB_WAIT);
        else mount_pending=true;
    } else if (action==XMB_SCAN_SPACE) {
        if (!view.mounted) message(XMB_NO_CARD);
        else if (scan_pending || !system_storage_command(SYS_SCAN)) message(XMB_WAIT);
        else scan_pending=true;
    } else if (action==XMB_LAUNCH) {
        const XmbGame *selected=chosen_game();
        if (!selected && catalog.count) message(XMB_SELECT_GAME);
        else if (awaiting && !catalog.count) message(XMB_WAIT);
        else if (card_ready()) {
            XmbMessage reason=xmb_launch(selected);
            if (reason) message(reason);
            else if (mount_pending || storage_job!=CONSOLE_SD_IDLE) message(XMB_WAIT);
            else {
                unsigned result=game_start(selected);
                if (result==GAME_LAUNCH_ABI) message(XMB_LOADER_UNAVAILABLE);
                else if (result==GAME_LAUNCH_MEMORY) message(XMB_GAME_MEMORY);
                else if (result==GAME_LAUNCH_BUSY) message(XMB_WAIT);
            }
        }
    } else if (action==XMB_RESTART) {
        if (view.mounted && persistence.dirty) {
            xmb_persistence_retry(&persistence,console_ms());
            restart_pending=true;
            message(XMB_SAVING_SETTINGS);
        } else if (awaiting || mount_pending || scan_pending) message(XMB_WAIT);
        else console_restart();
    }
    dirty=true;
}

void xmb_app_storage(const SystemStorageView *storage)
{
    volatile const ConsoleDiagnostics *diag=&console_diagnostics;
    bool had_card=view.mounted;
    storage_job=storage->job;
    view.mounted=diag->mounted;
    if (had_card && !view.mounted) wall_invalidate();
    view.sd_hz=storage->card.sd_hz;
    view.filesystem=diag->filesystem;
    view.free_valid=storage->volume.free_valid;
    view.free_bytes=storage->volume.free_bytes;
    view.storage_error=(StorageResult)diag->storage_result;
    if (mount_pending && storage->completed_command==SYS_MOUNT) {
        mount_pending=false;
        catalog_needed=view.mounted;
        prefs_needed=view.mounted && !persistence.dirty;
        if (view.mounted) xmb_persistence_retry(&persistence,console_ms());
        wall_invalidate();
        if (view.mounted && persistence.dirty) wall_restore();
        cached=XMB_CATEGORIES;
        if (!view.mounted) catalog.count=state.games=state.selected[XMB_GAME]=0;
        bool boot=state.screen==XMB_BOOT;
        if (boot && prefs_needed) boot_step=2;
        else if (boot) open(XMB_HOME);
        if (!view.mounted && (!boot || view.storage_error!=ST_NO_RESPONSE))
            message(xmb_storage_message(view.storage_error==ST_OK?ST_NOT_MOUNTED:view.storage_error,true));
    } else if (scan_pending && storage->completed_command==SYS_SCAN) {
        scan_pending=false;
        if (!view.free_valid && view.storage_error!=ST_OK)
            message(xmb_storage_message(view.storage_error,false));
    }
    dirty=true;
}

static void paint_strip(void)
{
    GfxSurface *surface=&photo_frame->surface;
    unsigned x0=(320U-strip.width)/2U;
    unsigned y0=23U+(XMB_PHOTO_HEIGHT-strip.height)/2U;
    for (unsigned col=0;col<strip.width;++col) {
        uint8_t *p=gfx_native_pixel(surface,239U-y0-strip.first,x0+col);
        for (unsigned row=0;row<strip.rows;++row) {
            uint16_t pixel=strip.pixels[row][col];
            p[0]=pixel>>8;
            p[1]=(uint8_t)pixel;
            if (row+1<strip.rows) p-=2;
        }
    }
}

static void cache_wall_strip(void)
{
    for (unsigned col=0;col<XMB_PHOTO_WIDTH;++col) {
        uint8_t *p=wall_memory+(col*XMB_WALL_HEIGHT+XMB_WALL_HEIGHT-1U-strip.first)*2U;
        for (unsigned row=0;row<strip.rows;++row) {
            uint16_t color=strip.pixels[row][col];
            p[0]=(uint8_t)(color>>8);
            p[1]=(uint8_t)color;
            if (row+1U<strip.rows) p-=2;
        }
    }
}

static void accept_reply(XmbStorageResult result)
{
    switch (result.operation) {
    case XMB_STORAGE_CATALOG:
        state.games=(uint8_t)catalog.count;
        if (state.selected[XMB_GAME]>state.games) state.selected[XMB_GAME]=state.games;
        if (state.screen==XMB_GAME_INFO && !nested_game) open(XMB_HOME);
        if (state.screen==XMB_HOME && !state.message) {
            if (result.result!=ST_OK) message(xmb_storage_message(result.result,false));
            else if (catalog.rejected) message(XMB_BAD_MANIFEST);
        }
        break;
    case XMB_STORAGE_DIRECTORY: case XMB_STORAGE_MEDIA:
        directory_error=result.result;
        if (request.reverse && entries.count) entries.more=true;
        if ((state.screen==XMB_BROWSER || state.screen==XMB_MEDIA) && directory_error!=ST_OK) {
            photo_page_step=0;
            message(xmb_storage_message(directory_error,false));
        } else if (photo_page_step && photo_page_requested && request.category==XMB_PHOTO && state.screen==XMB_MEDIA) {
            int step=photo_page_step;
            photo_page_requested=false;
            photo_page_step=0;
            for (int i=step>0?0:(int)entries.count-1;i>=0 && (unsigned)i<entries.count;i+=step)
                if (!entries.entries[i].directory) { cursor=(unsigned)i; start_photo(); break; }
            if (state.screen==XMB_MEDIA && entries.count && ((step>0 && entries.more) || (step<0 && offset)))
                photo_page_step=step;
        }
        break;
    case XMB_STORAGE_GAME:
        if (state.screen!=XMB_MEDIA) break;
        if (result.result==ST_OK) {
            nested_game=true;
            load_icon();
            open(XMB_GAME_INFO);
        } else if (result.result==ST_NOT_FOUND || result.result==ST_INVALID) {
            strcpy(path,request.path);
            cached=XMB_CATEGORIES;
            browse(0,NULL,false);
            if (result.result==ST_INVALID) message(XMB_BAD_MANIFEST);
        } else message(xmb_storage_message(result.result,false));
        break;
    case XMB_STORAGE_PHOTO:
        if (state.screen!=XMB_PHOTO_VIEW || !photo_frame || asked_serial!=photo_serial) break;
        if (result.result!=ST_OK || !strip.rows || strip.first!=photo_row) {
            cancel_photo();
            photo_phase=PHOTO_FAILED;
            message(result.result==ST_INVALID?XMB_BAD_IMAGE:xmb_storage_message(result.result,false));
        } else {
            paint_strip();
            photo_row+=strip.rows;
            if (photo_row>=strip.height) photo_phase=PHOTO_READY;
        }
        break;
    case XMB_STORAGE_WALLPAPER:
        if (wall_asked!=wall_serial || wall_phase!=WALL_LOADING) break;
        if (result.result!=ST_OK || strip.width!=XMB_PHOTO_WIDTH || strip.height!=XMB_WALL_HEIGHT ||
            strip.first!=wall_rows || !strip.rows || strip.rows>XMB_PHOTO_ROWS ||
            strip.rows>XMB_WALL_HEIGHT-wall_rows) {
            wall_phase=WALL_FAILED;
            if (state.screen==XMB_WALL_PREVIEW && !wall_procedural)
                message(result.result==ST_INVALID?XMB_BAD_IMAGE:xmb_storage_message(result.result,false));
        } else {
            cache_wall_strip();
            wall_rows+=strip.rows;
            if (wall_rows==XMB_WALL_HEIGHT) {
                wall_phase=WALL_READY;
                wall_checked=console_ms();
            }
        }
        break;
    case XMB_STORAGE_WALL_CHECK:
        if (wall_asked==wall_serial && result.result!=ST_OK) wall_phase=WALL_FAILED;
        break;
    case XMB_STORAGE_PREF_LOAD:
        prefs_loading=false;
        if (result.result==ST_OK) {
            view.prefs=loaded;
            prefs_loaded=result.persisted;
            wall_restore();
        }
        if (state.screen==XMB_BOOT) open(XMB_HOME);
        persistence.result=result.result;
        if (result.result!=ST_OK) message(XMB_LOAD_ERROR);
        break;
    case XMB_STORAGE_PREF_SAVE:
        if (xmb_persistence_finish(&persistence,result.result,console_ms())) {
            restart_pending=false;
            message(XMB_SAVE_ERROR);
        }
        break;
    }
    dirty=true;
}

static void storage_step(void)
{
    if (awaiting) return;
    if (prefs_needed && storage_job==CONSOLE_SD_IDLE && send_request(XMB_STORAGE_PREF_LOAD)) {
        prefs_needed=false;
        prefs_loading=true;
        return;
    }
    if (view.mounted && storage_job==CONSOLE_SD_IDLE && xmb_persistence_due(&persistence,console_ms())) {
        memcpy(request.prefs,&view.prefs,sizeof request.prefs);
        strcpy(request.path,view.prefs.wallpaper_path);
        if (send_request(XMB_STORAGE_PREF_SAVE)) { xmb_persistence_sent(&persistence); return; }
    }
    if (state.screen==XMB_PHOTO_VIEW && photo_phase==PHOTO_BUILD && photo_frame) {
        strcpy(request.path,asset);
        request.offset=photo_row;
        if (send_request(XMB_STORAGE_PHOTO)) asked_serial=photo_serial;
        return;
    }
    if (wall_phase==WALL_LOADING ||
        (wall_phase==WALL_READY && state.screen!=XMB_WALL_PREVIEW &&
         console_ms()-wall_checked>=10000U)) {
        strcpy(request.path,wall_asset);
        request.offset=wall_phase==WALL_LOADING?wall_rows:0;
        if (send_request(wall_phase==WALL_LOADING?XMB_STORAGE_WALLPAPER:XMB_STORAGE_WALL_CHECK)) {
            wall_asked=wall_serial;
            wall_checked=console_ms();
        }
        return;
    }
    if (photo_page_step && entries.count && state.screen==XMB_MEDIA) {
        bool back=photo_page_step<0;
        browse(back?offset-XMB_PAGE:offset+XMB_PAGE,entries.entries[back?0:entries.count-1U].name,back);
        photo_page_requested=awaiting;
        if (!awaiting) photo_page_step=0;
        return;
    }
    if (catalog_needed && send_request(XMB_STORAGE_CATALOG)) { catalog_needed=false; return; }
    if (view.mounted && state.screen==XMB_HOME && state.category<XMB_SYSTEM &&
        cached!=state.category && !mount_pending) {
        media=state.category;
        strcpy(path,roots[media]);
        browse(0,NULL,false);
        if (awaiting) cached=media;
    }
}

void xmb_app_step(void)
{
    if (!view_started) { view.clock_field=-1; view_started=true; }
    uint32_t now=console_ms();
    if (!clock_poll || now-clock_poll>=250U) {
        XmbDate date;
        bool valid=xmb_clock_read(&date);
        if (valid!=view.clock_valid || (valid && memcmp(&date,&view.clock,sizeof date))) dirty=true;
        if (valid) view.clock=date;
        view.clock_valid=valid;
        BatteryReading battery=battery_snapshot();
        if (memcmp(&battery,&view.battery,sizeof battery)) {
            if (battery.status==BATTERY_ESTIMATE && battery.notice_id!=view.battery.notice_id) {
                view.battery_toast=battery.notice;
                battery_toast_since=now;
            }
            view.battery=battery;
            dirty=true;
        }
        clock_poll=now;
    }
    if (view.battery_toast && (view.battery.status!=BATTERY_ESTIMATE || now-battery_toast_since>=4000U)) {
        view.battery_toast=BATTERY_NOTICE_NONE;
        dirty=true;
    }
    unsigned pref_status=!view.mounted?XMB_PREF_NO_CARD:
        prefs_needed || prefs_loading?XMB_PREF_LOADING:persistence.saving?XMB_PREF_SAVING:
        persistence.attempts>=3 || (!persistence.dirty && persistence.result!=ST_OK)?XMB_PREF_ERROR:
        persistence.dirty?XMB_PREF_DIRTY:prefs_loaded || persistence.revision?XMB_PREF_SAVED:XMB_PREF_DEFAULT;
    xmb_record.reserved=(view.clock_valid?1U:0U)|((uint32_t)view.prefs.hour12<<1)|
        ((uint32_t)view.prefs.waves_off<<2)|((uint32_t)view.prefs.clock_left<<3)|
        ((uint32_t)(wall_phase==WALL_READY && view.prefs.wallpaper_custom &&
                    !strcmp(view.prefs.wallpaper_path,wall_asset))<<4)|((uint32_t)pref_status<<5)|
        ((uint32_t)view.prefs.language<<8)|((uint32_t)persistence.result<<9)|
        ((uint32_t)view.prefs.theme<<16)|((uint32_t)view.prefs.overlay<<24)|
        ((uint32_t)xmb_clock_status()<<26);
    if (xmb_overlay_update(view.prefs.overlay,view.prefs.language,now)) { overlay_dirty=true; dirty=true; }
    if (state.screen==XMB_BOOT && boot_step==0 && boot_painted && !mount_pending &&
        !console_display_busy() && system_storage_command(SYS_MOUNT)) {
        mount_pending=true;
        boot_step=1;
        dirty=true;
    }
    XmbStorageResult result;
    if (awaiting && system_xmb_take(&result,&catalog,&entries,&game,&strip,&loaded)) {
        awaiting=false;
        accept_reply(result);
    }
    if (restart_pending && !view.mounted) {
        restart_pending=false;
        message(XMB_SAVE_ERROR);
    }
    if (restart_pending && !awaiting && !mount_pending && !scan_pending && !persistence.dirty)
        console_restart();
    storage_step();
    if (icon_pending) {
        SystemReadResult read;
        if (system_read_take(&read,icon,sizeof icon)) {
            icon_pending=false;
            if (read.token==icon_token && read.result==ST_OK) icon_bytes=read.bytes;
            dirty=true;
        }
    }
    if (icon_needed && !icon_pending) {
        icon_request.token=icon_token;
        icon_request.offset=0;
        icon_request.bytes=sizeof icon;
        if (system_read_submit(&icon_request)) { icon_needed=false; icon_pending=true; }
    }
}

static void submit_frame(GfxFrame *frame,bool animate,bool navigating)
{
    xmb_app_overlay(&frame->surface);
    if (state.screen==XMB_PHOTO_VIEW && state.message==XMB_WALL_CONTEXT)
        xmb_photo_context(&frame->surface,&view);
    console_xmb_present(frame,animate,navigating,view.mounted,state.screen,catalog.count,catalog.rejected);
}

void xmb_app_draw(void)
{
    uint32_t now=console_ms();
    bool continuous=state.screen==XMB_HOME && !state.message;
    int opening=xmb_offset(&state.opening,now);
    bool navigating=continuous && (xmb_offset(&state.horizontal,now) || xmb_offset(&state.vertical,now));
    bool photo=state.screen==XMB_PHOTO_VIEW;
    if (console_render_busy() || (state.screen==XMB_BOOT && console_display_busy())) return;
    if (photo && photo_phase==PHOTO_READY) {
        if (!wall_loan) xmb_photo_underlay(&photo_frame->surface,
            console_wallpaper_memory()+XMB_WALL_BYTES,true);
        submit_frame(photo_frame,false,false);
        photo_frame=NULL;
        photo_phase=PHOTO_SHOWN;
        dirty=false;
        return;
    }
    if (photo && photo_phase==PHOTO_BUILD && photo_frame) return;
    if (photo && photo_phase==PHOTO_SHOWN) {
        if (!dirty) return;
        GfxFrame *frame=console_preserve_frame();
        if (frame) {
            frame->dirty.full=true;
            if (!wall_loan) xmb_photo_underlay(&frame->surface,
                console_wallpaper_memory()+XMB_WALL_BYTES,false);
            xmb_photo_chrome(&frame->surface,&view);
            submit_frame(frame,false,false);
            dirty=false;
        }
        return;
    }
    bool build_photo=photo && photo_phase==PHOTO_BUILD;
    if (!dirty && !continuous && opening==painted_opening && !build_photo) return;
    GfxFrame *frame=console_begin_frame();
    if (!frame) return;
    view.catalog=&catalog; view.directory=&entries; view.path=path;
    view.game=nested_game?&game:NULL;
    view.media_item=&entries.entries[cursor];
    view.cursor=cursor; view.offset=offset; view.firmware=FW_VERSION;
    view.icon=icon; view.icon_bytes=icon_bytes; view.boot_step=boot_step;
    view.setting=setting; view.theme_panel=theme_panel; view.clock_choice=clock_choice;
    view.wallpaper_picker=wall_picker;
    view.preview_procedural=state.screen==XMB_WALL_PREVIEW && wall_procedural;
    view.preview_system=wall_system_preview;
    view.wallpaper_wait=state.screen==XMB_WALL_PREVIEW && wall_phase==WALL_LOADING;
    bool show_wall=!photo && state.screen!=XMB_BOOT && !view.preview_procedural &&
        wall_phase==WALL_READY && (state.screen==XMB_WALL_PREVIEW ||
        (view.prefs.wallpaper_custom && !strcmp(view.prefs.wallpaper_path,wall_asset)));
    view.wallpaper_visible=show_wall && console_wallpaper_copy(frame,wall_memory);
    view.choice=state.screen==XMB_DEVELOPER?developer_choice:choice;
    view.scheduler=system_record.scheduler==2U;
    view.cpu_hz=console_diagnostics.cpu_hz; view.lcd_hz=console_diagnostics.lcd_hz;
    view.loading=!build_photo && !photo && (awaiting || catalog_needed);
    if (photo) view.loading=photo_phase==PHOTO_WAIT;
    StorageResult card_error=view.storage_error;
    if (state.screen==XMB_BROWSER || state.screen==XMB_MEDIA) view.storage_error=directory_error;
    xmb_paint(&frame->surface,&state,&view,now);
    view.storage_error=card_error;
    painted_opening=opening;
    dirty=false;
    if (state.screen==XMB_BOOT) {
        boot_painted=true;
        console_present(frame);
    } else if (build_photo) photo_frame=frame;
    else {
        submit_frame(frame,continuous,navigating);
        if (photo && photo_phase==PHOTO_WAIT) photo_phase=PHOTO_BUILD;
    }
}
