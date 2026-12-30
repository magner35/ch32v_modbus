/*
 * Created on Wed Sep 16 2026
 *
 * Copyright (c) 2026 by magner mr.jaedong@gmail.com
 */

#include "debug.h"
#include "Modbus.h"
#include "ModbusPort.h"
#include "board.h"
#include "soft_timer.h"
#include "meter.h"
#include "modbus_control.h"
#include "critical.h"
#include "powermon.h"
#include "settings.h"

/* Global Variable */
soft_timer_t timer_100ms;
soft_timer_t timer_10ms;

int main(void)
{
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_1);
    SystemCoreClockUpdate();

    boardGpioInit();
    boardSysTickInit();
    boardTimer2Init();
    boardPwmInit();
    powermonInit();
    meterInit(); /* загрузка настроек ДО initModbus: адрес берётся из g_settings */
    boardOpaApplySens(g_settings.input_sens); /* OPA по чувствительности входа */
    initModbus(g_settings.interfaceRS485_slave_address);
    modbusControlInit(); /* holding-регистры ← сохранённые значения, как по HCTRL_ALL_READ */

    criticalRestore(); /* автовосстановление накопителей из flash */

    softTimerInit(&timer_100ms, 100, timer100msCallback);
    softTimerInit(&timer_10ms, 10, timer10msCallback);

    while (1)
    {
        if (criticalPowerfailPoll())
            continue; /* авария питания: сохранены, стоим */

        processModbus();
        modbusControl(); /* диспетчер команд HREG_CONTROL */
        softTimerCheck(&timer_100ms);
        softTimerCheck(&timer_10ms);

        /* SLEEP: ядро спит до ближайшего прерывания (SysTick 1 мс, AWD-фронты,
         * USART RX). Периферия жива: обмен и измерение не страдают — процесс
         * модбаса обслуживается по пробуждению SysTick, приём аппаратный */
        __WFI();
    }
    return 0;
}

/* interrupts */

/*******************************************************************************
 * @brief System tick interrupt
 * @param None
 * @return None
 ******************************************************************************/
void SysTick_Handler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void SysTick_Handler(void)
{
    softTimerInc(1);
    modbusTimerValues();
    SysTick->SR = 0;
}
