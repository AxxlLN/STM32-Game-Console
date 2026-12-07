#ifndef SDCARD_H
#define SDCARD_H
#include "diagnostic_logic.h"

#define SD_ROWS 6U
typedef struct {
    TestState state, write_state;
    uint32_t error, detail, write_error, write_detail;
    uint32_t capacity_mib, sectors, read_kib_s;
    uint16_t rca;
    unsigned manufacturer;
    unsigned card_type;
    unsigned page, entries;
    bool mounted, more, writing, stranded_file;
    char names[SD_ROWS][16];
    char temp_name[13];
    char product[6];
} SDResult;

extern SDResult sd_result;
void sd_init(void);
void sd_start(void);
void sd_update(void);
void sd_page(unsigned page);
bool sd_begin_write(void);
bool sd_busy(void);
bool sd_ready_to_probe(void);
void sd_leave(void);
#endif
