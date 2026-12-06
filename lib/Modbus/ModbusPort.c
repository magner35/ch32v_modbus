#include "ModbusPort.h"
#include "debug.h"
#include "settings.h"

// Modbus RTU Variables
volatile unsigned char ReceiveBuffer[MODBUS_RECEIVE_BUFFER_SIZE]; // Buffer to collect data from hardware
volatile unsigned char ReceiveCounter = 0;                        // Collected data number

/* Инициализация USART2 (RS-485) на SPL.
 * Параметры — из настроек (ЗОВЁТСЯ СТРОГО ПОСЛЕ meterInit!),
     * значения enum'ов см. SETTINGS_TABLE: baudrate 0-9, parity 0-2, stop 0/1 */
void modbusUART_Initialise(void)
{
    static const uint32_t baud_table[] = {1200, 2400, 4800, 9600, 14400, 19200, 28800, 38400, 57600, 115200};
    uint32_t baud = baud_table[g_settings.interfaceRS485_baudrate % (sizeof(baud_table) / sizeof(baud_table[0]))];
    uint16_t parity = USART_Parity_No;
    uint16_t word_length = USART_WordLength_8b;

    switch (g_settings.interfaceRS485_parity)
    {
    case 1:
        parity = USART_Parity_Even;
        word_length = USART_WordLength_9b; /* 8 данных + бит чётности */
        break;
    case 2:
        parity = USART_Parity_Odd;
        word_length = USART_WordLength_9b;
        break;
    default:
        break;
    }

    GPIO_InitTypeDef GPIO_InitStructure = {0};

    RCC_PB2PeriphClockCmd(RCC_PB2Periph_GPIOD, ENABLE);
    RCC_PB2PeriphClockCmd(RCC_PB2Periph_GPIOC, ENABLE);
    RCC_PB2PeriphClockCmd(RCC_PB2Periph_AFIO, ENABLE); /* без него PCFR1 не пишется */

    /* USART2 TX-->C.4   RX-->D.1 — ремап 101: единственная пара UART,
     * целиком попадающая в пины QFN12 (V005D6U6/V006D8U7).
     * PD1 он же SWDIO: отладчик WCH-Link подключается по reset,
     * когда пин ещё не занят UART. */
    GPIO_PinRemapConfig(GPIO_PartialRemap5_USART2, ENABLE);

    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_4;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_30MHz;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOC, &GPIO_InitStructure);
    /* PD1 (RX) с подтяжкой вверх: в shutdown выход R трансивера
     * отключён (high-Z) — плавающий вход ловит шум и рождает ложные байты */
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_1;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOD, &GPIO_InitStructure);

    USART_InitTypeDef USART_InitStructure = {0};
    NVIC_InitTypeDef NVIC_InitStructure = {0};

    RCC_PB2PeriphClockCmd(RCC_PB2Periph_USART2, ENABLE);

    USART_InitStructure.USART_BaudRate = baud;
    USART_InitStructure.USART_WordLength = word_length;
    USART_InitStructure.USART_StopBits = (g_settings.interfaceRS485_stopbits)
                                             ? USART_StopBits_2
                                             : USART_StopBits_1;
    USART_InitStructure.USART_Parity = parity;
    USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    USART_InitStructure.USART_Mode = USART_Mode_Tx | USART_Mode_Rx;
    USART_Init(USART2, &USART_InitStructure);
    USART_ITConfig(USART2, USART_IT_RXNE, ENABLE);

    NVIC_InitStructure.NVIC_IRQChannel = USART2_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 1;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority = 1;

    NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&NVIC_InitStructure);

    // Serial port enable output
    GPIO_InitStructure.GPIO_Pin = RS485_DE_GPIO_PIN | RS485_RE_GPIO_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_30MHz;
    GPIO_Init(RS485_DE_GPIO_PORT, &GPIO_InitStructure);
    set_rs485_de_disable(); /* приём по умолчанию: DE=0, RE̅=0 */

    USART_Cmd(USART2, ENABLE);
}

/*************************Interrupt Fonction Slave*****************************/
// Call this function into your UART Interrupt. Collect data from it!
// Better to use DMA
void ReceiveInterrupt(unsigned char Data)
{
    ReceiveBuffer[ReceiveCounter] = Data;
    ReceiveCounter++;

    if (ReceiveCounter > MODBUS_RECEIVE_BUFFER_SIZE)
        ReceiveCounter = 0;

    ModbusTimerValue = 0;
}

// Call this function into 1ms Interrupt or Event!
void modbusTimerValues(void)
{
    ModbusTimerValue++;
    Tx_DelayCounter++;
}

void set_rs485_de_enable(void)
{
    /* порядок DE→RE̅ обязателен: промежуточное состояние DE=1/RE̅=0
     * безопасно, а DE=0/RE̅=1 дольше 500 нс = вход в shutdown */
    GPIO_SetBits(RS485_DE_GPIO_PORT, RS485_DE_GPIO_PIN);
    GPIO_SetBits(RS485_RE_GPIO_PORT, RS485_RE_GPIO_PIN);
}

void set_rs485_de_disable(void)
{
    /* порядок RE̅→DE: не проходим через DE=0/RE̅=1 */
    GPIO_ResetBits(RS485_RE_GPIO_PORT, RS485_RE_GPIO_PIN);
    GPIO_ResetBits(RS485_DE_GPIO_PORT, RS485_DE_GPIO_PIN);
}

/* Shutdown THVD2410: DE=0 + RE̅=1 > 500 нс → Icc < 1 мкА.
 * Вызывать из режима приёма (после set_rs485_de_disable). Приёмник
 * глух: вход в сон имеет смысл только по расписанию/команде */
void rs485ShutdownEnter(void)
{
    GPIO_ResetBits(RS485_DE_GPIO_PORT, RS485_DE_GPIO_PIN);
    GPIO_SetBits(RS485_RE_GPIO_PORT, RS485_RE_GPIO_PIN);
}

void rs485ShutdownExit(void)
{
    GPIO_ResetBits(RS485_RE_GPIO_PORT, RS485_RE_GPIO_PIN); /* сразу приём */
}

void USART2_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void USART2_IRQHandler(void)
{
    // receive interrupt
    if (USART_GetITStatus(USART2, USART_IT_RXNE) != RESET)
    {
        uint8_t rx_data = USART_ReceiveData(USART2);
        // IMPORTANT: RS485 echo protection.
        // While we ourselves are transmitting (Tx_Index < Tx_Buf_Size), we will see our own bytes on RX.
        // We ignore them so as not to break the logic for parsing incoming frames.
        if (Tx_Index >= Tx_Buf_Size)
        {
            ReceiveInterrupt(rx_data);
        }
    }
    // tranceive interrupt
    if (USART_GetITStatus(USART2, USART_IT_TXE) != RESET)
    {
        if (Tx_Index < Tx_Buf_Size)
        {
            // Put the next byte into the data register
            USART_SendData(USART2, Tx_Buf[Tx_Index++]);
        }
        else
        {
            // All bytes are loaded into the shift register.
            // Disable the TXE interrupt so it doesn't interfere.
            USART_ITConfig(USART2, USART_IT_TXE, DISABLE);
            // We enable the TC interrupt to catch the moment the last byte is completely released.
            USART_ITConfig(USART2, USART_IT_TC, ENABLE);
        }
    }
    // DE switching
    if (USART_GetITStatus(USART2, USART_IT_TC) != RESET)
    {
        // Reset the TC flag (reading SR could already reset it, but to be safe)
        USART_ClearITPendingBit(USART2, USART_IT_TC);
        // Disable TC interrupt
        USART_ITConfig(USART2, USART_IT_TC, DISABLE);
        // Switch RS485 to receive (DE = LOW)
        set_rs485_de_disable();
        // Clear the buffer size, signaling the end of the transfer
        Tx_Buf_Size = 0;
        Tx_Index = 0;
    }
}

/******************************************************************************/
