/*
 * Created on Mon Oct 19 2026
 *
 * Copyright (c) 2026 by magner mr.jaedong@gmail.com
 */

#include "settings.h"
#include "modbus_registers.h"
#include <stddef.h>
#include "filter.h"
#include "eeprom.h" /* flash_page_erase/program, crc32 */

/* Таблицы линеаризации — массивы, в SETTINGS_TABLE не входят */
float lpoint_forward_frequency[LPOINTS];
float lpoint_forward_value[LPOINTS];

/* Эффективное число точек линеаризации (результат settingsLpoints) */
uint8_t lpoints_count = 0;

/* Целочисленные степени из крошечных диапазонов: вместо pow()/round()
 * (double softfloat, ~1500 тактов на вызов) - константные таблицы.
 * units_* ∈ {0,1,2} = мл/л/м³; units_time_base ∈ {0,1,2} = с/мин/ч.
 * Сами коэффициенты пересчёта вычисляются на месте (COEF_* в settings.h):
 * кэш из 9 float в csettings удалён ради ОЗУ, выражения из таблиц дёшевы. */
const float pow1000_tab[3] = {1.0f, 1000.0f, 1000000.0f};
const float pow60_tab[3] = {1.0f, 60.0f, 3600.0f};

/* Рабочая копия настроек */
settings_t g_settings;

ema_filter_t ema_rate_filter;

#define DESC_ROW(n, t, mn, mx, dv, rg, gr) ST_DESC_##t(n, mn, mx, dv, rg, gr)
const setting_desc_t g_settings_desc[SETTINGS_COUNT] =
    {
        SETTINGS_TABLE(DESC_ROW)

};

#define OFFS_ROW(n, t, mn, mx, dv, rg, gr) offsetof(settings_t, n),
const uint16_t g_settings_offs[SETTINGS_COUNT] =
    {
        SETTINGS_TABLE(OFFS_ROW)

};

void meterInit(void)
{
    if (!settingsLoadFlash())
    {
        settingsLoadFactory();
        /* таблицы линеаризации: заводские значения (при валидном образе
         * flash приходят из него) */
        for (uint8_t i = 0; i < LPOINTS; i++)
        {
            lpoint_forward_frequency[i] = factory_lpoint_forward_frequency[i];
            lpoint_forward_value[i] = factory_lpoint_forward_value[i];
        }
    }
    lpoints_count = settingsLpoints(); /* сразу посчитать lpoints_count, не ждать 1 с */

    /* TODO: применить к железу — адрес/скорость/чётность RS485, пороги фильтра датчика */

    // Initializing the filter with the damping time from the settings
    emaFilterInit(&ema_rate_filter, g_settings.rate_damping, true);
}

void settingsLoadFactory(void)
{
    for (uint8_t i = 0; i < SETTINGS_COUNT; i++)
    {
        const setting_desc_t *d = &g_settings_desc[i];
        void *field = (uint8_t *)&g_settings + g_settings_offs[i];
        switch ((setting_type_t)d->type)
        {
        case ST_FLOAT:
            *(float *)field = d->lim.f.def;
            break;
        case ST_U32:
            *(uint32_t *)field = d->lim.u32.def;
            break;
        case ST_U16:
            *(uint16_t *)field = d->lim.u16.def;
            break;
        case ST_I8:
            *(int8_t *)field = d->lim.i8.def;
            break;
        case ST_U8:
            *(uint8_t *)field = d->lim.u8.def;
            break;
        case ST_ENUM:
            *(uint8_t *)field = d->lim.e.def;
            break;
        case ST_BOOL:
            *(bool *)field = (d->lim.b.def != 0);
            break;
        }
    }
}

bool settingsCheck(uint8_t idx, float val)
{
    if (idx >= SETTINGS_COUNT)
        return false;
    const setting_desc_t *d = &g_settings_desc[idx];

    switch ((setting_type_t)d->type)
    {
    case ST_FLOAT:
        return (val == val); /* без ограничений, отсекаем только NaN */
    case ST_BOOL:
        return (val == 0.0f) || (val == 1.0f);
    case ST_ENUM:
        return (val >= 0.0f) && (val <= (float)(d->lim.e.count - 1u));
    case ST_U8:
        return (val >= (float)d->lim.u8.min) && (val <= (float)d->lim.u8.max);
    case ST_I8:
        return (val >= (float)d->lim.i8.min) && (val <= (float)d->lim.i8.max);
    case ST_U16:
        return (val >= (float)d->lim.u16.min) && (val <= (float)d->lim.u16.max);
    case ST_U32:
        return (val >= (float)d->lim.u32.min) && (val <= (float)d->lim.u32.max);
    }
    return false;
}

float settingsGet(uint8_t idx)
{
    if (idx >= SETTINGS_COUNT)
        return 0.0f;
    const setting_desc_t *d = &g_settings_desc[idx];
    const void *field = (const uint8_t *)&g_settings + g_settings_offs[idx];
    switch ((setting_type_t)d->type)
    {
    case ST_FLOAT:
        return *(const float *)field;
    case ST_U32:
        return (float)*(const uint32_t *)field;
    case ST_U16:
        return (float)*(const uint16_t *)field;
    case ST_I8:
        return (float)*(const int8_t *)field;
    case ST_U8:
    case ST_ENUM:
        return (float)*(const uint8_t *)field;
    case ST_BOOL:
        return (float)*(const bool *)field;
    }
    return 0.0f;
}

bool settingsSet(uint8_t idx, float val)
{
    if (!settingsCheck(idx, val))
        return false;
    const setting_desc_t *d = &g_settings_desc[idx];
    void *field = (uint8_t *)&g_settings + g_settings_offs[idx];
    switch ((setting_type_t)d->type)
    {
    case ST_FLOAT:
        *(float *)field = val;
        break;
    case ST_U32:
        *(uint32_t *)field = (uint32_t)val;
        break;
    case ST_U16:
        *(uint16_t *)field = (uint16_t)val;
        break;
    case ST_I8:
        *(int8_t *)field = (int8_t)val;
        break;
    case ST_U8:
        *(uint8_t *)field = (uint8_t)val;
        break;
    case ST_ENUM:
        *(uint8_t *)field = (uint8_t)val;
        break;
    case ST_BOOL:
        *(bool *)field = (val != 0.0f);
        break;
    }
    return true;
}

uint8_t settingsLpoints(void)
{
    /* 1. Заполненный префикс: первая незаполненная точка (частота <= 0 или
     *    NaN) обрывает таблицу, она и все последующие не учитываются. */
    uint8_t n = 0;
    while (n < LPOINTS && lpoint_forward_frequency[n] > 0.0f)
        n++;

    /* 2. Нормализация: частоты строго возрастают, дубликаты недопустимы.
     *    Минимальный шаг — 1 Гц. Неиспользованный хвост не трогаем. */
    for (uint8_t i = 1; i < n; i++)
    {
        if (lpoint_forward_frequency[i] <= lpoint_forward_frequency[i - 1])
            lpoint_forward_frequency[i] = lpoint_forward_frequency[i - 1] + 1.0f;
    }

    /* 3. Линеаризация требует минимум две точки, иначе — выключена */
    /* одна заполненная точка — валидный режим: константный коэффициент
     * (см. meter.c); сплайн — от двух точек */
    lpoints_count = (n >= 1) ? n : 0;
    return lpoints_count;
}

/* ── Flash: ping-pong двух страниц в 1К-секторе под журналом ───────────── */
#if defined(CH32V005D6)        /* CH32V005D6U6: 32К flash */
#define SET_PAGE_A 0x08007800UL /* сектор настроек под журналом 0x08007C00 */
#else                          /* CH32V006: 62К flash */
#define SET_PAGE_A 0x0800EC00UL /* сектор настроек под журналом 0x0800F000 */
#endif
#define SET_PAGE_B (SET_PAGE_A + 256UL)

_Static_assert(sizeof(settings_flash_t) <= 256, "settings record exceeds flash page");
_Static_assert(sizeof(settings_flash_t) % 4 == 0, "settings record must be whole words");

volatile uint8_t settings_debug = 0; /* биты — в комментарии к extern в settings.h */

static uint16_t settings_seq = 0; /* seq последней записи (0 — ещё не сохраняли) */
static uint8_t settings_page = 0; /* страница свежей записи: 0 = A, 1 = B */

static bool settings_record_valid(const settings_flash_t *r)
{
    return (r->magic == SETTINGS_MAGIC) &&
           (r->version == SETTINGS_VERSION) &&
           (r->crc32 == crc32((const uint8_t *)&r->payload, sizeof(r->payload)));
}

/* Валидная запись страницы или NULL */
static const settings_flash_t *settings_page_read(uint32_t addr)
{
    const settings_flash_t *r = (const settings_flash_t *)addr;
    return settings_record_valid(r) ? r : NULL;
}

bool settingsLoadFlash(void)
{
    const settings_flash_t *a = settings_page_read(SET_PAGE_A);
    const settings_flash_t *b = settings_page_read(SET_PAGE_B);
    const settings_flash_t *best = NULL;

    /* максимум seq с учётом перехода через 65535 */
    if (a != NULL && (b == NULL || (int16_t)(a->seq - b->seq) >= 0))
    {
        best = a;
        settings_page = 0;
    }
    else if (b != NULL)
    {
        best = b;
        settings_page = 1;
    }

    if (best == NULL)
        return false; /* ни одной валидной — вызывающий грузит заводские */

    settings_debug |= 0x01; /* валидный образ найден */
    g_settings = best->payload.settings;
    for (uint8_t i = 0; i < LPOINTS; i++)
    {
        lpoint_forward_frequency[i] = best->payload.lpf[i];
        lpoint_forward_value[i] = best->payload.lpv[i];
    }
    lpoints_count = best->payload.lpoints;
    settings_seq = best->seq;
    settings_debug |= 0x02; /* образ перенесён в рабочие копии */
    return true;
}

bool settingsSaveFlash(void)
{
    settings_flash_t rec = {0}; /* нули: reserve детерминирован */
    rec.magic = SETTINGS_MAGIC;
    rec.version = SETTINGS_VERSION;
    rec.seq = (uint16_t)(settings_seq + 1);
    rec.payload.settings = g_settings;
    for (uint8_t i = 0; i < LPOINTS; i++)
    {
        rec.payload.lpf[i] = lpoint_forward_frequency[i];
        rec.payload.lpv[i] = lpoint_forward_value[i];
    }
    rec.payload.lpoints = lpoints_count;
    rec.crc32 = crc32((const uint8_t *)&rec.payload, sizeof(rec.payload));

    /* ping-pong: писать в страницу, где лежит УСТАРЕВШАЯ копия */
    uint32_t addr = (settings_page == 0) ? SET_PAGE_B : SET_PAGE_A;
    settings_debug &= (uint8_t)~0x1C; /* снять биты прошлой записи (2,3,4) */

    /* ~4.5 мс с замиранием ядра на шине flash; вызов из диспетчера команд
     * между транзакциями Modbus, мастер ждёт ответ — потерь байтов нет */
    __disable_irq();
    if (*(const uint32_t *)addr != 0xFFFFFFFFUL)
    {
        settings_debug |= 0x10; /* бит4: страница стёрта перед записью */
        flash_page_erase(addr);
    }
    flash_page_program(addr, &rec, sizeof(rec));
    __enable_irq();

    if (!settings_record_valid((const settings_flash_t *)addr))
    {
        settings_debug |= 0x08; /* бит3: запись НЕ легла (старая копия целá) */
        return false;
    }

    settings_page = (settings_page == 0) ? 1 : 0;
    settings_seq = rec.seq;
    settings_debug |= 0x04; /* бит2: сохранение легло */
    return true;
}
