#ifndef CONSOLE_BATTERY_ADC_H
#define CONSOLE_BATTERY_ADC_H
#include "battery.h"

enum { BAT_ADC_POWER, BAT_ADC_REGULATOR, BAT_ADC_CAL_PA0, BAT_ADC_CAL_REF,
       BAT_ADC_ENABLE, BAT_ADC_PERIOD, BAT_ADC_PA0, BAT_ADC_REF, BAT_ADC_RETRY, BAT_ADC_CAL_SETTLE };
typedef struct { uint32_t min,max,sum,count; } BatterySamples;

static inline void battery_add_sample(BatterySamples *samples,uint32_t value)
{
    if (samples->count==0 || value<samples->min) samples->min=value;
    if (value>samples->max) samples->max=value;
    samples->sum+=value;
    ++samples->count;
}

static inline uint32_t battery_mean(BatterySamples s)
{
    return s.count?(s.sum+s.count/2U)/s.count:0;
}

typedef struct {
    uint32_t phase, since, period_start, failed_phase, last_success;
    BatterySamples pa0,reference;
} BatteryAdc;

unsigned battery_adc_step(BatteryAdc *adc,uint32_t now);

/* Private register backend, also implemented by the host test. */
bool battery_hw_prepare(void);
bool battery_hw_regulator_ready(void);
void battery_hw_calibrate(bool reference);
bool battery_hw_calibrated(bool reference);
void battery_hw_enable(void);
bool battery_hw_ready(void);
unsigned battery_hw_start(bool reference);
void battery_hw_abort(bool reference,BatterySamples *samples);
unsigned battery_hw_result(bool reference,BatterySamples *samples);
uint32_t battery_hw_factory(void);
uint32_t battery_hw_clock(void);
void battery_hw_snapshot(volatile BatteryRegisters *registers);
#endif
