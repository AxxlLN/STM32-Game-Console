#include "drivers/battery.h"
#include "board.h"
#include "stm32h7xx_ll_adc.h"

static ADC_HandleTypeDef input, reference;
static uint32_t next_sample, input_sum, reference_sum;
static unsigned samples;
static bool ready;
BatteryReading battery_reading = { .state = NOT_TESTED };
uint32_t battery_error;

static bool adc_init(ADC_HandleTypeDef *adc, ADC_TypeDef *instance, uint32_t channel)
{
    adc->Instance = instance;
    adc->Init = (ADC_InitTypeDef) {
        .ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4,
        .Resolution = ADC_RESOLUTION_16B,
        .ScanConvMode = ADC_SCAN_DISABLE,
        .EOCSelection = ADC_EOC_SINGLE_CONV,
        .NbrOfConversion = 1,
        .ExternalTrigConv = ADC_SOFTWARE_START,
        .ConversionDataManagement = ADC_CONVERSIONDATA_DR,
        .Overrun = ADC_OVR_DATA_OVERWRITTEN,
    };
    ADC_ChannelConfTypeDef config = {
        .Channel = channel, .Rank = ADC_REGULAR_RANK_1,
        .SamplingTime = ADC_SAMPLETIME_810CYCLES_5,
        .SingleDiff = ADC_SINGLE_ENDED, .OffsetNumber = ADC_OFFSET_NONE,
    };
    return HAL_ADC_Init(adc) == HAL_OK &&
           HAL_ADCEx_Calibration_Start(adc, ADC_CALIB_OFFSET_LINEARITY, ADC_SINGLE_ENDED) == HAL_OK &&
           HAL_ADC_ConfigChannel(adc, &config) == HAL_OK;
}

bool battery_init(void)
{
    if (HAL_RCC_GetHCLKFreq() > 100000000U) {
        battery_error = 0x501U;
        battery_reading.state = FAIL;
        return false;
    }
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_ADC12_CLK_ENABLE();
    __HAL_RCC_ADC3_CLK_ENABLE();
    GPIO_InitTypeDef gpio = { .Pin = GPIO_PIN_0, .Mode = GPIO_MODE_ANALOG, .Pull = GPIO_NOPULL };
    HAL_GPIO_Init(GPIOA, &gpio);

    ready = adc_init(&input, ADC1, ADC_CHANNEL_16) && adc_init(&reference, ADC3, ADC_CHANNEL_VREFINT);
    battery_reading.state = ready ? RUNNING : FAIL;
    battery_error = ready ? 0 : 0x501U;
    next_sample = HAL_GetTick() + 1U;
    return ready;
}

static bool sample(ADC_HandleTypeDef *adc, uint32_t *sum)
{
    if (HAL_ADC_Start(adc) != HAL_OK) return false;
    HAL_StatusTypeDef status = HAL_ADC_PollForConversion(adc, 2U);
    if (status == HAL_OK) *sum += HAL_ADC_GetValue(adc);
    return HAL_ADC_Stop(adc) == HAL_OK && status == HAL_OK;
}

void battery_update(uint32_t now)
{
    if (!ready || !tick_due(now, next_sample)) return;
    next_sample = now + 20U;
    if (!sample(&input, &input_sum) || !sample(&reference, &reference_sum)) {
        battery_reading.state = FAIL;
        battery_error = 0x502U;
        samples = input_sum = reference_sum = 0;
        return;
    }
    if (++samples == 16U) {
        battery_reading = battery_calculate((uint16_t)((input_sum + 8U) / 16U),
                                            (uint16_t)((reference_sum + 8U) / 16U), *VREFINT_CAL_ADDR);
        battery_error = 0;
        if (battery_reading.state == FAIL) {
            bool invalid_reference = battery_reading.reference_mv < 1700U ||
                                     battery_reading.reference_mv > 3600U;
            battery_error = invalid_reference ? 0x503U : 0x504U;
        }
        samples = input_sum = reference_sum = 0;
    }
}
