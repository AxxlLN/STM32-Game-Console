#include "stm32h750xx.h"
#include "adc.h"

enum { PA0_CHANNEL=16, VREF_CHANNEL=19, ADC_DIV8=4, ADC_IRQ_PRIORITY=10 };
typedef struct {
    BatterySamples samples;
    volatile uint32_t status, last_isr;
} AdcBurst;

static __attribute__((section(".rtos_ram.battery"))) AdcBurst bursts[2];

static ADC_TypeDef *converter(bool reference) { return reference?ADC3:ADC1; }

static uint32_t pll2p_clock(void)
{
    uint32_t input=RCC->PLLCKSELR;
    unsigned m=(input&RCC_PLLCKSELR_DIVM2)>>RCC_PLLCKSELR_DIVM2_Pos;
    if (!m || (input&RCC_PLLCKSELR_PLLSRC)!=RCC_PLLCKSELR_PLLSRC_HSE ||
        (RCC->D3CCIPR&RCC_D3CCIPR_ADCSEL)!=0 || !(RCC->CR&RCC_CR_PLL2RDY) ||
        (RCC->PLLCFGR&(RCC_PLLCFGR_PLL2FRACEN|RCC_PLLCFGR_DIVP2EN))!=RCC_PLLCFGR_DIVP2EN)
        return 0;
    uint32_t div=RCC->PLL2DIVR;
    unsigned n=1U+((div&RCC_PLL2DIVR_N2)>>RCC_PLL2DIVR_N2_Pos);
    unsigned p=1U+((div&RCC_PLL2DIVR_P2)>>RCC_PLL2DIVR_P2_Pos);
    return (uint32_t)((UINT64_C(25000000)*n)/(m*p));
}

static unsigned revision_divisor(void)
{
    /* The conversion clock has an additional /2 starting with Rev V, per AN5312. */
    return (DBGMCU->IDCODE>>16)>0x1003U?2U:1U;
}

uint32_t battery_hw_clock(void)
{
    static const uint16_t divisors[]={1,2,4,6,8,10,12,16,32,64,128,256};
    if (!(RCC->AHB1ENR&RCC_AHB1ENR_ADC12EN)) return 0;
    uint32_t ccr=ADC12_COMMON->CCR;
    unsigned prescaler=(ccr&ADC_CCR_PRESC)>>ADC_CCR_PRESC_Pos;
    if ((ccr&ADC_CCR_CKMODE) || prescaler>=sizeof divisors/sizeof *divisors) return 0;
    return pll2p_clock()/(divisors[prescaler]*revision_divisor());
}

static uint32_t boost(uint32_t hz)
{
    if ((DBGMCU->IDCODE>>16)<=0x1003U) return hz>20000000U?ADC_CR_BOOST_0:0;
    if (hz<=6250000U) return 0;
    if (hz<=12500000U) return ADC_CR_BOOST_0;
    return hz<=25000000U?ADC_CR_BOOST_1:ADC_CR_BOOST;
}

static uint32_t sample_time(unsigned channel)
{
    return 7U<<((channel-10U)*3U); /* 810.5 conversion-clock cycles */
}

static void configure(ADC_TypeDef *adc,unsigned channel,uint32_t hz)
{
    adc->CR=0; /* Exit DEEPPWD before enabling the regulator. */
    adc->CR=boost(hz)|ADC_CR_ADVREGEN;
    adc->CFGR=0; /* 16-bit, right-aligned, one software-triggered conversion. */
    adc->CFGR2=0; /* Collect native samples for min/max and a software average. */
    adc->DIFSEL=0;
    adc->PCSEL=1U<<channel;
    adc->SMPR1=0;
    adc->SMPR2=sample_time(channel);
    adc->SQR1=channel<<ADC_SQR1_SQ1_Pos;
}

static void adc_irq(bool reference)
{
    ADC_TypeDef *adc=converter(reference);
    AdcBurst *burst=&bursts[reference];
    uint32_t isr=adc->ISR;
    if (isr&ADC_ISR_OVR) {
        burst->last_isr=isr;
        adc->IER=0;
        adc->ISR=ADC_ISR_OVR|ADC_ISR_EOC|ADC_ISR_EOS;
        __DMB();
        burst->status=BATTERY_ADC_OVERRUN;
        return;
    }
    if (!(isr&ADC_ISR_EOS)) return;
    uint32_t value=adc->DR;
    adc->ISR=ADC_ISR_EOS;
    battery_add_sample(&burst->samples,value);
    if (burst->samples.count<BATTERY_SAMPLES) {
        adc->CR|=ADC_CR_ADSTART;
    } else {
        burst->last_isr=isr;
        adc->IER=0;
        __DMB();
        burst->status=BATTERY_ADC_OK;
    }
}

static void adc12_irq(void) { adc_irq(false); }
static void adc3_irq(void) { adc_irq(true); }

bool battery_hw_prepare(void)
{
    NVIC_DisableIRQ(ADC_IRQn);
    NVIC_DisableIRQ(ADC3_IRQn);
    RCC->D3CCIPR&=~RCC_D3CCIPR_ADCSEL; /* PLL2P, without changing the PLL. */
    uint32_t input_hz=pll2p_clock();
    if (input_hz!=64000000U) return false;
    uint32_t hz=input_hz/(8U*revision_divisor());
    RCC->AHB1ENR|=RCC_AHB1ENR_ADC12EN;
    RCC->AHB4ENR|=RCC_AHB4ENR_ADC3EN|RCC_AHB4ENR_GPIOAEN;
    (void)RCC->AHB1ENR;
    (void)RCC->AHB4ENR;
    RCC->AHB1RSTR|=RCC_AHB1RSTR_ADC12RST;
    RCC->AHB4RSTR|=RCC_AHB4RSTR_ADC3RST;
    __DSB();
    RCC->AHB1RSTR&=~RCC_AHB1RSTR_ADC12RST;
    RCC->AHB4RSTR&=~RCC_AHB4RSTR_ADC3RST;
    __DSB();
    GPIOA->MODER|=3U;
    GPIOA->PUPDR&=~3U;
    ADC12_COMMON->CCR=ADC_DIV8<<ADC_CCR_PRESC_Pos;
    ADC3_COMMON->CCR=(ADC_DIV8<<ADC_CCR_PRESC_Pos)|ADC_CCR_VREFEN;
    configure(ADC1,PA0_CHANNEL,hz);
    configure(ADC3,VREF_CHANNEL,hz);

    uint32_t *vectors=(uint32_t *)SCB->VTOR;
    vectors[16U+ADC_IRQn]=(uintptr_t)adc12_irq;
    vectors[16U+ADC3_IRQn]=(uintptr_t)adc3_irq;
    SCB_CleanDCache_by_Addr(&vectors[16U+ADC_IRQn],sizeof *vectors);
    SCB_CleanDCache_by_Addr(&vectors[16U+ADC3_IRQn],sizeof *vectors);
    __DSB();
    __ISB();
    NVIC_ClearPendingIRQ(ADC_IRQn);
    NVIC_ClearPendingIRQ(ADC3_IRQn);
    NVIC_SetPriority(ADC_IRQn,ADC_IRQ_PRIORITY);
    NVIC_SetPriority(ADC3_IRQn,ADC_IRQ_PRIORITY);
    NVIC_EnableIRQ(ADC_IRQn);
    NVIC_EnableIRQ(ADC3_IRQn);
    return true;
}

bool battery_hw_regulator_ready(void)
{
    /* The state machine waits at least 1 ms, above the 10-us LDO startup delay. */
    return (ADC1->CR&ADC3->CR&ADC_CR_ADVREGEN)!=0;
}

void battery_hw_calibrate(bool reference)
{
    ADC_TypeDef *adc=converter(reference);
    adc->CR=(adc->CR&~ADC_CR_ADCALDIF)|ADC_CR_ADCALLIN|ADC_CR_ADCAL;
}

bool battery_hw_calibrated(bool reference)
{
    return (converter(reference)->CR&ADC_CR_ADCAL)==0;
}

void battery_hw_enable(void)
{
    ADC1->ISR=ADC_ISR_ADRDY;
    ADC3->ISR=ADC_ISR_ADRDY;
    ADC1->CR|=ADC_CR_ADEN;
    ADC3->CR|=ADC_CR_ADEN;
}

bool battery_hw_ready(void)
{
    return (ADC1->ISR&ADC3->ISR&ADC_ISR_ADRDY)!=0;
}

unsigned battery_hw_start(bool reference)
{
    ADC_TypeDef *adc=converter(reference);
    unsigned channel=reference?VREF_CHANNEL:PA0_CHANNEL;
    uint32_t ccr=ADC_DIV8<<ADC_CCR_PRESC_Pos;
    uint32_t hz=battery_hw_clock();
    if (!hz) return BATTERY_ADC_CLOCK;
    if (ADC12_COMMON->CCR!=ccr || ADC3_COMMON->CCR!=(ccr|ADC_CCR_VREFEN) ||
        (GPIOA->MODER&3U)!=3U || (GPIOA->PUPDR&3U)!=0 ||
        adc->PCSEL!=(1U<<channel) || adc->SQR1!=(channel<<ADC_SQR1_SQ1_Pos) ||
        adc->SMPR1!=0 || adc->SMPR2!=sample_time(channel) || adc->DIFSEL!=0 ||
        adc->CFGR!=0 || adc->CFGR2!=0 ||
        (adc->CR&(ADC_CR_ADEN|ADC_CR_ADVREGEN|ADC_CR_BOOST|ADC_CR_ADSTART|ADC_CR_ADCAL))!=
            (ADC_CR_ADEN|ADC_CR_ADVREGEN|boost(hz)))
        return BATTERY_ADC_CONFIG;

    AdcBurst *burst=&bursts[reference];
    burst->samples=(BatterySamples){0};
    burst->last_isr=0;
    burst->status=BATTERY_ADC_WAIT;
    adc->ISR=ADC_ISR_EOC|ADC_ISR_EOS|ADC_ISR_OVR;
    __DMB();
    adc->IER=ADC_IER_EOSIE|ADC_IER_OVRIE;
    adc->CR|=ADC_CR_ADSTART;
    return BATTERY_ADC_OK;
}

void battery_hw_abort(bool reference,BatterySamples *samples)
{
    NVIC_DisableIRQ(reference?ADC3_IRQn:ADC_IRQn);
    ADC_TypeDef *adc=converter(reference);
    adc->IER=0;
    bursts[reference].last_isr=adc->ISR;
    *samples=bursts[reference].samples;
}

unsigned battery_hw_result(bool reference,BatterySamples *samples)
{
    AdcBurst *burst=&bursts[reference];
    unsigned status=burst->status;
    if (status!=BATTERY_ADC_WAIT) {
        __DMB();
        *samples=burst->samples;
    }
    return status;
}

uint32_t battery_hw_factory(void) { return *(const uint16_t *)UINT32_C(0x1ff1e860); }

static void snapshot_adc(volatile BatteryAdcRegisters *out,ADC_TypeDef *adc,bool reference)
{
    *out=(BatteryAdcRegisters){adc->PCSEL,adc->SQR1,adc->SMPR1,adc->SMPR2,adc->DIFSEL,
        adc->CFGR,adc->CFGR2,adc->CR,adc->ISR,bursts[reference].last_isr,adc->CALFACT,adc->CALFACT2};
}

void battery_hw_snapshot(volatile BatteryRegisters *out)
{
    out->device=DBGMCU->IDCODE;
    out->rcc_cr=RCC->CR;
    out->pllckselr=RCC->PLLCKSELR;
    out->pllcfgr=RCC->PLLCFGR;
    out->pll2divr=RCC->PLL2DIVR;
    out->pll2fracr=RCC->PLL2FRACR;
    out->d3ccipr=RCC->D3CCIPR;
    out->ahb1enr=RCC->AHB1ENR;
    out->ahb4enr=RCC->AHB4ENR;
    if (out->ahb4enr&RCC_AHB4ENR_GPIOAEN) {
        out->gpioa_moder=GPIOA->MODER;
        out->gpioa_pupdr=GPIOA->PUPDR;
        out->gpioa_afr0=GPIOA->AFR[0];
    }
    if (RCC->APB4ENR&RCC_APB4ENR_SYSCFGEN) out->syscfg_pmcr=SYSCFG->PMCR;
    if (out->ahb1enr&RCC_AHB1ENR_ADC12EN) {
        out->adc12_ccr=ADC12_COMMON->CCR;
        snapshot_adc(&out->adc1,ADC1,false);
    }
    if (out->ahb4enr&RCC_AHB4ENR_ADC3EN) {
        out->adc3_ccr=ADC3_COMMON->CCR;
        snapshot_adc(&out->adc3,ADC3,true);
    }
}
