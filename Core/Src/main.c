/* Phoenix UGV application. Use the HSI clock from sensor bring-up. */
#include "main.h"
#include "gpio.h"
#include "i2c.h"
#include "phoenix_app.h"
#include "phoenix_telemetry.h"
#if PHOENIX_TELEMETRY_ENABLED
#include "usart.h"
#endif

void SystemClock_Config(void);

/* Independent watchdog: nominal five seconds with the 32 kHz LSI. */
static bool watchdog_init(void)
{
    IWDG->KR = 0xCCCCU;
    IWDG->KR = 0x5555U;
    IWDG->PR = 4U;       /* Divide LSI by 64. */
    IWDG->RLR = 2499U;
    const uint32_t start = HAL_GetTick();
    while (IWDG->SR != 0U)
    {
        if ((uint32_t)(HAL_GetTick() - start) >= 100U) return false;
    }
    IWDG->KR = 0xAAAAU;
    return true;
}

int main(void)
{
    if (HAL_Init() != HAL_OK) Error_Handler();
    SystemClock_Config();
    MX_GPIO_Init();
    MX_I2C1_Init();
#if PHOENIX_TELEMETRY_ENABLED
    MX_USART3_UART_Init();
#endif
    if (!watchdog_init()) Error_Handler();
    if (!phoenix_app_init()) Error_Handler();
    while (1)
    {
        phoenix_app_service();
        IWDG->KR = 0xAAAAU;
    }
}

void SystemClock_Config(void)
{
    RCC_OscInitTypeDef RCC_OscInitStruct = {0};
    RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

    if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1_BOOST) != HAL_OK)
        Error_Handler();

    RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
    RCC_OscInitStruct.HSIState = RCC_HSI_ON;
    RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
    RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
    RCC_OscInitStruct.PLL.PLLM = RCC_PLLM_DIV4;
    RCC_OscInitStruct.PLL.PLLN = 85;
    RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
    RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
    RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;

    if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
        Error_Handler();

    RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_SYSCLK |
                                  RCC_CLOCKTYPE_HCLK   |
                                  RCC_CLOCKTYPE_PCLK1  |
                                  RCC_CLOCKTYPE_PCLK2;

    RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
    RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
    RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

    if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
        Error_Handler();
}

/* ============================================================
 * ERROR HANDLER
 * ============================================================ */

void Error_Handler(void)
{
    if (__HAL_RCC_GPIOB_IS_CLK_ENABLED())
        GPIOB->BSRR = ((uint32_t)(GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2) << 16U);
    __disable_irq();

    while (1)
    {
        /* Fatal clock/peripheral initialization error. */
    }
}
