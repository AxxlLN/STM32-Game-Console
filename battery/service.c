#include "adc.h"
#include "FreeRTOS.h"
#include "task.h"

_Static_assert(sizeof(BatteryRecord)==296,"Battery SWD ABI");
_Static_assert(BATTERY_DIVIDER_PPM>=1000000 && BATTERY_DIVIDER_PPM<=4000000,"divider range");

__attribute__((section(".battery_diag"))) volatile BatteryRecord bringup_battery;
static BatteryAdc adc={.last_success=BATTERY_NO_PHASE,.failed_phase=BATTERY_NO_PHASE};
static BatteryFilter filter;
static BatteryReading published;
static __attribute__((section(".rtos_ram.battery"))) BatteryTest battery_test;

unsigned battery_service_step(uint32_t now,unsigned rgb_override)
{
    volatile BatteryRecord *record=&bringup_battery;
    if (record->magic!=BATTERY_MAGIC) {
        record->magic=BATTERY_MAGIC;
        record->version=2;
        record->size=sizeof(*record);
        record->divider_ppm=BATTERY_DIVIDER_PPM;
        record->vref_cal=battery_hw_factory();
    }
    unsigned result=battery_adc_step(&adc,now);
    record->adc_phase=adc.phase;
    record->last_success=adc.last_success;
    record->failed_phase=adc.failed_phase;
    if (result!=BATTERY_ADC_WAIT) {
        record->adc_raw=battery_mean(adc.pa0);
        record->vref_raw=battery_mean(adc.reference);
        record->adc1_min=adc.pa0.min;
        record->adc1_max=adc.pa0.max;
        record->adc1_count=adc.pa0.count;
        record->adc3_min=adc.reference.min;
        record->adc3_max=adc.reference.max;
        record->adc3_count=adc.reference.count;
        record->sample_count=0;
        record->vdda_mv=0;
        record->input_mv=0;
        record->raw_mv=0;
        record->invalid_reason=BATTERY_VALID;
        if (result==BATTERY_ADC_OK) {
            uint32_t vdda,input,mv;
            record->sample_count=BATTERY_SAMPLES;
            ++record->batches;
            unsigned reason=battery_convert(record->adc_raw,record->vref_raw,record->vref_cal,
                                           BATTERY_DIVIDER_PPM,&vdda,&input,&mv);
            record->vdda_mv=vdda;
            record->input_mv=input;
            record->raw_mv=mv;
            record->invalid_reason=reason;
            if (reason==BATTERY_VALID) battery_filter(&filter,mv,input,vdda);
            else {
                if (reason==BATTERY_VBAT_LOW || reason==BATTERY_VBAT_HIGH) ++record->voltage_rejects;
                if (reason==BATTERY_VREF_CODE || reason==BATTERY_VREF_CAL ||
                    reason==BATTERY_VDDA_RANGE) ++record->vref_rejects;
                battery_invalid(&filter,BATTERY_ADC_OK);
            }
        } else {
            ++record->adc_errors;
            if (result==BATTERY_ADC_TIMEOUT) ++record->adc_timeouts;
            battery_invalid(&filter,result);
        }
        record->adc_hz=battery_hw_clock();
        battery_hw_snapshot(&record->registers);
        BatteryReading reading=filter.reading;
        record->filtered_mv=reading.filtered_mv;
        record->percent=reading.percent;
        record->notice=reading.notice;
        record->notice_id=reading.notice_id;
        record->status=reading.status;
        record->adc_status=reading.adc_status;
        BatteryTest test={
            .pa0_mean=record->adc_raw,.pa0_min=record->adc1_min,.pa0_max=record->adc1_max,.pa0_count=record->adc1_count,
            .ref_mean=record->vref_raw,.ref_min=record->adc3_min,.ref_max=record->adc3_max,.ref_count=record->adc3_count,
            .input_mv=record->input_mv,.vdda_mv=record->vdda_mv,.raw_mv=record->raw_mv,
            .adc_status=result,.invalid_reason=record->invalid_reason,.adc_errors=record->adc_errors,
            .voltage_rejects=record->voltage_rejects,.adc_hz=record->adc_hz
        };
        taskENTER_CRITICAL();
        published=reading;
        battery_test=test;
        taskEXIT_CRITICAL();
    }
    record->rgb_override=rgb_override!=BATTERY_RGB_AUTO;
    unsigned rgb=record->rgb_override?rgb_override:battery_rgb(filter.reading);
    record->rgb_status=rgb;
    return rgb;
}

BatteryReading battery_snapshot(void)
{
    taskENTER_CRITICAL();
    BatteryReading snapshot=published;
    taskEXIT_CRITICAL();
    return snapshot;
}

BatteryTest battery_diagnostic(void)
{
    taskENTER_CRITICAL();
    BatteryTest snapshot=battery_test;
    taskEXIT_CRITICAL();
    return snapshot;
}
