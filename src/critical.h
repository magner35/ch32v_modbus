#ifndef _CRITICAL_H_
#define _CRITICAL_H_

#include <stdbool.h>
#include <stdint.h>

/* Автовосстановление критических данных из flash и фиксация при аварии
 * питания. Модуль владеет всей работой с журналом: main вызывает только
 * criticalRestore() при старте и criticalPowerfailPoll() в цикле. */

/* Старт: восстановление накопителей из журнала + контрольная запись
 * (заодно самопроверка тракта записи, см. critical_debug в eeprom.h) */
void criticalRestore(void);

/* Обработка аварии питания в главном цикле:
 *   true  — авария: цикл должен немедленно продолжиться без работы;
 *   false — питание в норме (включая восстановление после аварии) */
bool criticalPowerfailPoll(void);

#endif // !_CRITICAL_H_
