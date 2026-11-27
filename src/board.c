#include "board.h"

void OPA2_Init(void)
{
    OPA_Unlock();

    GPIO_InitTypeDef GPIO_InitStructure = {0};
    OPA_InitTypeDef OPA_InitStructure = {0};

    RCC_PB2PeriphClockCmd(RCC_PB2Periph_GPIOD, ENABLE);
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_3;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AIN;
    GPIO_Init(GPIOD, &GPIO_InitStructure);

    OPA_InitStructure.PSEL = CHP2;
    OPA_InitStructure.NSEL = CHN_PGA_32xIN;
    OPA_InitStructure.Mode = OUT_IO_OUT0;
    OPA_InitStructure.FB = FB_ON;

    OPA_InitStructure.OPA_HS = HS_OFF;

    OPA_Init(&OPA_InitStructure);

    OPA_Cmd(ENABLE);
}

/* Инициализация GPIO на SPL. Все пины — выходы push-pull:
 * PD0, PD2 (LED2), PD3 (LED1), PC4 (GEN_OUT).
 * Прежняя регистровая версия для справки/отката — BoardGpioInit_REG,
 * в прошивку не линкуется. */
void BoardGpioInit(void)
{
    GPIO_InitTypeDef GPIO_InitStructure = {0};

    RCC_PB2PeriphClockCmd(RCC_PB2Periph_GPIOC, ENABLE);
    RCC_PB2PeriphClockCmd(RCC_PB2Periph_GPIOD, ENABLE);

    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_30MHz;

    GPIO_InitStructure.GPIO_Pin = LED1_GPIO_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(LED1_GPIO_PORT, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin = LED2_GPIO_PIN;
    GPIO_Init(LED2_GPIO_PORT, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_0;
    GPIO_Init(GPIOD, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin = GEN_OUT_PIN;
    GPIO_Init(GEN_OUT_PORT, &GPIO_InitStructure);
}

/* Прежняя регистровая реализация — для справки/отката, не линкуется. */
void BoardGpioInit_REG(void)
{
    RCC->PB2PCENR |= RCC_PB2Periph_GPIOC | RCC_PB2Periph_GPIOD;

    GPIOD->CFGLR = (GPIOD->CFGLR & ~((uint32_t)0xFu << 0 | (uint32_t)0xFu << 8 | (uint32_t)0xFu << 12)) | (0x3u << 0) | (0x3u << 8) | (0x3u << 12);
    GPIOC->CFGLR = (GPIOC->CFGLR & ~((uint32_t)0xFu << 16)) | (0x3u << 16);
}
