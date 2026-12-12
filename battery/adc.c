#include "adc.h"

static void phase(BatteryAdc *adc,unsigned next,uint32_t now)
{
    adc->phase=next;
    adc->since=now;
}

static unsigned failure(BatteryAdc *adc,unsigned status,uint32_t now)
{
    adc->failed_phase=adc->phase;
    phase(adc,BAT_ADC_RETRY,now);
    return status;
}

unsigned battery_adc_step(BatteryAdc *a,uint32_t now)
{
    uint32_t elapsed=now-a->since;
    unsigned result;
    switch (a->phase) {
    case BAT_ADC_RETRY:
        if (elapsed<1000U) return BATTERY_ADC_WAIT;
        /* fall through */
    case BAT_ADC_POWER:
        a->pa0=(BatterySamples){0};
        a->reference=(BatterySamples){0};
        if (!battery_hw_prepare()) return failure(a,BATTERY_ADC_CLOCK,now);
        a->last_success=BAT_ADC_POWER;
        phase(a,BAT_ADC_REGULATOR,now);
        return BATTERY_ADC_WAIT;
    case BAT_ADC_REGULATOR:
        if (!elapsed || !battery_hw_regulator_ready()) break;
        a->last_success=BAT_ADC_REGULATOR;
        battery_hw_calibrate(false);
        phase(a,BAT_ADC_CAL_PA0,now);
        return BATTERY_ADC_WAIT;
    case BAT_ADC_CAL_PA0:
        if (!battery_hw_calibrated(false)) break;
        a->last_success=BAT_ADC_CAL_PA0;
        battery_hw_calibrate(true);
        phase(a,BAT_ADC_CAL_REF,now);
        return BATTERY_ADC_WAIT;
    case BAT_ADC_CAL_REF:
        if (!battery_hw_calibrated(true)) break;
        a->last_success=BAT_ADC_CAL_REF;
        phase(a,BAT_ADC_CAL_SETTLE,now);
        return BATTERY_ADC_WAIT;
    case BAT_ADC_CAL_SETTLE:
        /* ST requires at least four ADC clocks between ADCAL clear and ADEN. */
        if (!elapsed) return BATTERY_ADC_WAIT;
        battery_hw_enable();
        phase(a,BAT_ADC_ENABLE,now);
        return BATTERY_ADC_WAIT;
    case BAT_ADC_ENABLE:
        if (!battery_hw_ready()) break;
        a->last_success=BAT_ADC_ENABLE;
        /* VREFINT was enabled during prepare and has settled during calibration. */
        goto start;
    case BAT_ADC_PERIOD:
        if (now-a->period_start<1000U) return BATTERY_ADC_WAIT;
    start:
        a->pa0=(BatterySamples){0};
        a->reference=(BatterySamples){0};
        a->period_start=now;
        phase(a,BAT_ADC_PA0,now);
        result=battery_hw_start(false);
        if (result!=BATTERY_ADC_OK) return failure(a,result,now);
        return BATTERY_ADC_WAIT;
    case BAT_ADC_PA0:
    case BAT_ADC_REF: {
        bool reference=a->phase==BAT_ADC_REF;
        result=battery_hw_result(reference,reference?&a->reference:&a->pa0);
        if (result==BATTERY_ADC_WAIT) break;
        if (result!=BATTERY_ADC_OK) return failure(a,result,now);
        a->last_success=a->phase;
        if (reference) {
            phase(a,BAT_ADC_PERIOD,now);
            return BATTERY_ADC_OK;
        }
        phase(a,BAT_ADC_REF,now);
        result=battery_hw_start(true);
        if (result!=BATTERY_ADC_OK) return failure(a,result,now);
        return BATTERY_ADC_WAIT;
    }
    default: return failure(a,BATTERY_ADC_INVALID,now);
    }
    if (elapsed<100U) return BATTERY_ADC_WAIT;
    if (a->phase==BAT_ADC_PA0 || a->phase==BAT_ADC_REF) {
        bool reference=a->phase==BAT_ADC_REF;
        battery_hw_abort(reference,reference?&a->reference:&a->pa0);
    }
    return failure(a,BATTERY_ADC_TIMEOUT,now);
}
