#ifdef CONSOLE_RTOS
#include "system_core.h"
#endif
#include "internal.h"
#include "sdmmc.h"
#include "transfer.h"
#include "stm32h7xx_hal.h"
#include "diskio.h"
#include <string.h>

#define SD_ERRORS (SDMMC_STA_DCRCFAIL | SDMMC_STA_DTIMEOUT | SDMMC_STA_TXUNDERR | \
                   SDMMC_STA_RXOVERR | SDMMC_STA_IDMATE | SDMMC_STA_DABORT)
#define TRANSFER_MS 250U
#define CPU_HZ 480000000U
#define GUARD 0x57aa619bU

StorageCard storage_card;
SdMetrics storage_sd;
static SD_HandleTypeDef card;
static bool ready, scan, recovery_pending;
static uint32_t scan_started;
static StorageResult last;
static volatile uint32_t irq_status;
static uint32_t last_block_end, block_sector, block_count;
static uint32_t ms, residue, time_mark;
static struct {
    _Alignas(32) uint32_t before[8];
    uint8_t buffer[STORAGE_BATCH];
    uint32_t after[8];
} bounce;

uint32_t SystemCoreClock = CPU_HZ;

/* Called from foreground Cube SD/LL procedures only. Uses the same DWT
   capture through wrap even while SysTick is sampling the buttons. */
uint32_t HAL_GetTick(void)
{
#ifdef CONSOLE_RTOS
    if (system_is_running()) return system_ms();
#endif
    uint32_t now = DWT->CYCCNT;
    uint32_t span = now - time_mark;
    time_mark = now;
    residue += span % (CPU_HZ / 1000U);
    ms += span / (CPU_HZ / 1000U) + residue / (CPU_HZ / 1000U);
    residue %= CPU_HZ / 1000U;
    return ms;
}

void HAL_Delay(uint32_t delay)
{
#ifdef CONSOLE_RTOS
    if (system_is_running()) { system_delay_ms(delay); return; }
#endif
    uint32_t begin = HAL_GetTick();
    while (HAL_GetTick() - begin <= delay) storage_idle();
}

uint32_t HAL_RCCEx_GetPeriphCLKFreq(uint64_t peripheral)
{
    if (peripheral != RCC_PERIPHCLK_SDMMC || (RCC->D1CCIPR & RCC_D1CCIPR_SDMMCSEL) ||
        (RCC->CR & RCC_CR_PLL1RDY) == 0 || (RCC->PLLCFGR & RCC_PLLCFGR_DIVQ1EN) == 0 ||
        (RCC->PLLCFGR & RCC_PLLCFGR_PLL1FRACEN) ||
        (RCC->PLLCKSELR & RCC_PLLCKSELR_PLLSRC) != RCC_PLLCKSELR_PLLSRC_HSE) return 0;
    uint32_t m = (RCC->PLLCKSELR & RCC_PLLCKSELR_DIVM1) >> RCC_PLLCKSELR_DIVM1_Pos;
    uint32_t n = (RCC->PLL1DIVR & RCC_PLL1DIVR_N1) + 1;
    uint32_t q = ((RCC->PLL1DIVR & RCC_PLL1DIVR_Q1) >> RCC_PLL1DIVR_Q1_Pos) + 1;
    return m ? 25000000U / m * n / q : 0;
}

bool storage_sd_guards(void)
{
    for (unsigned i = 0; i < 8; ++i)
        if (bounce.before[i] != GUARD || bounce.after[i] != ~GUARD) return false;
    return true;
}

void storage_media_scan(bool active)
{
    scan = active;
    if (active) scan_started = HAL_GetTick();
}
bool storage_media_ready(void) { return ready; }
StorageResult storage_media_error(void) { return last; }

static void port_init(void)
{
    RCC->AHB4ENR |= RCC_AHB4ENR_GPIOCEN | RCC_AHB4ENR_GPIODEN;
    (void)RCC->AHB4ENR;
    for (unsigned i = 8; i <= 12; ++i) {
        uint32_t shift = i * 2;
        MODIFY_REG(GPIOC->AFR[1], 15U << ((i - 8) * 4), 12U << ((i - 8) * 4));
        MODIFY_REG(GPIOC->PUPDR, 3U << shift, (i == 12 ? 0U : 1U) << shift);
        GPIOC->OTYPER &= ~(1U << i);
        GPIOC->OSPEEDR |= 3U << shift;
        MODIFY_REG(GPIOC->MODER, 3U << shift, 2U << shift);
    }
    MODIFY_REG(GPIOD->AFR[0], 15U << 8, 12U << 8);
    MODIFY_REG(GPIOD->PUPDR, 3U << 4, 1U << 4);
    GPIOD->OTYPER &= ~(1U << 2);
    GPIOD->OSPEEDR |= 3U << 4;
    MODIFY_REG(GPIOD->MODER, 3U << 4, 2U << 4);
}

static void snapshot(StorageResult error, uint32_t flags)
{
    if (!storage_sd.first_error[0]) {
        uint32_t *p = storage_sd.first_error;
        p[0] = error; p[1] = flags; p[2] = card.ErrorCode; p[3] = SDMMC1->CLKCR;
        p[4] = SDMMC1->DCTRL; p[5] = SDMMC1->DCOUNT; p[6] = SDMMC1->IDMACTRL;
        p[7] = SDMMC1->IDMABASE0; p[8] = SDMMC1->RESP1; p[9] = block_sector;
        p[10] = block_count; p[11] = DWT->CYCCNT;
    }
}

void storage_media_stop(void)
{
    ready = false;
    storage_card.card_state = 0;
    if (!(RCC->AHB3ENR & RCC_AHB3ENR_SDMMC1EN)) return;
    NVIC_DisableIRQ(SDMMC1_IRQn);
    SDMMC1->MASK = 0;
    SDMMC1->IDMACTRL = 0;
    __DSB();
    __HAL_RCC_SDMMC1_FORCE_RESET();
    (void)RCC->AHB3RSTR;
    __HAL_RCC_SDMMC1_RELEASE_RESET();
    NVIC_ClearPendingIRQ(SDMMC1_IRQn);
    __DSB();
}

static StorageResult fail(StorageResult code, uint32_t flags)
{
    last = code;
    recovery_pending = true;
    ++storage_sd.failures;
    snapshot(code, flags);
    if (code == ST_TIMEOUT) ++storage_sd.timeouts;
    if (code == ST_CRC) ++storage_sd.crc_errors;
    if (code == ST_IDMA) ++storage_sd.idma_errors;
    storage_media_stop();
    return code;
}

void storage_sd_irq(void)
{
    const uint32_t event = SDMMC1->STA & SDMMC1->MASK;
    if (event) {
        /* Defer Cube's CMD12, including its bounded polling, to foreground. */
        SDMMC1->MASK = 0;
        irq_status = event;
        __DSB();
#ifdef CONSOLE_RTOS
    system_sd_irq();
#endif
    }
}

StorageResult storage_media_start(void)
{
    ++storage_sd.mount_attempts;
    if (recovery_pending) ++storage_sd.recovery_count;
    recovery_pending = false;
    port_init();
    __HAL_RCC_SDMMC1_CLK_ENABLE();
    storage_media_stop();
    RCC->D1CCIPR &= ~RCC_D1CCIPR_SDMMCSEL;
    (void)RCC->D1CCIPR;
    storage_card = (StorageCard){0};
    for (unsigned i = 0; i < 8; ++i) { bounce.before[i] = GUARD; bounce.after[i] = ~GUARD; }
    block_sector = block_count = 0;
    storage_card.kernel_hz = HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_SDMMC);
    uint32_t hz = storage_card.kernel_hz;
    if (!hz || (((hz + 49999999U) / 50000000U) > 1023U)) {
        ++storage_sd.mount_failures;
        return fail(ST_CARD, SDMMC1->STA);
    }
    storage_card.init_hz = hz / (2U * (hz / 800000U + 1U));
    card = (SD_HandleTypeDef){.Instance = SDMMC1, .Init = {
        .ClockEdge = SDMMC_CLOCK_EDGE_RISING, .BusWide = SDMMC_BUS_WIDE_4B,
        .ClockDiv = (hz + 49999999U) / 50000000U }};
    if (HAL_SD_Init(&card) != HAL_OK) {
        ++storage_sd.mount_failures;
        if (!card.SdCard.RelCardAdd && (card.ErrorCode & HAL_SD_ERROR_CMD_RSP_TIMEOUT))
            return fail(ST_NO_RESPONSE, SDMMC1->STA);
        return fail(ST_CARD, SDMMC1->STA);
    }
    uint32_t divider = SDMMC1->CLKCR & SDMMC_CLKCR_CLKDIV;
    storage_card.sd_hz = divider ? hz / (2U * divider) : hz;
    storage_card.bus_width = (SDMMC1->CLKCR & SDMMC_CLKCR_WIDBUS) == SDMMC_BUS_WIDE_4B ? 4 : 1;
    storage_card.sectors = card.SdCard.LogBlockNbr;
    storage_card.sector_size = card.SdCard.LogBlockSize;
    if (storage_card.bus_width != 4 || storage_card.sd_hz > 25000000U ||
        !storage_card.sectors || storage_card.sector_size != STORAGE_BLOCK) {
        ++storage_sd.mount_failures;
        return fail(ST_CARD, SDMMC1->STA);
    }
    storage_card.type = card.SdCard.CardType == CARD_SDSC ? 1 :
        storage_card.sectors > 67108864U ? 3 : 2;
    memcpy(storage_card.cid, card.CID, sizeof card.CID);
    memcpy(storage_card.csd, card.CSD, sizeof card.CSD);
    storage_card.manufacturer = card.CID[0] >> 24;
    for (unsigned i = 0; i < 5; ++i)
        storage_card.product[i] = (char)(card.CID[(i + 3U) / 4U] >> (24U - 8U * ((i + 3U) % 4U)));
    storage_card.card_state = HAL_SD_CARD_TRANSFER;
    last_block_end = DWT->CYCCNT;
    irq_status = 0;
    NVIC_ClearPendingIRQ(SDMMC1_IRQn);
    NVIC_SetPriority(SDMMC1_IRQn, 8);
    NVIC_EnableIRQ(SDMMC1_IRQn);
    last = ST_OK;
    ready = true;
    return ST_OK;
}

static StorageResult bus_error(uint32_t flags)
{
    if (flags & SDMMC_STA_IDMATE) return ST_IDMA;
    if ((flags & SDMMC_STA_DTIMEOUT) || (card.ErrorCode & (HAL_SD_ERROR_CMD_RSP_TIMEOUT |
         HAL_SD_ERROR_DATA_TIMEOUT | HAL_SD_ERROR_TIMEOUT))) return ST_TIMEOUT;
    if ((flags & SDMMC_STA_DCRCFAIL) || (card.ErrorCode &
         (HAL_SD_ERROR_CMD_CRC_FAIL | HAL_SD_ERROR_DATA_CRC_FAIL))) return ST_CRC;
    return ST_IO;
}

static bool wait_card(bool write)
{
    uint32_t start = HAL_GetTick();
    do {
        storage_card.card_state = HAL_SD_GetCardState(&card);
        if (storage_card.card_state == HAL_SD_CARD_TRANSFER) return true;
        if (card.ErrorCode) break;
        if (!write) break;
        storage_idle();
#ifdef CONSOLE_RTOS
        if (system_is_running()) system_delay_ms(0);
#endif
    } while (HAL_GetTick() - start < TRANSFER_MS);
    return false;
}

static bool transfer(void *buffer, DWORD sector, UINT count, bool write)
{
    uint32_t entry = DWT->CYCCNT;
    uint32_t size = count * STORAGE_BLOCK;
    block_sector = sector;
    block_count = count;
    if (!storage_dma_span((uintptr_t)bounce.buffer, size) || !storage_sd_guards()) {
        fail(ST_INTEGRITY, SDMMC1->STA);
        return false;
    }
    while (DWT->CYCCNT - last_block_end < CPU_HZ / 100000U) storage_idle();
    if (write) memcpy(bounce.buffer, buffer, size);
    uint32_t start = DWT->CYCCNT;
    if (write) SCB_CleanDCache_by_Addr(bounce.buffer, (int32_t)size);
    else SCB_CleanInvalidateDCache_by_Addr(bounce.buffer, (int32_t)size);
    __DSB();
    storage_sd.cache_cycles += DWT->CYCCNT - start;
    SDMMC1->ICR = SDMMC_STATIC_FLAGS;
    irq_status = 0;
    HAL_StatusTypeDef launched = write ? HAL_SD_WriteBlocks_DMA(&card, bounce.buffer, sector, count) :
        HAL_SD_ReadBlocks_DMA(&card, bounce.buffer, sector, count);
    if (launched != HAL_OK) {
        fail(bus_error(SDMMC1->STA), SDMMC1->STA);
        return false;
    }
    /* HAL enables the base data IRQs. Add IDMA/bus-abort and preserve a
       completion that preempted the launch before this point. */
    NVIC_DisableIRQ(SDMMC1_IRQn);
    if (!irq_status) SDMMC1->MASK |= SDMMC_STA_IDMATE | SDMMC_STA_DABORT;
    NVIC_EnableIRQ(SDMMC1_IRQn);
    uint32_t waiting = DWT->CYCCNT;
    storage_sd.cpu_cycles += waiting - entry;
    while (!irq_status && !storage_elapsed(DWT->CYCCNT, waiting, CPU_HZ / 1000U * TRANSFER_MS)) {
        storage_idle();
#ifdef CONSOLE_RTOS
        system_storage_wait();
#endif
    }
    start = DWT->CYCCNT;
    storage_sd.wait_cycles += start - waiting;
    uint32_t flags = SDMMC1->STA | irq_status;
    if ((flags & SD_ERRORS) || !irq_status || !(flags & SDMMC_STA_DATAEND)) {
        fail(flags & SD_ERRORS ? bus_error(flags) : ST_TIMEOUT, flags);
        return false;
    }
    HAL_SD_IRQHandler(&card);
    __DSB();
    last_block_end = DWT->CYCCNT;
    if (card.ErrorCode || SDMMC1->IDMACTRL || (SDMMC1->STA & SD_ERRORS)) {
        fail(bus_error(SDMMC1->STA), SDMMC1->STA);
        return false;
    }
    if (write && !wait_card(true)) {
        fail(card.ErrorCode ? bus_error(SDMMC1->STA) : ST_TIMEOUT, SDMMC1->STA);
        return false;
    }
    if (!write) {
        uint32_t cache = DWT->CYCCNT;
        SCB_InvalidateDCache_by_Addr(bounce.buffer, (int32_t)size);
        __DSB();
        storage_sd.cache_cycles += DWT->CYCCNT - cache;
        memcpy(buffer, bounce.buffer, size);
    }
    storage_sd.cpu_cycles += DWT->CYCCNT - start;
    if (!storage_sd_guards()) { fail(ST_INTEGRITY, SDMMC1->STA); return false; }
    last = ST_OK;
    if (write) { ++storage_sd.writes; storage_sd.written_bytes += size; }
    else {
        ++storage_sd.reads; storage_sd.read_bytes += size;
        if (count==1) ++storage_sd.single_reads; else ++storage_sd.multi_reads;
    }
    return true;
}

DSTATUS disk_initialize(BYTE drive) { return !drive && ready ? 0 : STA_NOINIT; }
DSTATUS disk_status(BYTE drive) { return disk_initialize(drive); }

static DRESULT blocks(BYTE drive, void *data, DWORD sector, UINT count, bool write)
{
    if (disk_status(drive)) return RES_NOTRDY;
    if (!data || !storage_sector_span(sector, count, storage_card.sectors))
        return RES_PARERR;
    uint8_t *p = data;
    while (count) {
        if (!write && scan && storage_elapsed(HAL_GetTick(), scan_started, 15000U)) {
            ++storage_sd.scan_timeouts;
            last = ST_TIMEOUT;
            return RES_ERROR;
        }
        UINT batch = storage_batch(count);
        if (!transfer(p, sector, batch, write)) return RES_ERROR;
        storage_idle();
        sector += batch;
        count -= batch;
        p += batch * STORAGE_BLOCK;
    }
    return RES_OK;
}

DRESULT disk_read(BYTE drive, BYTE *buffer, DWORD sector, UINT count)
{ return blocks(drive, buffer, sector, count, false); }

DRESULT disk_write(BYTE drive, const BYTE *buffer, DWORD sector, UINT count)
{ return blocks(drive, (void *)buffer, sector, count, true); }

DRESULT disk_ioctl(BYTE drive, BYTE command, void *buffer)
{
    if (disk_status(drive)) return RES_NOTRDY;
    if (command == CTRL_SYNC)
        return wait_card(true) ? RES_OK : (fail(card.ErrorCode ? bus_error(SDMMC1->STA) : ST_TIMEOUT, SDMMC1->STA), RES_ERROR);
    if (!buffer) return RES_PARERR;
    switch (command) {
    case GET_SECTOR_COUNT: *(DWORD *)buffer = storage_card.sectors; return RES_OK;
    case GET_SECTOR_SIZE: *(WORD *)buffer = STORAGE_BLOCK; return RES_OK;
    case GET_BLOCK_SIZE: *(DWORD *)buffer = 1; return RES_OK;
    default: return RES_PARERR;
    }
}
