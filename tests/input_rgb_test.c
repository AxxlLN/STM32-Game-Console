#include "input.h"
#include "rgb.h"
#include <assert.h>
#include <stddef.h>

#define BIT(n) (1U << (n))

static void check_event(Input *in, InputEventType type, InputButton button, uint32_t time, uint32_t duration)
{
    InputEvent event;
    assert(input_poll_event(in,&event));
    assert(event.type==type && event.button==button && event.timestamp==time && event.held_ms==duration);
}

static void debounce(void)
{
    Input in;
    assert(input_init(&in,&input_defaults));
    assert(input_active_low(0xffff,0xffff)==0);
    assert(input_active_low(0xff00,0xf3ff)==INPUT_MASK);
    assert(input_active_low(0xff7e,0xf7ff)==(BIT(BUTTON_UP)|BIT(BUTTON_SELECT)|BIT(BUTTON_R)));
    assert(!input_is_pressed(&in,(InputButton)-1) && !input_is_pressed(&in,INPUT_BUTTON_COUNT));
    input_update(&in,BIT(BUTTON_A),100);
    assert(!input_update(&in,0,100));
    input_update(&in,0,109);
    assert(!in.state.stable && in.counts.rejected[BUTTON_A]==1);
    input_update(&in,BIT(BUTTON_A),110);
    input_update(&in,BIT(BUTTON_A)|BIT(BUTTON_B),115);
    input_update(&in,BIT(BUTTON_A)|BIT(BUTTON_B),120);
    assert(input_snapshot(&in).pressed==BIT(BUTTON_A));
    assert(input_is_pressed(&in,BUTTON_A) && !input_is_pressed(&in,BUTTON_B));
    input_update(&in,BIT(BUTTON_A)|BIT(BUTTON_B),125);
    assert(in.state.stable==(BIT(BUTTON_A)|BIT(BUTTON_B)));
    input_update(&in,BIT(BUTTON_B),130);
    input_update(&in,BIT(BUTTON_A)|BIT(BUTTON_B),136);
    input_update(&in,BIT(BUTTON_B),137);
    input_update(&in,BIT(BUTTON_B),147);
    assert(in.state.released==BIT(BUTTON_A) && in.counts.rejected[BUTTON_A]==2);
    check_event(&in,BUTTON_PRESS,BUTTON_A,120,0);
    check_event(&in,BUTTON_PRESS,BUTTON_B,125,0);
    check_event(&in,BUTTON_RELEASE,BUTTON_A,147,27);
    input_update(&in,BIT(BUTTON_B),148);
    assert(!in.state.released && !in.length);
}

static void hold_repeat(void)
{
    Input in;
    uint32_t start=UINT32_MAX-125;
    assert(input_init(&in,&input_defaults));
    for (unsigned ms=0; ms<=604; ++ms)
        input_update(&in,ms<590 ? BIT(BUTTON_L) : 0,start+ms);
    check_event(&in,BUTTON_PRESS,BUTTON_L,start+10,0);
    check_event(&in,BUTTON_REPEAT,BUTTON_L,start+410,400);
    check_event(&in,BUTTON_REPEAT,BUTTON_L,start+490,480);
    check_event(&in,BUTTON_HOLD,BUTTON_L,start+510,500);
    check_event(&in,BUTTON_REPEAT,BUTTON_L,start+570,560);
    check_event(&in,BUTTON_RELEASE,BUTTON_L,start+600,590);
    assert(!in.length && !in.state.held && in.counts.hold[BUTTON_L]==1);
    assert(in.counts.max_hold[BUTTON_L]==590);
}

static void chords_and_overflow(void)
{
    static const uint16_t chords[]={BIT(BUTTON_UP)|BIT(BUTTON_A),BIT(BUTTON_LEFT)|BIT(BUTTON_B),
        BIT(BUTTON_RIGHT)|BIT(BUTTON_A)|BIT(BUTTON_B),BIT(BUTTON_L)|BIT(BUTTON_R),
        BIT(BUTTON_START)|BIT(BUTTON_SELECT),BIT(BUTTON_UP)|BIT(BUTTON_DOWN)|BIT(BUTTON_LEFT)|BIT(BUTTON_RIGHT),
        INPUT_MASK};
    Input in;
    InputConfig cfg=input_defaults;
    cfg.hold_mask=cfg.repeat_mask=cfg.debounce_ms=0;
    cfg.repeat_ms=0;
    assert(input_init(&in,&cfg));
    uint32_t stamp=0;
    for (unsigned n=0; n<sizeof chords/sizeof *chords; ++n) {
        input_update(&in,chords[n],stamp++);
        assert(in.state.stable==chords[n] && in.state.pressed==chords[n]);
        input_update(&in,0,stamp++);
        assert(in.state.released==chords[n]);
    }
    assert(in.counts.maximum_simultaneous==10);
    input_clear_events(&in);
    for (unsigned i=0;i<100;++i)
        input_update(&in,(i&1) ? 0 : BIT(BUTTON_R),stamp+i);
    assert(in.length==64 && in.counts.dropped==36 && in.counts.overflows==36 && in.counts.high_water==64);
    assert(!in.state.stable && !in.counts.hold[BUTTON_R] && !in.counts.repeat[BUTTON_R]);
    for (unsigned i=36;i<100;++i)
        check_event(&in,i&1 ? BUTTON_RELEASE : BUTTON_PRESS,BUTTON_R,stamp+i,i&1);
    cfg.repeat_mask=INPUT_MASK;
    assert(!input_init(&in,&cfg));
    cfg.repeat_ms=1;
    cfg.repeat_delay_ms=1;
    assert(input_init(&in,&cfg));
    for (unsigned i=0;i<55;++i) input_update(&in,BIT(BUTTON_A),i);
    assert(in.length==48 && in.counts.dropped==7);
    for (unsigned i=55;i<75;++i)
        input_update(&in,((i&1) ? 0 : BIT(BUTTON_B))|BIT(BUTTON_A),i);
    assert(in.length==64);
    unsigned previous=0, edges=0;
    InputEvent event;
    while (input_poll_event(&in,&event)) {
        assert(event.timestamp>=previous);
        previous=event.timestamp;
        if (event.button==BUTTON_B) ++edges;
    }
    assert(edges==19 && in.state.stable==(BIT(BUTTON_A)|BIT(BUTTON_B)));
}

static uint8_t signal;
static void sample(uint8_t levels) { signal=levels; }

static void led(void)
{
    Rgb rgb;
    for (unsigned inverted=0;inverted<2;++inverted) {
        unsigned off=inverted ? RGB_ALL : 0;
        rgb_init(&rgb,sample,inverted);
        assert(signal==off);
        for (unsigned i=0;i<8;++i) {
            rgb_set_color(&rgb,i&1,i&2,i&4);
            assert(signal==(i^off));
        }
        rgb_set_enabled(&rgb,false);
        assert(signal==off);
        rgb_set_enabled(&rgb,true);
        assert(signal==(RGB_ALL^off));
        assert(!rgb_pattern(&rgb,RGB_BLINK,7,0,0,0,0));
        assert(!rgb_pattern(&rgb,(RgbMode)-1,7,0,10,5,0));
        assert(rgb_pattern(&rgb,RGB_BLINK,RGB_R,RGB_G,10,4,UINT32_MAX-2));
        assert(signal==(RGB_R^off));
        rgb_update(&rgb,1);
        assert(signal==off);
        rgb_update(&rgb,17);
        assert(signal==(RGB_R^off));
        assert(rgb_pattern(&rgb,RGB_STATUS,RGB_G,RGB_B,100,20,17));
        rgb_update(&rgb,37);
        assert(signal==(RGB_B^off));
        rgb_off(&rgb);
        assert(signal==off);
    }
}

int main(void)
{
    debounce();
    hold_repeat();
    chords_and_overflow();
    led();
}
