#ifndef _BOARD_H_
#define _BOARD_H

#include "ch32v00x_gpio.h"

// Output signal
/* PD0 временно освобождён из-под LED1: на нём резистор 2 кОм —
 * минусовый вход OPA_N1 (режим ILEVEL_1). Индикации аварии питания нет */
#define LED2_GPIO_PORT (GPIOC)
#define LED2_GPIO_PIN (GPIO_Pin_7) /* отладка: повторитель импульсов после фильтра (meter.c, PULSE_DEBUG_TOGGLE) */

// #define GEN_OUT_PORT (GPIOD)
// #define GEN_OUT_PIN (GPIO_Pin_2)

void boardGpioInit(void);
void boardSysTickInit(void);
void boardOpaApplySens(uint8_t input_sens); /* конфигурация OPA по input_sens */

/* Аналоговый выход: 12-битный ШИМ TIM1 CH1 → PC6, ~11.72 кГц */
void boardPwmInit(void);
void boardPwmSetDuty(uint16_t duty); /* 0..4095 */

#endif // _BOARD_H_