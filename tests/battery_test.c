#include "adc.h"
#include "rgb.h"
#include <assert.h>
#include <stddef.h>

_Static_assert(sizeof(BatteryRecord)==296,"SWD record size");
_Static_assert(offsetof(BatteryRecord,adc_raw)==12,"ADC dump offset");
_Static_assert(offsetof(BatteryRecord,status)==56,"status dump offset");
_Static_assert(offsetof(BatteryRecord,rgb_override)==92,"RGB dump offset");

static bool has_clock=true, regulator=true, calibrated=true, enabled=true;
static unsigned conversion=BATTERY_ADC_OK, starts, resets;
static bool converting, last_reference;
bool battery_hw_prepare(void) { ++resets; converting=false; return has_clock; }
bool battery_hw_regulator_ready(void) { return regulator; }
void battery_hw_calibrate(bool reference) { (void)reference; }
bool battery_hw_calibrated(bool reference) { (void)reference; return calibrated; }
void battery_hw_enable(void) {}
bool battery_hw_ready(void) { return enabled; }
unsigned battery_hw_start(bool reference)
{
    assert(!converting);
    converting=true;
    last_reference=reference;
    ++starts;
    return BATTERY_ADC_OK;
}
void battery_hw_abort(bool reference,BatterySamples *samples)
{
    assert(converting && reference==last_reference);
    converting=false;
    battery_add_sample(samples,123U);
}
unsigned battery_hw_result(bool reference,BatterySamples *samples)
{
    assert(converting && reference==last_reference);
    if (conversion==BATTERY_ADC_OK) {
        for (unsigned i=0;i<BATTERY_SAMPLES;++i) battery_add_sample(samples,reference?24000:38000);
        converting=false;
    }
    return conversion;
}

static void math_test(void)
{
    uint32_t vdda,input,mv;
    assert(battery_convert(38000,24000,24000,2000000,&vdda,&input,&mv)==BATTERY_VALID);
    assert(vdda==3300 && input==1913 && mv==3826);
    assert(battery_convert(38000,25000,24000,2000000,&vdda,&input,&mv)==BATTERY_VALID);
    assert(vdda==3168 && input==1837 && mv==3674);
    assert(battery_convert(38000,24000,24000,2100000,&vdda,&input,&mv)==BATTERY_VALID);
    assert(mv==4017);
    assert(battery_convert(167,25516,24387,2000000,&vdda,&input,&mv)==BATTERY_VBAT_LOW);
    assert(vdda==3154 && input==8 && mv==16);
    assert(battery_convert(65535,24000,24000,2000000,&vdda,&input,&mv)==BATTERY_VBAT_HIGH);
    assert(battery_convert(65536,24000,24000,2000000,&vdda,&input,&mv)==BATTERY_PA0_CODE);
    assert(battery_convert(0,24000,24000,2000000,&vdda,&input,&mv)==BATTERY_VBAT_LOW);
    assert(battery_convert(38000,0,24000,2000000,&vdda,&input,&mv)==BATTERY_VREF_CODE);
    assert(battery_convert(38000,24000,65535,2000000,&vdda,&input,&mv)==BATTERY_VREF_CAL);
    assert(battery_convert(38000,40000,24000,2000000,&vdda,&input,&mv)==BATTERY_VDDA_RANGE);
    assert(battery_convert(64000,24000,24000,2000000,&vdda,&input,&mv)==BATTERY_VBAT_HIGH);
    assert(battery_convert(38000,24000,24000,4000001,&vdda,&input,&mv)==BATTERY_DIVIDER);
    BatterySamples s={0};
    assert(battery_mean(s)==0);
    for (unsigned i=0;i<64;++i) battery_add_sample(&s,65535-i);
    assert(s.min==65472 && s.max==65535 && s.count==64 && battery_mean(s)==65504);
    const unsigned mv_points[]={3300,3500,3650,3700,3750,3800,3850,3920,4000,4100,4200};
    for (unsigned i=0;i<sizeof mv_points/sizeof *mv_points;++i)
        assert(battery_percent(mv_points[i])==i*10U);
    assert(battery_percent(3885)==65 && battery_percent(0)==0 && battery_percent(5000)==100);
}

static void filter_test(void)
{
    BatteryFilter f={0};
    assert(battery_rgb(f.reading)==0);
    battery_filter(&f,3800,1900,3300);
    assert(f.reading.percent==50 && battery_rgb(f.reading)==RGB_G);
    battery_filter(&f,3815,1908,3300);
    assert(f.reading.filtered_mv==3804 && f.reading.percent==50);
    battery_filter(&f,4200,2100,3300);
    assert(f.reading.filtered_mv==3903 && f.reading.percent>50 && f.reading.percent<100);
    battery_invalid(&f,BATTERY_ADC_TIMEOUT);
    assert(battery_rgb(f.reading)==0 && f.reading.adc_status==BATTERY_ADC_TIMEOUT);
    battery_filter(&f,3650,1825,3300);
    assert(f.reading.percent==20 && battery_rgb(f.reading)==(RGB_R|RGB_G));
    battery_invalid(&f,BATTERY_ADC_OVERRUN);
    battery_filter(&f,3500,1750,3300);
    assert(battery_rgb(f.reading)==RGB_R);
    assert(f.reading.notice==BATTERY_NOTICE_LOW && f.reading.notice_id==1);
    for (unsigned i=0;i<20;++i) battery_filter(&f,3300,1650,3300);
    assert(f.reading.notice==BATTERY_NOTICE_CRITICAL && f.reading.notice_id==2);
    assert(f.reading.percent==0);
    battery_invalid(&f,BATTERY_ADC_INVALID);
    battery_filter(&f,3300,1650,3300);
    assert(f.reading.notice_id==2);
    for (unsigned i=0;i<20;++i) battery_filter(&f,3800,1900,3300);
    for (unsigned i=0;i<30;++i) battery_filter(&f,3500,1750,3300);
    assert(f.reading.notice==BATTERY_NOTICE_LOW && f.reading.notice_id==3);
}

static void adc_test(void)
{
    BatteryAdc a={0};
    uint32_t t=UINT32_MAX-40U;
    for (unsigned i=0;i<7;++i,t+=10U) assert(battery_adc_step(&a,t)==BATTERY_ADC_WAIT);
    assert(battery_adc_step(&a,t)==BATTERY_ADC_OK);
    assert(a.phase==BAT_ADC_PERIOD && battery_mean(a.pa0)==38000 && battery_mean(a.reference)==24000 && starts==2);
    assert(a.last_success==BAT_ADC_REF && a.pa0.count==64 && a.reference.count==64);
    assert(battery_adc_step(&a,a.period_start+999U)==BATTERY_ADC_WAIT && starts==2);
    t=a.period_start+1000U;
    assert(battery_adc_step(&a,t)==BATTERY_ADC_WAIT && starts==3);
    conversion=BATTERY_ADC_OVERRUN;
    assert(battery_adc_step(&a,t+10U)==BATTERY_ADC_OVERRUN && a.failed_phase==BAT_ADC_PA0);
    assert(battery_adc_step(&a,t+1009U)==BATTERY_ADC_WAIT && resets==1);
    assert(battery_adc_step(&a,t+1010U)==BATTERY_ADC_WAIT && resets==2);
    regulator=false;
    assert(battery_adc_step(&a,t+1109U)==BATTERY_ADC_WAIT);
    assert(battery_adc_step(&a,t+1110U)==BATTERY_ADC_TIMEOUT && a.failed_phase==BAT_ADC_REGULATOR);
    regulator=true;
    has_clock=false;
    assert(battery_adc_step(&a,t+2110U)==BATTERY_ADC_CLOCK && resets==3);
    has_clock=true;
    conversion=BATTERY_ADC_OK;
    for (unsigned i=0;i<7;++i) assert(battery_adc_step(&a,t+3110U+10U*i)==BATTERY_ADC_WAIT);
    assert(battery_adc_step(&a,t+3180U)==BATTERY_ADC_OK && resets==4);
    assert(battery_adc_step(&a,t+4160U)==BATTERY_ADC_WAIT);
    assert(battery_adc_step(&a,t+4170U)==BATTERY_ADC_WAIT);
    conversion=BATTERY_ADC_WAIT;
    assert(battery_adc_step(&a,t+4269U)==BATTERY_ADC_WAIT);
    assert(battery_adc_step(&a,t+4270U)==BATTERY_ADC_TIMEOUT && a.failed_phase==BAT_ADC_REF);
    assert(a.last_success==BAT_ADC_PA0 && a.reference.count==1 && a.reference.min==123U);
}

int main(void)
{
    math_test();
    filter_test();
    adc_test();
}
