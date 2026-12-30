#ifndef _MODBUS_CONTROL_H_
#define _MODBUS_CONTROL_H_

/* Первичное заполнение holding-регистров текущими значениями (как по
 * HCTRL_ALL_READ). Вызвать один раз при старте, после initModbus(). */
void modbusControlInit(void);

/* Диспетчер управляющих команд Modbus (HREG_CONTROL + пароль).
 * Вызывать из главного цикла — при пустой команде сразу возвращается. */
void modbusControl(void);

#endif // !_MODBUS_CONTROL_H_
