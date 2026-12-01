/*
 * Created on Tue Dec 01 2026
 *
 * Copyright (c) 2026 by magner mr.jaedong@gmail.com
 */

#include "critical.h"

#include "debug.h"
#include "Modbus.h"     /* стоп обмена при аварии */
#include "board.h"      /* LED1 — индикация аварии */
#include "eeprom.h"     /* журнал критических данных */
#include "meter.h"      /* накопители */
#include "powermon.h"   /* детектор аварии питания */

static bool critical_saved = false; /* разовость сохранения при аварии */

/* Снять мгновенный снимок накопителей */
static void critical_snapshot(critical_payload_t *cp)
{
    cp->runtime_device = runtime_device;
    cp->runtime_flowmeter = runtime_flowmeter;
    cp->impulses = impulses;
    cp->totalnl = totalnl;
    cp->gtotalnl = gtotalnl;
    cp->poweron_counter = poweron_counter; /* uint16, см. critical_payload_t */
}

void criticalRestore(void)
{
    critical_payload_t critical;

    /* автовосстановление из журнала */
    if (critical_init(&critical))
    {
        runtime_device = critical.runtime_device;
        runtime_flowmeter = critical.runtime_flowmeter;
        impulses = critical.impulses;
        totalnl = critical.totalnl;
        gtotalnl = critical.gtotalnl;
        poweron_counter = critical.poweron_counter;
    }

    /* контрольная точка при старте: свежая запись в журнал при стабильном
     * питании — заодно проверка тракта записи (см. critical_debug) */
    critical_snapshot(&critical);
    critical_save(&critical, false);
}

bool criticalPowerfailPoll(void)
{
    if (powermonFailed())
    {
        if (!critical_saved)
        {
            /* разовая фиксация: сохранить и остановить всё */
            critical_payload_t critical;
            critical_snapshot(&critical);
            critical_debug |= 0x10; /* бит4: вход в аварийный путь */
            if (critical_save(&critical, true))
                critical_debug |= 0x20; /* бит5: аварийная запись легла */
            else
                critical_debug |= 0x40; /* бит6: запись НЕ легла */
            critical_saved = true;

            USART_ITConfig(USART1, USART_IT_RXNE, DISABLE); /* стоп обмен */
            NVIC_DisableIRQ(TIM2_IRQn);                     /* стоп расчёты */
            GPIO_SetBits(LED1_GPIO_PORT, LED1_GPIO_PIN);
        }
        /* ждём: либо питание окончательно пропадёт, либо PVD снимет аварию */
        return true;
    }

    if (critical_saved)
    {
        /* питание восстановилось — продолжаем работу */
        critical_saved = false;
        GPIO_ResetBits(LED1_GPIO_PORT, LED1_GPIO_PIN);
        NVIC_EnableIRQ(TIM2_IRQn);
        USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);
    }
    return false;
}
