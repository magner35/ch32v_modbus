/*

 * Created on Wed Sep 16 2026
 *
 * Copyright (c) 2026 by magner mr.jaedong@gmail.com
 */

#include "meter.h"
#include <stdint.h>
#include "debug.h"
#include "board.h"
#include "interpolation.h"
#include "filter.h"
#include "Modbus.h"
#include "modbus_registers.h"
#include "settings.h"
#include "eeprom.h"
#include "powermon.h"

/* ── Тайминги ── */
#define TIM_CLK_HZ 48000000UL // ajust for HSI
#define TIM_PRESCALER 1       /* PSC=0 → 48 МГц */
#define TIM_TICK_HZ (TIM_CLK_HZ / TIM_PRESCALER)

/* ── Пороги фильтрации (целочисленные, без float!) ── */
#define FREQ_MIN_HZ 1UL
#define FREQ_MAX_HZ 5500UL
/* duty ∈ [0.10 ; 0.90]  ⇔  pulse*10 ∈ [period ; period*9] */
#define DUTY_NUM_MIN 1UL
#define DUTY_NUM_MAX 9UL

/* Периоды в тиках, соответствующие порогам частоты */
#define PERIOD_MAX_TICKS (TIM_TICK_HZ / FREQ_MIN_HZ) /* 4 800 000 */
#define PERIOD_MIN_TICKS (TIM_TICK_HZ / FREQ_MAX_HZ) /*    10 666 */

#define POWERON_TIMEOUT 10

/* ── Счётчики ISR → main (volatile!) ── */
volatile uint32_t valid_pulse_count = 0;
/* Сумма периодов за окно ≤ 1 с ≈ 48 млн тиков + один период — uint32
 * хватает с запасом, а float-конверсия uint64 тянула ~300 Б библиотеки */
volatile uint32_t sum_period_ticks = 0;

/* Наработка прибора, сек: инкремент в timer100msCallback, восстановление
 * из flash при старте, сохранение при аварии питания */
uint32_t runtime_device;
uint32_t runtime_flowmeter;

/* Накопители объёма (нанолитры, uint64 — без потери точности) и счётчик
 * импульсов: восстановление из flash при старте, сохранение при аварии */
uint64_t totalnl = 0;
uint64_t gtotalnl = 0;
uint64_t impulses = 0;

/* Счётчик включений: +1 после 10 с устойчивой работы каждой сессии,
 * восстанавливается из flash */
uint16_t poweron_counter = 0;

#define MAX_WINDOW_CALLS 10 /* макс. окно = 1 с */

// constant for converting milliliters to nanoliters
#define ML_TO_NL_FACTOR 1000000.0F

#define RATEMAX_PERIOD 5

extern ema_filter_t ema_rate_filter;

void timer100msCallback(void)
{
    static uint8_t i = 0;
    static float frequency = 0;
    static uint8_t counter = 0;
    static uint8_t rateavg_counter = 0;
    static uint8_t poweron_timer;
    static bool power_flag;

    float kf_value;
    float rateavg = 0;
    float rateavg_prev = 0;
    float rate;

    GPIO_SetBits(LED2_GPIO_PORT, LED2_GPIO_PIN);

    counter++;

    /* снимок и условный сброс — в ОДНОЙ критической секции: при двух
     * секциях импульс между ними терялся из обоих окон */
    uint32_t cnt;
    uint32_t sum;
    __disable_irq();
    cnt = valid_pulse_count;
    sum = sum_period_ticks;
    if (cnt >= g_settings.rate_averaging || counter >= MAX_WINDOW_CALLS)
    {
        valid_pulse_count = 0;
        sum_period_ticks = 0;
        __enable_irq();

        /* Окно закрыто — считаем */
        counter = 0;
        float freq_hz = 0;
        if (sum > 0) /* cnt без валидных периодов → частоту не трогаем */
        {
            freq_hz = TIM_TICK_HZ / ((float)sum / cnt);
        }
        frequency = freq_hz;
        impulses = impulses + cnt;
    }
    else
    {
        /* окно продолжается — просто выходим из критической секции */
        __enable_irq();
    }

    // GPIO_SetBits(LED2_GPIO_PORT, LED2_GPIO_PIN);
    if (lpoints_count >= 2)
    {
        // kf_value = g_settings.meter_correction * interpolationConstrainedSpline(lpoint_forward_frequency, lpoint_forward_value, lpoints_count, frequency, 1); // 690 us
        kf_value = g_settings.meter_correction * interpolationCatmullSpline(lpoint_forward_frequency, lpoint_forward_value, lpoints_count, frequency, 1); // 690 us
    }
    else if (lpoints_count == 1)
    {
        /* единственная заполненная точка — линеаризация не применяется,
         * её значение работает как постоянный коэффициент (быв. meter_value) */
        kf_value = lpoint_forward_value[0] * g_settings.meter_correction;
    }
    else
    {
        kf_value = g_settings.meter_correction; /* таблица пуста */
    }
    // GPIO_ResetBits(LED2_GPIO_PORT, LED2_GPIO_PIN);

    // rate calculation
    float rate_raw = kf_value * frequency * COEF_RATE();
    float rateMLPM = kf_value * frequency * COEF_RATELPM(); // unsigned

    if (g_settings.rate_damping != 0)
        rate = emaFilterUpdate(&ema_rate_filter, rate_raw);
    else
        rate = rate_raw; // unsigned
    uint32_t irate = rateMLPM;

    // total pack calculation
    // calculate nanoliters per pulse (once per packet)
    float nl_per_pulse = kf_value * COEF_KF() * ML_TO_NL_FACTOR;
    // multiply the integer number of pulses by this factor and round it up
    uint64_t total_packetnl = (uint64_t)((float)cnt * nl_per_pulse + 0.5F);
    totalnl += total_packetnl;
    gtotalnl += total_packetnl;
    // Transferring data to the ml variables
    uint32_t itotalml = totalnl / ML_TO_NL_FACTOR;
    uint32_t igtotalml = gtotalnl / ML_TO_NL_FACTOR;
    // Recalculating the total, taking into account the fact that there are now nanoliters inside
    float total = ((float)totalnl / ML_TO_NL_FACTOR) / COEF_TOTAL();
    float gtotal = (float)gtotalnl / (ML_TO_NL_FACTOR * COEF_TOTAL());

    /* раз в секунду: наработка + пересчёт таблицы линеаризации */
    if (++i == 10)
    {
        i = 0;
        runtime_device++;
        if (frequency != 0)
        {
            runtime_flowmeter++;
        }

        // ratemax_rate_lpm
        rateavg = rateavg + rateMLPM;
        rateavg_counter++;
        if (rateavg_counter == RATEMAX_PERIOD)
        {
            rateavg_counter = 0;
            rateavg = rateavg / RATEMAX_PERIOD;
            if (rateavg > rateavg_prev)
            {
                rateavg_prev = rateavg;
                // g_settings.ratemax_rate_lpm = rateavg / 1000;
                // meterSafeWrite(&rateavg_prev, &rtc_ratemax, sizeof(float));
            }
            rateavg = 0;
        }

        if (!power_flag)
        {
            poweron_timer++;
            if (poweron_timer == POWERON_TIMEOUT)
            {
                power_flag = true;
                poweron_counter++;
            }
        }
    }

    modbusFloatToRegister(rate, &inputRegisters[IREG_RATE]);
    modbusFloatToRegister(total, &inputRegisters[IREG_TOTAL]);
    modbusFloatToRegister(gtotal, &inputRegisters[IREG_GTOTAL]);
    modbusFloatToRegister(rateMLPM, &inputRegisters[IREG_RATELPM]);

    modbusLongToRegister(irate, &inputRegisters[IREG_IRATEML]);
    modbusLongToRegister(itotalml, &inputRegisters[IREG_ITOTALML]);
    modbusLongToRegister(igtotalml, &inputRegisters[IREG_IGTOTALML]);

    modbusFloatToRegister(frequency, &inputRegisters[IREG_FREQUENCY]);
    modbusLongLongToRegister(impulses, &inputRegisters[IREG_IMPULSES]);
    modbusLongToRegister(runtime_device, &inputRegisters[IREG_RUNTIME_DEVICE]);
    modbusLongToRegister(runtime_flowmeter, &inputRegisters[IREG_RUNTIME_FLOWMETER]);

    inputRegisters[IREG_POWERON_NUMBER] = poweron_counter;

    /* отладочный регистр: младший байт — журнал критических данных
     * (бит0 найден, бит1 записан, бит2 верифицирован, бит3 прошлая сессия
     * с PVD-сохранением, бит4 аварийный путь, бит5 запись легла, бит6 НЕ
     * легла); биты 8-9 — PVDO при старте / PVD-прерывание;
     * биты 12-15 — счётчик входов в аварию */
    inputRegisters[IREG_DEBUG1] = (uint16_t)(critical_debug | ((uint16_t)powermon_debug << 8) | ((uint16_t)(powermon_fail_events & 0x0F) << 12));
    inputRegisters[IREG_DEBUG2] = lpoints_count;
    modbusFloatToRegister(kf_value, &inputRegisters[IREG_DEBUG3]);
    inputRegisters[IREG_DEBUG5] = 1979;

    GPIO_ResetBits(LED2_GPIO_PORT, LED2_GPIO_PIN);
}

void timer10msCallback(void)
{
    GEN_OUT_PORT->OUTDR ^= GEN_OUT_PIN;
}

/* ── Вариант Б: вход импульсов через ADC + аналоговый сторож (AWD) ──
 * Сигнал с PGA x32 (0..VDD) оцифровывается непрерывно на канале 7 (PD4);
 * AWD — аппаратный оконный компаратор с ПРОГРАММИРУЕМЫМИ порогами:
 * событие возникает при выходе выборки за окно [Low..High].
 * Динамическим переключением окна после каждого фронта получаем
 * триггер с гистерезисом ~0.66 В (против ~0.3 В у ножки) — дребезг
 * затянутых фронтов подавляется по построению, без IC-фильтра.
 * Метки времени — TIM2 (24 МГц, PB1), переполнения считает Update-IRQ.
 * Пороги в кодах 12-битного АЦП (VREF = VDD). */
// #define PULSE_AWD_HIGH 2460 /* ~60 % VDD ≈ 1.98 В */
// #define PULSE_AWD_LOW  1640 /* ~40 % VDD ≈ 1.32 В */
#define PULSE_AWD_HIGH 400 /* ~60 % VDD ≈ 1.98 В */
#define PULSE_AWD_LOW  20 /* ~40 % VDD ≈ 1.32 В */
static volatile uint8_t pulse_level = 0; /* 0 — низкий, 1 — высокий */

static void pulse_watch_rising(void)
{
    /* окно [0 .. HIGH]: событие только при выборке > HIGH */
    ADC_AnalogWatchdogThresholdsConfig(ADC1, PULSE_AWD_HIGH, 0);
}

static void pulse_watch_falling(void)
{
    /* окно [LOW .. 4095]: событие только при выборке < LOW */
    ADC_AnalogWatchdogThresholdsConfig(ADC1, 4095, PULSE_AWD_LOW);
}

/* Вариант Б: TIM2 — таймбаза 48 МГц (переполнения считает Update-IRQ),
 * фронты импульсов детектирует AWD АЦП по PD4 (см. ADC1_IRQHandler).
 * Прежний захват на SPL сохранён как BoardTimer2Init_CAP — не линкуется. */
void boardTimer2Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure = {0};
    ADC_InitTypeDef ADC_InitStructure = {0};
    NVIC_InitTypeDef NVIC_InitStructure = {0};

    /* ── TIM2: свободный счётчик 0..0xFFFF на 24 МГц ── */
    RCC_PB1PeriphClockCmd(RCC_PB1Periph_TIM2, ENABLE);
    TIM2->PSC = TIM_PRESCALER - 1;
    TIM2->ATRLR = 0xFFFF;
    TIM2->SWEVGR = TIM_UG;
    TIM_ITConfig(TIM2, TIM_IT_Update, ENABLE);
    NVIC_InitStructure.NVIC_IRQChannel = TIM2_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 1;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority = 1;
    NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&NVIC_InitStructure);
    TIM_Cmd(TIM2, ENABLE);

    /* ── АЦП: PD4 (канал 7) в аналоговом режиме, непрерывные конверсии ── */
    RCC_PB2PeriphClockCmd(RCC_PB2Periph_GPIOD | RCC_PB2Periph_ADC1, ENABLE);
    RCC_ADCCLKConfig(RCC_PCLK2_Div8); /* 48/8 = 6 МГц */

    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_4;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AIN;
    GPIO_Init(GPIOD, &GPIO_InitStructure);

    ADC_DeInit(ADC1);
    ADC_InitStructure.ADC_ScanConvMode = DISABLE;
    ADC_InitStructure.ADC_ContinuousConvMode = ENABLE;
    ADC_InitStructure.ADC_ExternalTrigConv = ADC_ExternalTrigConv_None;
    ADC_InitStructure.ADC_DataAlign = ADC_DataAlign_Right;
    ADC_InitStructure.ADC_NbrOfChannel = 1;
    ADC_Init(ADC1, &ADC_InitStructure);

    ADC_RegularChannelConfig(ADC1, ADC_Channel_7, 1, ADC_SampleTime_CyclesMode7);

    /* аналоговый сторож: аппаратно сравнивает каждую выборку с окном */
    ADC_AnalogWatchdogCmd(ADC1, ADC_AnalogWatchdog_SingleRegEnable);
    ADC_AnalogWatchdogSingleChannelConfig(ADC1, ADC_Channel_7);
    pulse_level = 0;
    pulse_watch_rising(); /* старт: ждём передний фронт */

    ADC_ITConfig(ADC1, ADC_IT_AWD, ENABLE);
    NVIC_InitStructure.NVIC_IRQChannel = ADC_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 1;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority = 1;
    NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&NVIC_InitStructure);

    ADC_Cmd(ADC1, ENABLE);
    ADC_SoftwareStartConvCmd(ADC1, ENABLE);
}

/* Прежний вариант: захват фронтов аппаратным IC (PD4, фильтр 0x0F).
 * Для справки/отката — не линкуется. */
void BoardTimer2Init_CAP(void)
{
    // Инициализация TIM2 Input Capture (вход PC1, полный ремап TIM2)
    GPIO_InitTypeDef GPIO_InitStruct = {0};
    TIM_TimeBaseInitTypeDef TIM_TimeBaseStruct = {0};
    TIM_ICInitTypeDef TIM_ICStruct = {0};
    NVIC_InitTypeDef NVIC_InitStruct = {0};

    /* 1. Тактирование GPIOD/AFIO и TIM2 */
    RCC_PB2PeriphClockCmd(RCC_PB2Periph_GPIOD | RCC_PB2Periph_AFIO, ENABLE);
    RCC_PB1PeriphClockCmd(RCC_PB1Periph_TIM2, ENABLE);

    /* 2. PD4 → вход с подтяжкой (TIM2_CH1/TI1, маппинг по умолчанию).
     * Ремап TIM2 явно сбрасываем — на случай посторонней записи в PCFR1 */
    GPIO_PinRemapConfig(GPIO_FullRemap_TIM2, DISABLE);
    GPIO_InitStruct.GPIO_Pin = GPIO_Pin_4;
    GPIO_InitStruct.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_InitStruct.GPIO_Speed = GPIO_Speed_30MHz;
    GPIO_Init(GPIOD, &GPIO_InitStruct);

    /* 3. TimeBase: PSC=0 → 48 МГц, ARR=0xFFFF */
    TIM_TimeBaseStruct.TIM_Period = 0xFFFF;
    TIM_TimeBaseStruct.TIM_Prescaler = TIM_PRESCALER - 1;
    TIM_TimeBaseStruct.TIM_ClockDivision = TIM_CKD_DIV1;
    TIM_TimeBaseStruct.TIM_CounterMode = TIM_CounterMode_Up;
    TIM_TimeBaseStruct.TIM_RepetitionCounter = 0;
    TIM_TimeBaseInit(TIM2, &TIM_TimeBaseStruct);

    /* 4. CH1: Input Capture, TI1, rising edge, без делителя.
     *    Фильтр максимальный (ICF=1111: fS=fDTS/32, N=8 → ~10.7 мкс при
     *    24 МГц PB1): сигнал с PGA x32 имеет затянутые фронты, дребезг
     *    у порога Шмитта длится микросекунды — слабый фильтр пропускал */
    TIM_ICStruct.TIM_Channel = TIM_Channel_1;
    TIM_ICStruct.TIM_ICPolarity = TIM_ICPolarity_Rising;
    TIM_ICStruct.TIM_ICSelection = TIM_ICSelection_DirectTI; // CC1S = 01
    TIM_ICStruct.TIM_ICPrescaler = TIM_ICPSC_DIV1;
    TIM_ICStruct.TIM_ICFilter = 0x0F;
    TIM_ICInit(TIM2, &TIM_ICStruct);

    /* 5. CH2: Input Capture, ТОЖЕ TI1 (cross-capture), falling edge */
    TIM_ICStruct.TIM_Channel = TIM_Channel_2;
    TIM_ICStruct.TIM_ICPolarity = TIM_ICPolarity_Falling;
    TIM_ICStruct.TIM_ICSelection = TIM_ICSelection_IndirectTI; // CC2S = 10 → TI1
    TIM_ICStruct.TIM_ICPrescaler = TIM_ICPSC_DIV1;
    TIM_ICStruct.TIM_ICFilter = 0x0F;
    TIM_ICInit(TIM2, &TIM_ICStruct);

    /* 6. Разрешаем прерывания CC1, CC2, Update */
    TIM_ITConfig(TIM2, TIM_IT_CC1 | TIM_IT_CC2 | TIM_IT_Update, ENABLE);

    /* 7. NVIC */
    NVIC_InitStruct.NVIC_IRQChannel = TIM2_IRQn;
    NVIC_InitStruct.NVIC_IRQChannelPreemptionPriority = 1;
    NVIC_InitStruct.NVIC_IRQChannelSubPriority = 1;
    NVIC_InitStruct.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&NVIC_InitStruct);

    /* 8. Старт таймера */
    TIM_Cmd(TIM2, ENABLE);
}

/* ── Файл-скоуп переменные ISR ── */
static volatile uint16_t prev_rising = 0;
static volatile uint32_t overflow_cnt_rising = 0;
static volatile uint32_t overflow_cnt_falling = 0;
static volatile uint32_t last_period_ticks = 0;
static volatile uint32_t last_good_period = 0; /* последний период в диапазоне */
#define MAX_OVF_CNT 10000UL



void TIM2_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void TIM2_IRQHandler(void)
{
    /* ── Update ── */
    if (TIM_GetITStatus(TIM2, TIM_IT_Update) != RESET)
    {
        if (overflow_cnt_rising < MAX_OVF_CNT)
            overflow_cnt_rising++;
        if (overflow_cnt_falling < MAX_OVF_CNT)
            overflow_cnt_falling++;
        TIM_ClearITPendingBit(TIM2, TIM_IT_Update);
    }

    /* ── CH1: rising ── */
    if (TIM_GetITStatus(TIM2, TIM_IT_CC1) != RESET)
    {
        uint16_t cap = TIM_GetCapture1(TIM2);
        last_period_ticks = (uint32_t)overflow_cnt_rising * 0x10000UL + (uint32_t)(cap - prev_rising);

        overflow_cnt_rising = 0;
        overflow_cnt_falling = 0;
        prev_rising = cap;

        TIM_ClearITPendingBit(TIM2, TIM_IT_CC1);
    }

    /* ── CH2: falling ── */
    if (TIM_GetITStatus(TIM2, TIM_IT_CC2) != RESET)
    {
        uint16_t cap = TIM_GetCapture2(TIM2);
        uint32_t pulse_ticks = (uint32_t)overflow_cnt_falling * 0x10000UL + (uint32_t)(cap - prev_rising);
        uint32_t period = last_period_ticks;

        /* ══════════════════════════════════════════════
         *  ФИЛЬТРАЦИЯ (целочисленная, без float!)
         * ══════════════════════════════════════════════ */
        uint8_t valid = 0;
        if (period != 0)
        {
            /* 1. Частота: PERIOD_MIN_TICKS ≤ period ≤ PERIOD_MAX_TICKS */
            if ((period >= PERIOD_MIN_TICKS) && (period <= PERIOD_MAX_TICKS))
            {
                /* 2. Скважность: 0.10 ≤ duty ≤ 0.90
                 *    duty = pulse/period
                 *    duty ≥ 0.10  ⇔  pulse * 10 ≥ period
                 *    duty ≤ 0.90  ⇔  pulse * 10 ≤ period * 9
                 */
                uint32_t p10 = pulse_ticks * 10UL;
                if ((p10 >= period) && (p10 <= period * DUTY_NUM_MAX))
                {
                    valid = 1;
                }
            }
        }

        /* ── Накопление для 100 мс задачи ── */
        if (valid)
        {
            valid_pulse_count++;
            sum_period_ticks += period;
        }

        TIM_ClearITPendingBit(TIM2, TIM_IT_CC2);
    }
}
/*******************************************************************************
 * @brief Вариант Б: фронт импульса по аналоговому сторожу АЦП.
 *   Окно переключается после каждого события, поэтому прерывание — ровно
 *   одно на фронт (сигнал между порогами внутри «мёртвой зоны»).
 *   Логика периода/скважности/валидации идентична прежнему захвату.
 ******************************************************************************/
void ADC1_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void ADC1_IRQHandler(void)
{
    if (ADC_GetITStatus(ADC1, ADC_IT_AWD) != RESET)
    {
        ADC_ClearITPendingBit(ADC1, ADC_IT_AWD);
        uint16_t sample = ADC_GetConversionValue(ADC1);
        uint16_t now = (uint16_t)TIM2->CNT;

        if (!pulse_level && sample > PULSE_AWD_HIGH)
        {
            /* ── передний фронт ── */
            last_period_ticks = overflow_cnt_rising * 0x10000UL + (uint32_t)(now - prev_rising);
            overflow_cnt_rising = 0;
            overflow_cnt_falling = 0;
            prev_rising = now;
            pulse_level = 1;
            pulse_watch_falling();
        }
        else if (pulse_level && sample < PULSE_AWD_LOW)
        {
            /* ── задний фронт: валидация и накопление ──
             * Ресинхронизация: у первого импульса после паузы период
             * мусорный (пачка/долгий простой) — раньше такой импульс
             * терялся ДВАЖДЫ (сам + следующий с мусорной скважностью).
             * Теперь: импульс с неизвестным периодом проверяем по
             * последнему достоверному периоду и считаем в объём,
             * а в сумму периодов кладём оценку last_good_period. */
            uint32_t period = last_period_ticks;
            uint32_t pulse_ticks = overflow_cnt_rising * 0x10000UL + (uint32_t)(now - prev_rising);

            if ((period >= PERIOD_MIN_TICKS) && (period <= PERIOD_MAX_TICKS))
            {
                /* период достоверен: обычная проверка скважности */
                uint32_t p10 = pulse_ticks * 10UL;
                if ((p10 >= period) && (p10 <= period * DUTY_NUM_MAX))
                {
                    last_good_period = period;
                    valid_pulse_count++;
                    sum_period_ticks += period;
                }
            }
            else
            {
                /* период неизвестен (первый импульс пачки): ширину
                 * проверяем по последнему достоверному периоду; если
                 * истории нет — по верхней границе частотомера */
                uint32_t ref = last_good_period;
                if (ref == 0)
                    ref = PERIOD_MAX_TICKS;
                if ((pulse_ticks >= PERIOD_MIN_TICKS) &&
                    (pulse_ticks <= ref - ref / 10UL)) /* ≤90 % опорного */
                {
                    valid_pulse_count++;
                    if (last_good_period != 0)
                        sum_period_ticks += last_good_period; /* оценка */
                }
            }
            pulse_level = 0;
            pulse_watch_rising();
        }
    }
}
