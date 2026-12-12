#include "xmb.h"
#include <string.h>

static const char *const labels[XMB_CATEGORIES][7]={
    {"Theme & Wallpaper","Language","Date & Time","Display Settings","Developer Settings","Reset Settings","Config Files"},
    {"Pictures"}, {"Music Files"},
    {"Game Catalog"}, {"System Information","File Browser","Developer Settings","Restart"}
};
static const uint8_t counts[]={7,1,1,1,4};

void xmb_init(XmbState *x) { *x=(XmbState){.screen=XMB_BOOT,.category=XMB_GAME}; }

const char *xmb_item_label(unsigned category,unsigned item)
{
    return category<XMB_CATEGORIES && item<counts[category]?labels[category][item]:NULL;
}

unsigned xmb_item_count(const XmbState *x)
{
    return counts[x->category]+(x->category==XMB_GAME?x->games:0);
}

int xmb_offset(const XmbMotion *m,uint32_t now)
{
    uint32_t elapsed=now-m->started;
    if (elapsed>=m->duration) return 0;
    int32_t left=(int32_t)(m->duration-elapsed);
    return (int32_t)m->initial*left*left/((int32_t)m->duration*m->duration);
}

static int animated_start(const XmbMotion *m,int delta,int limit,uint32_t now)
{
    int start=xmb_offset(m,now)+delta;
    if (start>limit) return limit;
    if (start < -limit) return -limit;
    return start;
}

void xmb_open(XmbState *x,XmbScreen screen,uint32_t now)
{
    x->screen=screen;
    x->message=XMB_MESSAGE_NONE;
    x->opening=(XmbMotion){now,20,150};
}

void xmb_dialog(XmbState *x,XmbMessage message,uint32_t now)
{
    x->message=message;
    x->opening=(XmbMotion){now,18,120};
}

XmbMessage xmb_launch(const XmbGame *game)
{
    if (!game) return XMB_EMPTY;
    return game->manifest.sdk==1U?XMB_MESSAGE_NONE:XMB_LOADER_UNAVAILABLE;
}

XmbMessage xmb_storage_message(StorageResult result,bool mount)
{
    switch (result) {
    case ST_OK: return XMB_MESSAGE_NONE;
    case ST_NOT_MOUNTED: case ST_NO_RESPONSE: return XMB_NO_CARD;
    case ST_BUSY: return XMB_WAIT;
    default: return mount?XMB_MOUNT_ERROR:XMB_READ_ERROR;
    }
}

XmbAction xmb_move(XmbState *x,InputEvent e,uint16_t stable,uint32_t now)
{
    const unsigned exit_keys=(1U<<BUTTON_START)|(1U<<BUTTON_SELECT);
    if ((stable&exit_keys)==exit_keys) { x->exit_requested=true; return XMB_NO_ACTION; }
    if (e.type!=BUTTON_PRESS && e.type!=BUTTON_REPEAT) return XMB_NO_ACTION;
    unsigned key=e.button;
    if (e.type==BUTTON_REPEAT && key!=BUTTON_LEFT && key!=BUTTON_RIGHT &&
        key!=BUTTON_UP && key!=BUTTON_DOWN && key!=BUTTON_L && key!=BUTTON_R) return XMB_NO_ACTION;
    if (x->message) {
        if (key==BUTTON_B) xmb_dialog(x,XMB_MESSAGE_NONE,now);
        else if (key==BUTTON_A) {
            XmbMessage message=x->message;
            xmb_dialog(x,XMB_MESSAGE_NONE,now);
            if (message==XMB_CONTEXT) {
                if (x->screen==XMB_INFO) return XMB_SCAN_SPACE;
                return XMB_REFRESH;
            }
            if (message==XMB_WALL_CONTEXT) return XMB_PREVIEW_WALL;
            if (message==XMB_RESTART_CONFIRM) return XMB_RESTART;
        }
        return XMB_NO_ACTION;
    }
    if (x->screen!=XMB_HOME) {
        if (key==BUTTON_B) xmb_open(x,XMB_HOME,now);
        else if ((key==BUTTON_START || key==BUTTON_A) && x->screen==XMB_GAME_INFO)
            return XMB_LAUNCH;
        else if (key==BUTTON_SELECT && x->screen==XMB_INFO)
            xmb_dialog(x,XMB_CONTEXT,now);
        return XMB_NO_ACTION;
    }
    unsigned cat=x->category, item=x->selected[cat];
    if (key==BUTTON_LEFT || key==BUTTON_RIGHT) {
        int target=(int)cat+(key==BUTTON_LEFT?-1:1);
        if (target>=0 && target<XMB_CATEGORIES) {
            x->horizontal=(XmbMotion){now,animated_start(&x->horizontal,(target-(int)cat)*65,130,now),180};
            x->category=(uint8_t)target;
            x->vertical=(XmbMotion){0};
        }
    } else if (key==BUTTON_UP || key==BUTTON_DOWN || key==BUTTON_L || key==BUTTON_R) {
        unsigned last=xmb_item_count(x)-1U;
        unsigned target=key==BUTTON_L?0:key==BUTTON_R?last:key==BUTTON_UP?
            (item?item-1U:0):(item<last?item+1U:last);
        if (target!=item) {
            x->vertical=(XmbMotion){now,animated_start(&x->vertical,((int)target-(int)item)*34,68,now),120};
            x->selected[cat]=(uint8_t)target;
        }
    } else if (key==BUTTON_SELECT) xmb_dialog(x,XMB_CONTEXT,now);
    else if (key==BUTTON_START && cat==XMB_GAME)
        return XMB_LAUNCH;
    else if (key==BUTTON_A) {
        if ((cat==XMB_GAME || cat==XMB_PHOTO || cat==XMB_MUSIC) && !item) return XMB_OPEN_MEDIA;
        if (cat==XMB_GAME) xmb_open(x,XMB_GAME_INFO,now);
        else if (cat==XMB_SYSTEM && !item) xmb_open(x,XMB_INFO,now);
        else if (cat==XMB_SYSTEM && item==1) return XMB_BROWSE;
        else if (cat==XMB_SYSTEM && item==2) xmb_open(x,XMB_DEVELOPER,now);
        else if (cat==XMB_SYSTEM && item==3) xmb_dialog(x,XMB_RESTART_CONFIRM,now);
        else if (cat==XMB_SETTINGS) return item==XMB_SET_FILES?XMB_OPEN_MEDIA:XMB_OPEN_SETTING;
        else xmb_dialog(x,XMB_UNAVAILABLE,now);
    }
    return XMB_NO_ACTION;
}

bool xmb_page_more(unsigned offset,unsigned count)
{
    return count==XMB_PAGE && offset<XMB_LIST_LIMIT && XMB_LIST_LIMIT-offset>XMB_PAGE;
}

void xmb_ascii(char *out,size_t capacity,const char *input)
{
    if (!capacity) return;
    size_t n=0;
    while (*input && n+1<capacity) {
        unsigned ch=(uint8_t)*input++;
        out[n++]=(ch>=32 && ch<127)?(char)ch:'?';
        if (ch>=0xc2U && ch<=0xf4U)
            while (((uint8_t)*input&0xc0U)==0x80U) ++input;
    }
    if (*input && n>=3) out[n-1]=out[n-2]=out[n-3]='.';
    out[n]=0;
}
