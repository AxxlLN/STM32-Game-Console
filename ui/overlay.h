#ifndef XMB_OVERLAY_H
#define XMB_OVERLAY_H
#include "preferences.h"
#include "input.h"
#include "graphics.h"

bool xmb_chord_event(XmbChord *chord,InputEvent *event,uint16_t stable,bool *toggle);
bool xmb_overlay_update(unsigned mode,unsigned language,uint32_t now);
void xmb_overlay_draw(GfxSurface *surface,unsigned mode,bool clock_left);
#endif
