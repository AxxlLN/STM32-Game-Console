#include "overlay.h"

bool xmb_chord_event(XmbChord *c,InputEvent *e,uint16_t stable,bool *toggle)
{
    const unsigned keys=(1U<<BUTTON_L)|(1U<<BUTTON_R)|(1U<<BUTTON_SELECT);
    *toggle=false;
    if (!c->latched && (stable&keys)==keys) {
        c->latched=true;
        c->pending=0;
        *toggle=true;
    }
    if (e->button>=INPUT_BUTTON_COUNT) return false;
    unsigned bit=1U<<e->button;
    if (c->latched) {
        if (!(stable&keys)) c->latched=false;
        return !(keys&bit);
    }
    if (!(keys&bit)) return true;
    if (e->type==BUTTON_PRESS) c->pending|=bit;
    if (e->type!=BUTTON_RELEASE || !(c->pending&bit)) return false;
    c->pending&=~bit;
    e->type=BUTTON_PRESS;
    return true;
}
