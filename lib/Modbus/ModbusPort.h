#ifndef __MODBUSPORT__H
#define __MODBUSPORT__H

#include "Modbus.h"

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

extern volatile unsigned char ReceiveBuffer[MODBUS_RECEIVE_BUFFER_SIZE];
extern volatile unsigned char ReceiveCounter;

extern void modbusUART_Initialise(void);

extern void modbusTimerValues(void);

#define RS485_DE_GPIO_PORT (GPIOC)
#define RS485_DE_GPIO_PIN (GPIO_Pin_3)
#define RS485_RE_GPIO_PORT (GPIOC)  /* THVD2410 RE̅: 0 — приёмник вкл */
#define RS485_RE_GPIO_PIN (GPIO_Pin_0)

void set_rs485_de_enable(void);
void set_rs485_de_disable(void);

/* THVD2410 shutdown: DE=0 + RE̅=1 дольше 500 нс → Icc < 1 мкА.
 * Приёмник глух — из сна выводит только rs485ShutdownExit() */
void rs485ShutdownEnter(void);
void rs485ShutdownExit(void); /* RE̅=0: приёмник готов через 8–25 нс */

#endif
