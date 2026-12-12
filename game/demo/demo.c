#include "game_sdk.h"

enum { DEMO_SAVE=0x44534d31U };
static volatile uint32_t data_probe=0x4d374441U;
static volatile uint32_t bss_probe;
static uint32_t *score;
static int32_t x,y;
static uint32_t began, previous_step, last_press, last_release;
static const char *save_status;
static char resource[32];
static int aim_x,aim_y;
static const uint16_t sprite[]={
    0,0,0x07ff,0x07ff,0,0,
    0,0x07ff,0xffff,0xffff,0x07ff,0,
    0x07ff,0xffff,0xffff,0xffff,0xffff,0x07ff,
    0,0x07ff,0xffff,0xffff,0x07ff,0,
    0,0,0x07ff,0x07ff,0,0
};

static void number_text(const GameSdk *sdk,int x_pos,int y_pos,uint32_t value)
{
    char text[11];
    unsigned i=sizeof text-1;
    text[i]=0;
    do {
        text[--i]=(char)('0'+value%10U);
        value/=10U;
    } while (value);
    sdk->text(x_pos,y_pos,&text[i],0xffff);
}


static int load_score(const GameSdk *sdk)
{
    uint32_t save[2]={0};
    int handle=sdk->open("score.bin",GAME_SAVE_READ);
    if (handle<0) return 0;
    uint32_t size=0;
    int valid=!sdk->size_file((uint32_t)handle,&size) && size==sizeof save &&
        sdk->read((uint32_t)handle,save,sizeof save)==(int)sizeof save && save[0]==DEMO_SAVE;
    if (sdk->close((uint32_t)handle)) valid=0;
    if (valid) *score=save[1];
    return valid;
}

static void save_score(const GameSdk *sdk)
{
    int handle=sdk->open("score.bin",GAME_SAVE_UPDATE);
    uint32_t save[2]={DEMO_SAVE,*score};
    if (handle<0) { save_status="SAVE OPEN ERROR"; sdk->log(0x11); return; }
    int ok=!sdk->seek((uint32_t)handle,0) &&
        sdk->write((uint32_t)handle,save,sizeof save)==(int)sizeof save;
    if (sdk->close((uint32_t)handle)) ok=0;
    if (!ok) { save_status="SAVE WRITE ERROR"; sdk->log(0x12); return; }
    uint32_t expected=*score;
    ok=load_score(sdk) && *score==expected;
    *score=expected;
    save_status=ok?"SAVE READBACK OK":"SAVE READBACK ERROR";
    sdk->log(ok?0x20:0x13);
}

static int initialize(const GameSdk *sdk)
{
    if (sdk->version!=GAME_SDK_VERSION || sdk->size<sizeof *sdk ||
        sdk->width!=320 || sdk->height!=240 || sdk->pixel_format!=GAME_RGB565)
        return 1;
    if (data_probe!=0x4d374441U || bss_probe) { sdk->log(0xe1); return 1; }
    data_probe=0;
    bss_probe=1;
    score=sdk->alloc(sizeof *score,4);
    if (!score || *score) { sdk->log(0xe2); return 1; }
    x=148; y=110; aim_x=252; aim_y=80;
    last_press=last_release=10;
    began=previous_step=sdk->millis();
    save_status=load_score(sdk)?"SAVE RESTORED":"A: SAVE SCORE AND VERIFY";
    int h=sdk->open("resource.txt",GAME_RESOURCE);
    int count=h>=0?sdk->read((uint32_t)h,resource,sizeof resource-1U):0;
    if (h>=0 && sdk->close((uint32_t)h)) count=0;
    if (count>0) resource[count]=0;
    sdk->log(count>0?1:0xe3);
    return 0;
}

static void draw(const GameSdk *sdk,uint32_t now,uint32_t buttons)
{
    static const char *const keys[]={"U","D","LT","RT","A","B","ST","SE","L","R"};
    sdk->clear(0x08e7);
    sdk->text(12,9,"RAM RUNNER  /  GAME SDK V1",0xffff);
    sdk->text(12,25,"SCORE",0x97be);
    number_text(sdk,65,25,*score);
    sdk->text(168,25,"TIME",0x97be);
    number_text(sdk,206,25,(now-began)/1000U);
    sdk->rect(8,43,304,132,0x2252);
    sdk->rect(aim_x,aim_y,12,12,0xfda0);
    sdk->rect(x,y,12,12,0x116c);
    (void)sdk->bitmap(x+3,y+3,6,5,sprite);
    for (unsigned i=0;i<10;++i) {
        int x_pos=12+(int)i*30;
        uint16_t color=(buttons&(1U<<i))?0x07e0:0x97be;
        if (last_press==i) sdk->rect(x_pos,199,19,1,0xffff);
        if (last_release==i) sdk->rect(x_pos,202,19,1,0xfda0);
        sdk->text(x_pos,186,keys[i],color);
    }
    sdk->text(12,207,resource[0]?resource:"RESOURCE READ FAILED",0x97be);
    sdk->text(12,221,save_status,0xffff);
    sdk->text(230,221,"B: EXIT",0xffff);
    (void)sdk->present();
}

__attribute__((section(".text.game_entry")))
int32_t game_entry(const GameSdk *sdk,uint32_t phase)
{
    if (phase==GAME_INIT) return initialize(sdk);
    if (phase==GAME_STOP) return 0;
    if (phase!=GAME_FRAME) return 1;
    if (sdk->exit_requested()) return 0;
    GameEvent e;
    while (sdk->event(&e)) {
        if (e.type==GAME_RELEASE) { last_release=e.button; continue; }
        last_press=e.button;
        if (e.button==GAME_B) { sdk->exit(); return 0; }
        if (e.button==GAME_A) save_score(sdk);
    }

    uint32_t buttons=sdk->buttons(), now=sdk->millis();
    uint32_t elapsed=now-previous_step;
    if (elapsed>50U) elapsed=50U;
    previous_step=now;
    int speed=(int)elapsed/5+(int)((buttons>>GAME_R)&1U);
    if (buttons&(1U<<GAME_L)) speed=speed/2;
    x+=speed*((int)((buttons>>GAME_RIGHT)&1U)-(int)((buttons>>GAME_LEFT)&1U));
    y+=speed*((int)((buttons>>GAME_DOWN)&1U)-(int)((buttons>>GAME_UP)&1U));
    if (x<10) x=10;
    if (x>298) x=298;
    if (y<45) y=45;
    if (y>161) y=161;
    if (x<aim_x+12 && x+12>aim_x && y<aim_y+12 && y+12>aim_y) {
        ++*score;
        aim_x=12+(int)(*score*71U%282U);
        aim_y=48+(int)(*score*53U%110U);
    }
    draw(sdk,now,buttons);
    sdk->delay(1);
    return 0;
}
