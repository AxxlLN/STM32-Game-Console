#include "preferences.h"
#include "../firmware/platform.h"
#include "stm32h750xx.h"

enum { CLOCK_COOKIE=0x584d4231, LSE=RCC_BDCR_RTCSEL_0,
       ASYNC_PRESCALER=127U<<RTC_PRER_PREDIV_A_Pos, SYNC_PRESCALER=255U };
static bool initiated, shadow_requested, needs_write_sync;
static XmbClockStatus status;

XmbClockStatus xmb_clock_status(void) { return status; }

static bool wait_flag(volatile uint32_t *reg,uint32_t bit)
{
    uint32_t start=DWT->CYCCNT;
    for (unsigned attempts=0;attempts<100000;++attempts) {
        if (*reg&bit) return true;
        if (DWT->CYCCNT-start>=CONSOLE_CPU_HZ/500U) break;
    }
    return false;
}

static bool backup_unlock(void)
{
    PWR->CR1|=PWR_CR1_DBP;
    return wait_flag(&PWR->CR1,PWR_CR1_DBP);
}

static void rtc_unlock(void)
{
    RTC->WPR=0xca;
    RTC->WPR=0x53;
}

static void rtc_lock(void)
{
    RTC->WPR=0xff;
    PWR->CR1&=~PWR_CR1_DBP;
}

static bool clock_ready(void)
{
    if (!initiated) {
        if (!backup_unlock()) { status=XMB_CLOCK_WRITE_FAILED; return false; }
        RCC->APB4ENR|=RCC_APB4ENR_RTCAPBEN;
        (void)RCC->APB4ENR;
        unsigned source=RCC->BDCR&RCC_BDCR_RTCSEL;
        if (source==0 || source==LSE) RCC->BDCR|=RCC_BDCR_LSEON;
        PWR->CR1&=~PWR_CR1_DBP;
        initiated=true;
    }
    unsigned source=RCC->BDCR&RCC_BDCR_RTCSEL;
    if (source && source!=LSE) { status=XMB_CLOCK_OTHER_SOURCE; return false; }
    if (!(RCC->BDCR&RCC_BDCR_LSERDY)) { status=XMB_CLOCK_WAIT_LSE; return false; }
    if ((RCC->BDCR&(RCC_BDCR_RTCSEL|RCC_BDCR_RTCEN))!=(LSE|RCC_BDCR_RTCEN)) {
        if (!backup_unlock()) { status=XMB_CLOCK_WRITE_FAILED; return false; }
        RCC->BDCR|=LSE|RCC_BDCR_RTCEN;
        (void)RCC->BDCR;
        PWR->CR1&=~PWR_CR1_DBP;
    }
    return true;
}

static bool calendar(XmbDate *date)
{
    if ((RTC->PRER&(RTC_PRER_PREDIV_A|RTC_PRER_PREDIV_S))!=(ASYNC_PRESCALER|SYNC_PRESCALER))
        return false;
    bool bypass=(RTC->CR&RTC_CR_BYPSHAD)!=0;
    if (!bypass && !(RTC->ISR&RTC_ISR_RSF)) return false;
    /* ES0392 allows checking SSR after unlocking the calendar with DR.
       If a previously configured RTC bypasses shadows, compare two pairs. */
    for (unsigned i=0;i<4;++i) {
        uint32_t before=RTC->SSR, time=RTC->TR, day=RTC->DR;
        if (bypass) {
            uint32_t time_after=RTC->TR, day_after=RTC->DR;
            if (time_after!=time || day_after!=day) continue;
        } else {
            uint32_t after=RTC->SSR;
            (void)RTC->DR; /* Release the lock taken by the verification read. */
            if (after!=before) continue;
        }
        return xmb_rtc_decode(date,time,day,(RTC->CR&RTC_CR_FMT)!=0);
    }
    return false;
}

bool xmb_clock_read(XmbDate *date)
{
    if (!clock_ready()) return false;
    if (RTC->BKP0R!=CLOCK_COOKIE) { status=XMB_CLOCK_UNSET; return false; }
    if (!shadow_requested && !(RTC->CR&RTC_CR_BYPSHAD)) {
        if (!backup_unlock()) { status=XMB_CLOCK_WRITE_FAILED; return false; }
        rtc_unlock();
        RTC->ISR&=~RTC_ISR_RSF;
        rtc_lock();
        shadow_requested=true;
    }
    if (!(RTC->CR&RTC_CR_BYPSHAD) && !(RTC->ISR&RTC_ISR_RSF)) {
        status=XMB_CLOCK_SYNC;
        return false;
    }
    bool valid=calendar(date);
    status=valid?XMB_CLOCK_VALID:XMB_CLOCK_INVALID;
    return valid;
}

static unsigned bcd(unsigned n) { return (n/10U)<<4 | n%10U; }

bool xmb_clock_write(XmbDate date)
{
    if (!xmb_date_valid(date) || !clock_ready()) return false;
    if (!backup_unlock()) { status=XMB_CLOCK_WRITE_FAILED; return false; }
    rtc_unlock();
    if (needs_write_sync && !wait_flag(&RTC->ISR,RTC_ISR_RSF)) {
        rtc_lock();
        status=XMB_CLOCK_WRITE_FAILED;
        return false;
    }
    RTC->ISR|=RTC_ISR_INIT;
    bool entered=wait_flag(&RTC->ISR,RTC_ISR_INITF);
    if (entered) {
        RTC->BKP0R=0;
        RTC->CR&=~(RTC_CR_FMT|RTC_CR_BYPSHAD);
        /* RM0433 §46.6.5 requires separate prescaler writes. */
        RTC->PRER=(RTC->PRER&RTC_PRER_PREDIV_A)|SYNC_PRESCALER;
        RTC->PRER=ASYNC_PRESCALER|SYNC_PRESCALER;
        RTC->TR=bcd(date.hour)<<16|bcd(date.minute)<<8;
        unsigned elapsed=0;
        for (unsigned y=0;y<date.year;++y) elapsed+=365U+(y%4U==0);
        for (unsigned m=1;m<date.month;++m)
            elapsed+=m==2?28U+(date.year%4U==0):
                     (m==4||m==6||m==9||m==11?30U:31U);
        unsigned weekday=(elapsed+date.day+4U)%7U+1U;
        RTC->DR=bcd(date.year)<<16|weekday<<13|bcd(date.month)<<8|bcd(date.day);
    }
    RTC->ISR&=~RTC_ISR_INIT;
    RTC->CR&=~RTC_CR_BYPSHAD;
    RTC->ISR&=~RTC_ISR_RSF;
    /* ES0392 2.18.3 also applies to Rev V. Do not re-enter INIT before RSF. */
    bool synchronized=wait_flag(&RTC->ISR,RTC_ISR_RSF);
    needs_write_sync=!synchronized;
    if (synchronized) shadow_requested=true;
    XmbDate actual;
    bool saved=entered && synchronized && calendar(&actual) &&
               actual.year==date.year && actual.month==date.month && actual.day==date.day &&
               actual.hour==date.hour && actual.minute==date.minute;
    if (saved) RTC->BKP0R=CLOCK_COOKIE;
    saved=saved && RTC->BKP0R==CLOCK_COOKIE;
    rtc_lock();
    status=saved?XMB_CLOCK_VALID:XMB_CLOCK_WRITE_FAILED;
    return saved;
}
