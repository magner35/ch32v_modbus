#ifndef _POWERMON_H_
#define _POWERMON_H_

#include <stdbool.h>
#include <stdint.h>
#include "ch32v00x_pwr.h"

/* Аппаратный PVD: выход → EXTI Line8, прерывание PVD_IRQn по обоим фронтам.
 * У V00X поле PLS[1:0] ДВУХБИТНОЕ — всего 4 порога (CH32V006DS0 V2.0,
 * табл. 3-4; PWR_CTLR биты 6:5), восстановление / спад:
 *   PLS=00: 1.86/1.85 В   PLS=01: 2.22/2.21 В
 *   PLS=10: 2.42/2.40 В   PLS=11: 2.64/2.59 В
 * Выбран максимум PWR_PVDLevel_3 (PLS=11): спад 2.59 В.
 * Отдельного минимума записи
 * flash в документах НЕТ: чип (включая запись flash) специфицирован
 * во всём диапазоне VDD 2.0…5.5 В, с АЦП 2.4…5.5 В (DS табл. 3-2),
 * а PVD по RM п.2.2.2 — штатное средство сохранения данных перед
 * снятием питания. Окно: 2.59 В → ~2.4 В (гарантия с АЦП), tprog
 * страницы ≤2 мс (DS табл. 3-14) — успевает, проверено на железе
 * (critical_debug бит5).
 */
#define POWERMON_PVD_LEVEL PWR_PVDLevel_3

extern volatile uint8_t powermon_fail_events; /* входы в аварию в этой сессии */
extern volatile uint8_t powermon_debug;       /* биты-источники аварии */

void powermonInit(void);   /* PVD + прерывание */
bool powermonFailed(void); /* true — питание ниже порога */

#endif // _POWERMON_H_
