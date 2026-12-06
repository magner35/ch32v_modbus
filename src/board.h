#ifndef _BOARD_H_
#define _BOARD_H

#include "ch32v00x_gpio.h"

// Output signal
#define LED1_GPIO_PORT (GPIOD)
#define LED1_GPIO_PIN (GPIO_Pin_0)

#define LED2_GPIO_PORT (GPIOC)
#define LED2_GPIO_PIN (GPIO_Pin_7)

// #define GEN_OUT_PORT (GPIOD)
// #define GEN_OUT_PIN (GPIO_Pin_2)

void boardGpioInit(void);
void boardSysTickInit(void);
void OPA2_Init(void);

/* Аналоговый выход: 12-битный ШИМ TIM1 CH1 → PC6, ~11.72 кГц */
void boardPwmInit(void);
void boardPwmSetDuty(uint16_t duty); /* 0..4095 */

#endif // _BOARD_H_