#include "locale.h"
#include <string.h>
#include "../graphics/src/font_ascii.inc"

static const struct {const char *en,*ru;} strings[]={
    {"Theme & Wallpaper","Тема и обои"},{"Interface Theme","Цветовая тема"},
    {"System Wallpaper","Системные обои"},{"Custom Wallpaper","Свои обои"},
    {"Restore Default","Обои по умолчанию"},{"Preview","Предпросмотр"},
    {"A Preview   B Back","A Предпросмотр   B Назад"},{"A Preview  RIGHT Refresh","A Предпросмотр  Вправо Обновить"},{"A Open   B Back","A Открыть   B Назад"},{"A Apply   B Cancel","A Применить   B Отмена"},
    {"Set as Wallpaper","Установить как обои"},{"A Set wallpaper   B Back","A Установить   B Назад"},
    {"Low battery","Низкий заряд"},{"Critical battery","Критический заряд"},
    {"Battery unknown","Заряд неизвестен"},
    {"Clock Position","Положение часов"},{"Right","Справа"},{"Left","Слева"},
    {"UP/DOWN Select   A Change","Выбор: вверх/вниз   A Изменить"},
    {"SD","SD"},{"AXI ","AXI "},{"Stack ","Стек "},{"Drop ","Потери "},{"Miss ","Пропуски "},
    {"Tasks ","Задачи "},{"Up ","Время "},{"Err ","Ошибки "},
    {"Settings","Настройки"},{"Photo","Фото"},{"Music","Музыка"},{"Game","Игры"},{"System","Система"},
    {"Theme Settings","Темы"},{"Language","Язык"},{"Date & Time","Дата и время"},
    {"Display Settings","Экран"},{"Developer Settings","Разработчик"},{"Reset Settings","Сброс настроек"},
    {"Config Files","Файлы настроек"},{"Pictures","Фотографии"},{"Music Files","Музыкальные файлы"},
    {"Memory Card","Карта памяти"},{"Game Catalog","Каталог игр"},{"System Information","О системе"},
    {"File Browser","Файлы"},{"Hardware Diagnostics","Диагностика"},{"Restart","Перезапуск"},
    {"Ocean","Океан"},{"Crimson","Багряный"},{"Forest","Лес"},{"Graphite","Графит"},
    {"Off","Выкл"},{"Compact","Кратко"},{"Full","Подробно"},{"Debug Overlay","Отладка"},
    {"Resolution 320x240 RGB565","Разрешение 320x240 RGB565"},
    {"Brightness control unavailable","Яркость недоступна"},{"24-hour","24 часа"},{"12-hour","12 часов"},
    {"A Apply   B Back","A Применить   B Назад"},{"UP/DOWN Change   A Save","Вверх/вниз   A Сохранить"},
    {"A Save   B Back","A Сохранить   B Назад"},{"A Reset   B Back","A Сбросить   B Назад"},
    {"English","English"},{"Russian","Русский"},{"Current theme","Текущая тема"},
    {"A Open   B Back   SELECT Options","A Открыть   B Назад   SELECT Меню"},
    {"A Open   LEFT Parent   B Back","A Открыть   Влево   B Назад"},
    {"L / R  Previous / Next page","L / R  Страница назад / вперёд"},
    {"A Confirm   B Back","A Да   B Назад"},{"A Play   B Back","A Пуск   B Назад"},
    {"SELECT Free space   B Back","SELECT Место   B Назад"},{"A / START: Play","A / START: Пуск"},
    {"LEFT/RIGHT: Photo   B Back","Влево/вправо: фото   B Назад"},
    {"Reading photo...","Загрузка фото..."},{"Reading directory...","Чтение каталога..."},
    {"Checking SD","Проверка SD"},{"Browse files","Открыть файлы"},{"No SD card","Нет SD карты"},
    {"No games found","Нет игр"},{"Empty directory","Папка пуста"},{"Directory unavailable","Папка недоступна"},
    {"Directory limit reached","Достигнут предел папки"},{"Game catalog limit reached","Достигнут предел игр"},
    {"No description","Нет описания"},{"SD READY","SD ГОТОВА"},{"NO SD","НЕТ SD"},
    {"SD mounted - FAT32","SD готова - FAT32"},{"SD mounted - FAT16","SD готова - FAT16"},
    {"SD unavailable","SD недоступна"},{"Free space unknown - SELECT to scan","SELECT: узнать свободное место"},
    {"Free ","Свободно "},{"CPU ","ЦП "},
    {"FreeRTOS V11.3.2 running","FreeRTOS V11.3.2 запущен"},
    {"Scheduler unavailable","Планировщик недоступен"},
    {"Storage is busy. Try again.","Накопитель занят. Повторите."},
    {"No SD card is available.","Нет карты SD."},{"Unable to mount the SD card.","Не удалось открыть SD."},
    {"Unable to read from the SD card.","Ошибка чтения SD."},{"No games found under /games.","Нет игр в /games."},
    {"Invalid or unsupported game metadata.","Некорректный манифест игры."},
    {"Game requires Game SDK v1.","Для игры нужен Game SDK v1."},
    {"Invalid or incompatible game ELF.","Некорректный или несовместимый ELF."},
    {"Game exceeds available memory.","Недостаточно памяти для игры."},
    {"Game stopped with an error.","Игра завершилась с ошибкой."},
    {"This feature is unavailable.","Функция недоступна."},{"A: Refresh storage   B: Back","A Обновить   B Назад"},
    {"Restart the console?","Перезапустить консоль?"},{"The listing reached its entry limit.","Предел списка."},
    {"Select a game first.","Сначала выберите игру."},{"Unsupported or damaged BMP.","Ошибка формата BMP."},
    {"Audio hardware unavailable.","Аудио недоступно."},{"RTC is unavailable.","Часы недоступны."},
    {"Settings could not be saved.","Настройки не сохранены."},
    {"Saved settings could not be loaded.","Не удалось загрузить настройки."},
    {"Saving settings...","Сохранение настроек..."},{"Loading saved settings","Загрузка настроек"},
    {"Scan the card for free space?","Проверить место на карте?"},
    {"A: Edit date/time  L/R: 12/24 h","A Изменить   L/R Формат времени"},
    {"A Next field   UP/DOWN Change","A Поле   Вверх/вниз Изменить"},
    {"A Toggle   B Back","A Переключить   B Назад"},
    {"A: Playback unavailable   B Back","A Пуск недоступен   B Назад"},
    {"Reset application preferences?","Сбросить настройки XMB?"},
    {"Date/time has not been set","Дата и время не заданы"},
    {"Format ","Формат "},{"Size ","Размер "},{"B Back","B Назад"},
    {"Graphics and scheduler ready","Графика и ядро готовы"},{"Checking the SD card","Проверка карты SD"},
    {"Starting XMB","Запуск XMB"},{"A Open","A Открыть"},
    {"Wave animation off","Анимация волн выкл"},{"Wave animation on","Анимация волн вкл"},
    {"AXI used ","AXI занято "},{"DTCM used ","DTCM занято "},{"FreeRTOS tasks ","Задачи FreeRTOS "},
    {"Input ","Опрос "},{"DMA/IO err ","Ошибки DMA/IO "},{"Drop/overflow ","Потери очереди "},
    {"Uptime ","Время работы "},{"Stack free words ","Резерв стека "},{"Missed input ","Пропуски ввода "}
};

const char *xmb_translate(unsigned lang,const char *s)
{
    if (lang==1)
        for (unsigned i=0;i<sizeof strings/sizeof *strings;++i)
            if (!strcmp(strings[i].en,s)) return strings[i].ru;
    return s;
}

/* Original 5x7 masks in А..Я order. Lowercase maps to the same small capitals. */
static const uint8_t masks[33][7]={
    {14,17,17,31,17,17,17},{31,16,16,30,17,17,30},{30,17,17,30,17,17,30},
    {31,16,16,16,16,16,16},{6,10,10,10,10,31,17},{31,16,16,30,16,16,31},
    {21,21,14,4,14,21,21},{14,17,1,6,1,17,14},{17,17,19,21,25,17,17},
    {10,4,17,19,21,25,17},{17,18,20,24,20,18,17},{7,9,9,9,9,9,17},
    {17,27,21,21,17,17,17},{17,17,17,31,17,17,17},{14,17,17,17,17,17,14},
    {31,17,17,17,17,17,17},{30,17,17,30,16,16,16},{14,17,16,16,16,17,14},
    {31,4,4,4,4,4,4},{17,17,17,15,1,17,14},{4,14,21,21,21,14,4},
    {17,17,10,4,10,17,17},{18,18,18,18,18,31,1},{17,17,17,15,1,1,1},
    {21,21,21,21,21,21,31},{21,21,21,21,21,31,1},{24,8,8,14,9,9,14},
    {17,17,17,29,21,21,29},{16,16,16,30,17,17,30},{14,17,1,7,1,17,14},
    {18,21,21,29,21,21,18},{15,17,17,15,5,9,17},{10,31,16,30,16,16,31}
};

static unsigned glyph(const char **text)
{
    const uint8_t *p=(const uint8_t *)*text;
    unsigned ch=*p++;
    if ((ch==0xd0 || ch==0xd1) && (*p&0xc0)==0x80) {
        ch=((ch&31U)<<6)|(*p++&63U);
        if (ch>=0x430 && ch<=0x44f) ch-=32;
        if (ch==0x401 || ch==0x451) ch=160;
        else if (ch>=0x410 && ch<=0x42f) ch=128U+ch-0x410U;
        else ch='?';
    } else if (ch<32 || ch>=127) {
        if (ch>=0xc2 && ch<=0xf4) while ((*p&0xc0)==0x80) ++p;
        ch='?';
    }
    *text=(const char *)p;
    return ch;
}

size_t xmb_text_width(const char *p)
{
    size_t count=0;
    while (*p) { (void)glyph(&p); ++count; }
    return count;
}

void xmb_draw_text(GfxSurface *s,int x,int y,const char *p,unsigned scale,unsigned limit,uint32_t c)
{
    if (!s || !p || !scale || scale>4) return;
    unsigned ascii=0;
    while (p[ascii] && (uint8_t)p[ascii]>=32 && (uint8_t)p[ascii]<127) ++ascii;
    if (!p[ascii] && limit<48) {
        char text[48];
        unsigned n=ascii<limit?ascii:limit;
        memcpy(text,p,n);
        if (ascii>limit && n>=3) text[n-1]=text[n-2]=text[n-3]='.';
        text[n]=0;
        gfx_text(s,x,y,text,scale,c);
        return;
    }
    size_t glyphs=xmb_text_width(p);
    for (unsigned i=0;i<limit && i<glyphs;++i,x+=(int)(8U*scale)) {
        unsigned ch=glyph(&p);
        if (glyphs>limit && limit>=3 && i>=limit-3U) ch='.';
        if (ch<128) {
            char one[2]={(char)ch,0};
            gfx_text(s,x,y,one,scale,c);
        } else {
            const uint8_t *rows=masks[ch-128U];
            for (unsigned r=0;r<7;++r)
                for (unsigned b=0;b<5;++b)
                    if (rows[r]&(16U>>b)) {
                        if (scale==1) gfx_pixel(s,x+1+(int)b,y+(int)r,c);
                        else gfx_rect(s,(GfxRect){x+(int)((b+1U)*scale),y+(int)(r*scale),scale,scale},c,true);
                    }
        }
    }
}


void xmb_draw_tiny(GfxSurface *s,int x,int y,const char *p,unsigned limit,uint32_t color)
{
    for (unsigned i=0;i<limit && *p;++i,x+=6) {
        unsigned ch=glyph(&p);
        for (unsigned row=0;row<7;++row) {
            unsigned mask;
            if (ch>=128) mask=masks[ch-128U][row];
            else {
                const uint8_t bits=font_ascii[ch-32U][row];
                /* Collapse the usually blank left or right margin and keep the stems. */
                mask=0;
                for (unsigned col=0;col<5;++col)
                    if (bits&(1U<<(col+1U))) mask|=16U>>col;
                if (bits&1U) mask|=16U;
                if (bits&0xc0U) mask|=1U;
            }
            for (unsigned col=0;col<5;++col)
                if (mask&(16U>>col)) gfx_pixel(s,x+(int)col,y+(int)row,color);
        }
    }
}

void xmb_dim(GfxSurface *s,GfxRect r)
{
    if (s->format!=GFX_RGB565_WIRE || (s->writable && !*s->writable) || !gfx_clip(s,&r)) return;
    GfxRect native=gfx_native_rect(s,r);
    for (int y=0;y<native.h;++y) {
        uint8_t *p=gfx_native_pixel(s,native.x,native.y+y);
        for (int x=0;x<native.w;++x,p+=2) {
            uint16_t color=(uint16_t)(((uint16_t)p[0]<<8)|p[1]);
            color=(color>>1)&0x7befU;
            p[0]=(uint8_t)(color>>8);
            p[1]=(uint8_t)color;
        }
    }
}
