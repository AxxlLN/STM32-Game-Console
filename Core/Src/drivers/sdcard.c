#include "drivers/sdcard.h"
#include "board.h"
#include "ff.h"
#include "diskio.h"
#include <stdio.h>
#include <string.h>

#define SECTOR_SIZE 512U
#define BENCH_SECTORS 2048U
#define BATCH_SECTORS 8U
#define IO_TIMEOUT 200U

static SD_HandleTypeDef card = { .Instance = SDMMC1 };
static FATFS fs;
static FIL file;
static DIR directory;
static uint32_t benchmark_sector, benchmark_start, entry_index, write_seed, sequence;
static unsigned name_attempts;
static bool hw_ready, media_ready, file_open, file_owned, io_failed;
static uint8_t data[BATCH_SECTORS * SECTOR_SIZE];
static enum {
    IDLE, PROBE, MOUNT, OPEN_ROOT, READ_ROOT, BENCHMARK,
    CREATE, WRITE_DATA, CLOSE_WRITE, OPEN_VERIFY, VERIFY_DATA, CLOSE_VERIFY, REMOVE_TEMP
} stage;

SDResult sd_result;

#if SD_CARD_DETECT_PD4
static bool card_inserted(void)
{
    return HAL_GPIO_ReadPin(GPIOD, GPIO_PIN_4) == GPIO_PIN_RESET;
}
#endif

void sd_init(void)
{
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_SDMMC1_CLK_ENABLE();
    GPIO_InitTypeDef gpio = {
        .Pin = GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_11,
        .Mode = GPIO_MODE_AF_PP, .Pull = GPIO_PULLUP, .Speed = GPIO_SPEED_FREQ_VERY_HIGH,
        .Alternate = GPIO_AF12_SDMMC1,
    };
    HAL_GPIO_Init(GPIOC, &gpio);
    gpio.Pin = GPIO_PIN_2;
    HAL_GPIO_Init(GPIOD, &gpio);
    gpio.Pin = GPIO_PIN_12;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOC, &gpio);
#if SD_CARD_DETECT_PD4
    gpio = (GPIO_InitTypeDef) { .Pin = GPIO_PIN_4, .Mode = GPIO_MODE_INPUT, .Pull = GPIO_PULLUP };
    HAL_GPIO_Init(GPIOD, &gpio);
#endif
    hw_ready = HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_SDMMC) != 0U;
}

static void unmount(void)
{
    f_mount(NULL, "", 0);
    sd_result.mounted = false;
    media_ready = false;
}

static bool wait_transfer(void)
{
    uint32_t start = HAL_GetTick();
    do {
        if (HAL_SD_GetCardState(&card) == HAL_SD_CARD_TRANSFER &&
            HAL_SD_GetError(&card) == HAL_SD_ERROR_NONE) return true;
        if (HAL_SD_GetError(&card) != HAL_SD_ERROR_NONE) break;
    } while (HAL_GetTick() - start < IO_TIMEOUT);
    io_failed = true;
    return false;
}

DSTATUS disk_initialize(BYTE drive)
{
    return drive || !media_ready || io_failed ? STA_NOINIT : 0;
}

DSTATUS disk_status(BYTE drive)
{
#if SD_CARD_DETECT_PD4
    if (!card_inserted()) return STA_NOINIT | STA_NODISK;
#endif
    return disk_initialize(drive);
}

DRESULT disk_read(BYTE drive, BYTE *buffer, DWORD sector, UINT count)
{
    if (disk_status(drive)) return RES_NOTRDY;
    if (!count || sector >= sd_result.sectors || count > sd_result.sectors - sector) return RES_PARERR;
    while (count) {
        UINT batch = count > BATCH_SECTORS ? BATCH_SECTORS : count;
        if (HAL_SD_ReadBlocks(&card, buffer, sector, batch, IO_TIMEOUT) != HAL_OK || !wait_transfer()) {
            io_failed = true;
            return RES_ERROR;
        }
        sector += batch;
        count -= batch;
        buffer += batch * SECTOR_SIZE;
    }
    return RES_OK;
}

DRESULT disk_write(BYTE drive, const BYTE *buffer, DWORD sector, UINT count)
{
    if (disk_status(drive)) return RES_NOTRDY;
    if (!sd_result.writing || !count || sector >= sd_result.sectors ||
        count > sd_result.sectors - sector) return RES_PARERR;
    while (count) {
        UINT batch = count > BATCH_SECTORS ? BATCH_SECTORS : count;
        if (HAL_SD_WriteBlocks(&card, buffer, sector, batch, IO_TIMEOUT) != HAL_OK || !wait_transfer()) {
            io_failed = true;
            return RES_ERROR;
        }
        sector += batch;
        count -= batch;
        buffer += batch * SECTOR_SIZE;
    }
    return RES_OK;
}

DRESULT disk_ioctl(BYTE drive, BYTE command, void *buffer)
{
    if (disk_status(drive)) return RES_NOTRDY;
    switch (command) {
    case CTRL_SYNC: return wait_transfer() ? RES_OK : RES_ERROR;
    case GET_SECTOR_COUNT: *(DWORD *)buffer = sd_result.sectors; return RES_OK;
    case GET_SECTOR_SIZE: *(WORD *)buffer = SECTOR_SIZE; return RES_OK;
    case GET_BLOCK_SIZE: *(DWORD *)buffer = 1U; return RES_OK;
    default: return RES_PARERR;
    }
}

bool sd_ready_to_probe(void) { return hw_ready; }
bool sd_busy(void) { return stage != IDLE; }

void sd_start(void)
{
    if (stage != IDLE) return;
    unmount();
    sd_result = (SDResult) { .state = RUNNING, .write_state = NOT_TESTED };
    benchmark_sector = 0;
    io_failed = false;
    stage = PROBE;
}

void sd_page(unsigned page)
{
    if (!sd_result.mounted || stage != IDLE || page == sd_result.page) return;
    sd_result.page = page;
    stage = OPEN_ROOT;
}

bool sd_begin_write(void)
{
    if (stage != IDLE || !sd_result.mounted || io_failed || sd_result.stranded_file) return false;
    sd_result.write_state = RUNNING;
    sd_result.writing = true;
    sd_result.write_error = sd_result.write_detail = 0;
    name_attempts = 0;
    file_open = file_owned = false;
    write_seed = HAL_GetTick() ^ HAL_GetUIDw0() ^ HAL_GetUIDw2();
    stage = CREATE;
    return true;
}

void sd_leave(void)
{
    if (sd_result.writing) return;
    if (stage == READ_ROOT && sd_result.mounted) f_closedir(&directory);
    stage = IDLE;
    unmount();
}

static void sd_error(uint32_t code, uint32_t detail, TestState state)
{
    sd_result.error = code;
    sd_result.detail = detail;
    sd_result.state = state;
    stage = IDLE;
    unmount();
}

static void probe(void)
{
#if SD_CARD_DETECT_PD4
    if (!card_inserted()) {
        sd_error(0x601U, 0, NOT_CONNECTED);
        return;
    }
#endif
    if (!hw_ready) {
        sd_error(0x602U, 0, FAIL);
        return;
    }
    __HAL_RCC_SDMMC1_FORCE_RESET();
    __HAL_RCC_SDMMC1_RELEASE_RESET();
    card = (SD_HandleTypeDef) { .Instance = SDMMC1 };
    uint32_t kernel = HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_SDMMC);
    card.Init = (SD_InitTypeDef) {
        .ClockEdge = SDMMC_CLOCK_EDGE_RISING, .BusWide = SDMMC_BUS_WIDE_4B,
        .ClockDiv = (kernel + 39999999U) / 40000000U,
    };
    if (HAL_SD_Init(&card) != HAL_OK) {
        uint32_t error = HAL_SD_GetError(&card);
        TestState state = FAIL;
#if !SD_CARD_DETECT_PD4
        if ((error == HAL_SD_ERROR_CMD_RSP_TIMEOUT) && card.SdCard.RelCardAdd == 0U) state = NOT_CONNECTED;
#endif
        sd_error(state == NOT_CONNECTED ? 0x601U : 0x602U, error, state);
        return;
    }

    HAL_SD_CardInfoTypeDef info;
    HAL_SD_CardCIDTypeDef cid;
    if (HAL_SD_GetCardInfo(&card, &info) != HAL_OK || HAL_SD_GetCardCID(&card, &cid) != HAL_OK ||
        info.LogBlockSize != SECTOR_SIZE || !info.LogBlockNbr) {
        sd_error(0x603U, HAL_SD_GetError(&card), FAIL);
        return;
    }
    sd_result.sectors = info.LogBlockNbr;
    sd_result.capacity_mib = info.LogBlockNbr / (1024U * 1024U / SECTOR_SIZE);
    sd_result.rca = (uint16_t)info.RelCardAdd;
    sd_result.card_type = info.CardType;
    sd_result.manufacturer = cid.ManufacturerID;
    for (unsigned i = 0; i < 4U; ++i) sd_result.product[i] = (char)(cid.ProdName1 >> (24U - 8U * i));
    sd_result.product[4] = (char)cid.ProdName2;
    media_ready = true;
    stage = MOUNT;
}

static uint8_t pattern(unsigned i)
{
    return (uint8_t)((i * 71U) ^ (i >> 3U) ^ (write_seed >> ((i & 3U) * 8U)));
}

static void write_failed(uint32_t code, uint32_t detail)
{
    if (!sd_result.write_error) {
        sd_result.write_error = code;
        sd_result.write_detail = detail;
    }
}

static void write_update(void)
{
    FRESULT status;
    UINT count = 0;
    switch (stage) {
    case CREATE: {
        unsigned id = (write_seed + ++sequence) & 0xFFFFFU;
        snprintf(sd_result.temp_name, sizeof(sd_result.temp_name), "HWT%05X.TMP", id);
        status = f_open(&file, sd_result.temp_name, FA_WRITE | FA_CREATE_NEW);
        if (status == FR_EXIST && ++name_attempts < 32U) break;
        if (status != FR_OK) {
            write_failed(0x610U, status);
            stage = REMOVE_TEMP;
            break;
        }
        file_owned = file_open = true;
        stage = WRITE_DATA;
        break;
    }
    case WRITE_DATA:
        for (unsigned i = 0; i < sizeof(data); ++i) data[i] = pattern(i);
        status = f_write(&file, data, sizeof(data), &count);
        if (status != FR_OK || count != sizeof(data)) write_failed(0x611U, status ? (uint32_t)status : count);
        stage = CLOSE_WRITE;
        break;
    case CLOSE_WRITE:
    case CLOSE_VERIFY:
        if (file_open) {
            status = f_close(&file);
            if (status != FR_OK) write_failed(0x612U, status);
            file_open = false;
        }
        stage = (stage == CLOSE_WRITE && !sd_result.write_error) ? OPEN_VERIFY : REMOVE_TEMP;
        break;
    case OPEN_VERIFY:
        status = f_open(&file, sd_result.temp_name, FA_READ);
        if (status != FR_OK) {
            write_failed(0x613U, status);
            stage = REMOVE_TEMP;
        } else {
            file_open = true;
            stage = VERIFY_DATA;
        }
        break;
    case VERIFY_DATA:
        status = f_read(&file, data, sizeof(data), &count);
        if (status != FR_OK || count != sizeof(data) || f_size(&file) != sizeof(data)) {
            write_failed(0x613U, status ? (uint32_t)status : count);
        } else {
            for (unsigned i = 0; i < count; ++i) {
                if (data[i] != pattern(i)) {
                    write_failed(0x614U, i);
                    break;
                }
            }
        }
        stage = CLOSE_VERIFY;
        break;
    case REMOVE_TEMP:
        if (file_owned) {
            status = io_failed ? FR_NOT_READY : f_unlink(sd_result.temp_name);
            if (status != FR_OK) {
                sd_result.stranded_file = true;
                write_failed(0x615U, status);
            }
        }
        file_owned = false;
        sd_result.writing = false;
        sd_result.write_state = sd_result.write_error ? FAIL : PASS;
        stage = IDLE;
        if (io_failed) sd_error(0x608U, HAL_SD_GetError(&card), FAIL);
        break;
    default:
        break;
    }
}

void sd_update(void)
{
#if SD_CARD_DETECT_PD4
    if (media_ready && !card_inserted()) {
        if (sd_result.writing) {
            sd_result.stranded_file = file_owned;
            write_failed(0x616U, 0);
            sd_result.writing = file_owned = file_open = false;
            sd_result.write_state = FAIL;
        }
        sd_error(0x601U, 0, NOT_CONNECTED);
        return;
    }
#endif
    if (sd_result.writing) {
        write_update();
        return;
    }

    FRESULT status;
    switch (stage) {
    case PROBE:
        probe();
        break;
    case MOUNT:
        status = f_mount(&fs, "", 1);
        if (status != FR_OK || fs.fs_type != FS_FAT32) {
            sd_error(0x604U, status ? (uint32_t)status : (uint32_t)fs.fs_type << 8U, FAIL);
        } else {
            sd_result.mounted = true;
            stage = OPEN_ROOT;
        }
        break;
    case OPEN_ROOT:
        status = f_opendir(&directory, "/");
        if (status != FR_OK) {
            sd_error(0x605U, status, FAIL);
        } else {
            sd_result.entries = 0;
            sd_result.more = false;
            entry_index = 0;
            stage = READ_ROOT;
        }
        break;
    case READ_ROOT: {
        FILINFO item;
        status = f_readdir(&directory, &item);
        if (status != FR_OK) {
            f_closedir(&directory);
            sd_error(0x605U, status, FAIL);
        } else if (!item.fname[0] || sd_result.entries == SD_ROWS) {
            sd_result.more = item.fname[0] != '\0';
            f_closedir(&directory);
            stage = sd_result.state == RUNNING ? BENCHMARK : IDLE;
        } else if (entry_index++ >= sd_result.page * SD_ROWS) {
            snprintf(sd_result.names[sd_result.entries++], sizeof(sd_result.names[0]),
                     "%s%s", item.fname, (item.fattrib & AM_DIR) ? "/" : "");
        }
        break;
    }
    case BENCHMARK: {
        uint32_t limit = sd_result.sectors < BENCH_SECTORS ? sd_result.sectors : BENCH_SECTORS;
        uint32_t count = limit - benchmark_sector;
        if (count > BATCH_SECTORS) count = BATCH_SECTORS;
        if (!benchmark_sector) benchmark_start = HAL_GetTick();
        if (disk_read(0, data, benchmark_sector, count) != RES_OK) {
            sd_error(0x606U, HAL_SD_GetError(&card), FAIL);
            break;
        }
        benchmark_sector += count;
        if (benchmark_sector == limit) {
            uint32_t elapsed_ms = HAL_GetTick() - benchmark_start;
            sd_result.read_kib_s = limit * 500U / (elapsed_ms ? elapsed_ms : 1U);
            sd_result.state = PASS;
            stage = IDLE;
        }
        break;
    }
    default:
        break;
    }
}
