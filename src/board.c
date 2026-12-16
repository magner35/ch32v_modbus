#include "board.h"
#include "settings.h" /* ILEVEL_1 — режим внешнего резистора OPA */

/* System tick 1 мс — таймбаза soft-таймеров и таймаутов Modbus */
void boardSysTickInit(void)
{
    NVIC_EnableIRQ(SysTicK_IRQn);
    SysTick->SR &= ~(1 << 0);
    SysTick->CMP = (SystemCoreClock / 1000) - 1;
    SysTick->CNT = 0;
    SysTick->CTLR = 0xF;
}

/* Аналоговый выход: 12-битный ШИМ TIM1 CH1 → PC6.
 * CH1 по умолчанию живёт на PD2 (занят генератором) — PartialRemap2
 * уводит его на PC6 (заодно CH2→PC7, CH3→PC0, если понадобятся).
 * Тактовая 48 МГц / (ARR+1) = 4096 ≈ 11.72 кГц. TIM1 висит на PB2-шине. */
void boardPwmInit(void)
{
    GPIO_InitTypeDef GPIO_InitStructure = {0};
    TIM_TimeBaseInitTypeDef TIM_TimeBaseInitStructure = {0};
    TIM_OCInitTypeDef TIM_OCInitStructure = {0};

    RCC_PB2PeriphClockCmd(RCC_PB2Periph_TIM1 | RCC_PB2Periph_GPIOC |
                              RCC_PB2Periph_AFIO,
                          ENABLE);

    GPIO_PinRemapConfig(GPIO_PartialRemap2_TIM1, ENABLE); /* TIM1_RM=0010 */

    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_6;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_30MHz;
    GPIO_Init(GPIOC, &GPIO_InitStructure);

    TIM_TimeBaseInitStructure.TIM_Prescaler = 0;
    TIM_TimeBaseInitStructure.TIM_Period = 4095; /* 12 бит разрешения */
    TIM_TimeBaseInitStructure.TIM_ClockDivision = TIM_CKD_DIV1;
    TIM_TimeBaseInitStructure.TIM_CounterMode = TIM_CounterMode_Up;
    TIM_TimeBaseInitStructure.TIM_RepetitionCounter = 0;
    TIM_TimeBaseInit(TIM1, &TIM_TimeBaseInitStructure);

    TIM_OCInitStructure.TIM_OCMode = TIM_OCMode_PWM1;
    TIM_OCInitStructure.TIM_OutputState = TIM_OutputState_Enable;
    TIM_OCInitStructure.TIM_OutputNState = TIM_OutputNState_Disable;
    TIM_OCInitStructure.TIM_Pulse = 0; /* старт с заполнением 0 */
    TIM_OCInitStructure.TIM_OCPolarity = TIM_OCPolarity_High;
    TIM_OC1Init(TIM1, &TIM_OCInitStructure);
    TIM_OC1PreloadConfig(TIM1, TIM_OCPreload_Enable); /* смена duty без глитчей */
    TIM_ARRPreloadConfig(TIM1, ENABLE);

    TIM_CtrlPWMOutputs(TIM1, ENABLE); /* MOE: без него у TIM1 вывода нет */
    TIM_Cmd(TIM1, ENABLE);
}

/* Заполнение 0..4095 (12 бит); preload — значение вступает в силу
 * с начала следующего периода, без разрыва фронта */
void boardPwmSetDuty(uint16_t duty)
{
    TIM_SetCompare1(TIM1, duty);
}

/* Конфигурация OPA2 по чувствительности входа (input_sens):
 *   ILEVEL_1   — внешний резистор 2 кОм на PD0 (аналоговый вход OPA_N1),
 *                усиление задаётся внутренней ОС + внешним резистором;
 *   остальные  — внутренний PGA×32 (минусовый вход внутри кристалла).
 * Положительный вход — PD7 (CHP1), выход OUT0 — PD4 → ADC_IN7.
 * Вызывается при старте (после meterInit) и при записи input_sens
 * по Modbus; повторный вызов безопасен (disable → init → enable). */
void boardOpaApplySens(uint8_t input_sens)
{
    GPIO_InitTypeDef GPIO_InitStructure = {0};
    OPA_InitTypeDef OPA_InitStructure = {0};

    if (input_sens == ILEVEL_1)
    {
        /* PD0 — аналоговый режим: отключить цифровой входовой буфер */
        RCC_PB2PeriphClockCmd(RCC_PB2Periph_GPIOD, ENABLE);
        GPIO_InitStructure.GPIO_Pin = GPIO_Pin_0;
        GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AIN;
        GPIO_Init(GPIOD, &GPIO_InitStructure);
        OPA_InitStructure.NSEL = CHN1; /* минусовый вход — пин PD0 */
    }
    else
    {
        OPA_InitStructure.NSEL = CHN_PGA_32xIN;
    }

    OPA_Unlock();
    OPA_Cmd(DISABLE);
    OPA_InitStructure.PSEL = CHP1; /* PD7 */
    OPA_InitStructure.Mode = OUT_IO_OUT0;
    OPA_InitStructure.FB = FB_ON;
    OPA_InitStructure.OPA_HS = HS_OFF;
    OPA_Init(&OPA_InitStructure);
    OPA_Cmd(ENABLE);
}

/* Инициализация GPIO. Все пины — выходы push-pull:
 * PC7 (LED2). PC4/PD1 (UART) и PC3/PC0 (DE/RE̅ драйвера
 * RS485) настраивает modbusUART_Initialise.
 * Раскладка исчерпывает пины QFN12 (V005D6U6) полностью: PC6 — ШИМ,
 * PD4/PD7 — OPA, PD0 — минусовый вход OPA (ILEVEL_1), PA1/PA2 — кварц.
 * Свободных пинов нет.
 */
void boardGpioInit(void)
{
    GPIO_InitTypeDef GPIO_InitStructure = {0};

    RCC_PB2PeriphClockCmd(RCC_PB2Periph_GPIOC, ENABLE);
    RCC_PB2PeriphClockCmd(RCC_PB2Periph_GPIOD, ENABLE);

    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_30MHz;

    GPIO_InitStructure.GPIO_Pin = LED2_GPIO_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(LED2_GPIO_PORT, &GPIO_InitStructure);
}
