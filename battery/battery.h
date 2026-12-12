#ifndef CONSOLE_BATTERY_H
#define CONSOLE_BATTERY_H
#include <stdbool.h>
#include <stdint.h>

enum { BATTERY_SAMPLES=64, BATTERY_UNKNOWN=0, BATTERY_ESTIMATE=1 };
enum { BATTERY_ADC_WAIT, BATTERY_ADC_OK, BATTERY_ADC_OVERRUN, BATTERY_ADC_TIMEOUT,
       BATTERY_ADC_INVALID, BATTERY_ADC_CLOCK, BATTERY_ADC_CONFIG };
enum { BATTERY_NOTICE_NONE, BATTERY_NOTICE_LOW, BATTERY_NOTICE_CRITICAL };
#define BATTERY_RGB_AUTO UINT32_MAX
enum { BATTERY_VALID, BATTERY_PA0_CODE, BATTERY_VREF_CODE, BATTERY_VREF_CAL,
       BATTERY_VDDA_RANGE, BATTERY_DIVIDER, BATTERY_VBAT_LOW, BATTERY_VBAT_HIGH };
#define BATTERY_NO_PHASE UINT32_MAX
#define BATTERY_MAGIC UINT32_C(0x31544142)

typedef struct {
    uint32_t status, adc_status, filtered_mv, input_mv, vdda_mv, percent, notice, notice_id;
} BatteryReading;

typedef struct {
    BatteryReading reading;
    uint32_t filtered_q8;
    bool low_shown, critical_shown;
} BatteryFilter;

typedef struct {
    uint32_t pcsel,sqr1,smpr1,smpr2,difsel,cfgr,cfgr2,cr,isr,last_isr,calfact,calfact2;
} BatteryAdcRegisters;

typedef struct {
    uint32_t device,gpioa_moder,gpioa_pupdr,gpioa_afr0,syscfg_pmcr,rcc_cr,pllckselr,pllcfgr,
        pll2divr,pll2fracr,d3ccipr,ahb1enr,ahb4enr,adc12_ccr,adc3_ccr;
    BatteryAdcRegisters adc1,adc3;
} BatteryRegisters;

typedef struct {
    uint32_t magic, version, size, adc_raw, vref_raw, vdda_mv, input_mv, raw_mv,
        filtered_mv, percent, divider_ppm, sample_count, adc_errors, adc_timeouts,
        status, adc_status, rgb_status, vref_cal, batches, adc_phase, failed_phase,
        notice, notice_id, rgb_override;
    uint32_t invalid_reason, vref_rejects, voltage_rejects, last_success,
        adc_hz, adc1_min, adc1_max, adc1_count, adc3_min, adc3_max, adc3_count;
    BatteryRegisters registers;
} BatteryRecord;

extern volatile BatteryRecord bringup_battery;
unsigned battery_percent(unsigned mv);
unsigned battery_convert(uint32_t raw,uint32_t reference,uint32_t factory,uint32_t divider,
                     uint32_t *vdda,uint32_t *input,uint32_t *battery_mv);
void battery_filter(BatteryFilter *filter,uint32_t mv,uint32_t input,uint32_t vdda);
void battery_invalid(BatteryFilter *filter,unsigned adc_status);
const char *battery_reason_label(unsigned reason);
typedef struct {
    uint32_t pa0_mean,pa0_min,pa0_max,pa0_count,ref_mean,ref_min,ref_max,ref_count,
        input_mv,vdda_mv,raw_mv,adc_status,invalid_reason,adc_errors,voltage_rejects,adc_hz;
} BatteryTest;
BatteryTest battery_diagnostic(void);
const char *battery_adc_label(unsigned status);
unsigned battery_rgb(BatteryReading reading);
BatteryReading battery_snapshot(void);
unsigned battery_service_step(uint32_t now,unsigned rgb_override);
#endif
