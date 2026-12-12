#include "battery.h"
#include "rgb.h"

unsigned battery_percent(unsigned mv)
{
    static const uint16_t thresholds[]={3300,3500,3650,3700,3750,3800,3850,3920,4000,4100,4200};
    if (mv<=thresholds[0]) return 0;
    for (unsigned i=1;i<sizeof thresholds/sizeof *thresholds;++i) {
        if (mv<=thresholds[i]) {
            unsigned span=thresholds[i]-thresholds[i-1];
            return (i-1U)*10U+((mv-thresholds[i-1])*10U+span/2U)/span;
        }
    }
    return 100;
}

unsigned battery_convert(uint32_t raw,uint32_t reference,uint32_t factory,uint32_t divider,
                     uint32_t *vdda,uint32_t *input,uint32_t *battery_mv)
{
    *vdda=0; *input=0; *battery_mv=0;
    if (raw>65535U) return BATTERY_PA0_CODE;
    if (!reference || reference>=65535U) return BATTERY_VREF_CODE;
    if (!factory || factory>=65535U) return BATTERY_VREF_CAL;
    if (divider<1000000U || divider>4000000U) return BATTERY_DIVIDER;
    *vdda=(3300U*factory+reference/2U)/reference;
    if (*vdda<2700U || *vdda>3600U) return BATTERY_VDDA_RANGE;
    *input=(raw * *vdda+32767U)/65535U;
    *battery_mv=(uint32_t)(((uint64_t)*input*divider+500000U)/1000000U);
    if (*battery_mv<2600U) return BATTERY_VBAT_LOW;
    if (*battery_mv>4400U) return BATTERY_VBAT_HIGH;
    return BATTERY_VALID;
}

void battery_filter(BatteryFilter *f,uint32_t mv,uint32_t input,uint32_t vdda)
{
    BatteryReading *r=&f->reading;
    bool first=r->status!=BATTERY_ESTIMATE;
    int32_t target=(int32_t)(mv*256U);
    if (first) f->filtered_q8=(uint32_t)target;
    else f->filtered_q8=(uint32_t)((int32_t)f->filtered_q8+(target-(int32_t)f->filtered_q8)/4);
    r->status=BATTERY_ESTIMATE;
    r->adc_status=BATTERY_ADC_OK;
    r->input_mv=input;
    r->vdda_mv=vdda;
    r->filtered_mv=(f->filtered_q8+128U)/256U;
    unsigned candidate=battery_percent(r->filtered_mv), old=r->percent;
    if (first || candidate>=old+2U || candidate+2U<=old ||
        (candidate<=20U && old>20U) || (candidate<=10U && old>10U) ||
        (candidate<=5U && old>5U) || candidate==0U || candidate==100U)
        r->percent=candidate;

    if (candidate>15U) f->low_shown=false;
    if (candidate>8U) f->critical_shown=false;
    unsigned notice=BATTERY_NOTICE_NONE;
    if (candidate<=5U && !f->critical_shown) {
        f->critical_shown=true;
        f->low_shown=true;
        notice=BATTERY_NOTICE_CRITICAL;
    } else if (candidate<=10U && !f->low_shown) {
        f->low_shown=true;
        notice=BATTERY_NOTICE_LOW;
    }
    if (notice) { r->notice=notice; ++r->notice_id; }
}

void battery_invalid(BatteryFilter *f,unsigned status)
{
    f->reading.status=BATTERY_UNKNOWN;
    f->reading.adc_status=status;
    f->reading.filtered_mv=0;
    f->reading.input_mv=0;
    f->reading.vdda_mv=0;
    f->reading.percent=0;
}

unsigned battery_rgb(BatteryReading reading)
{
    if (reading.status!=BATTERY_ESTIMATE) return 0;
    if (reading.percent<=10U) return RGB_R;
    return reading.percent<=20U?(RGB_R|RGB_G):RGB_G;
}

const char *battery_adc_label(unsigned status)
{
    static const char *const labels[]={"WAIT","OK","OVR","TMO","BAD","CLK","CFG"};
    return status<sizeof labels/sizeof *labels?labels[status]:"?";
}

const char *battery_reason_label(unsigned reason)
{
    static const char *const labels[]={"NONE","PA0 CODE","VREF CODE","VREF CAL",
        "VDDA RANGE","DIVIDER","BATTERY LOW RANGE","BATTERY HIGH RANGE"};
    return reason<sizeof labels/sizeof *labels?labels[reason]:"?";
}
