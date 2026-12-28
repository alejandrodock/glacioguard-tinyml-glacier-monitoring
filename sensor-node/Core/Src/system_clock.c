/**
 ******************************************************************************
 * @file    system_clock.c
 * @brief   Árbol de relojes y modos de energía (Run 80 MHz <-> LP-Run 2 MHz
 *          <-> Stop 2 REAL con LPR=0 según RM0394 §5.3).
 ******************************************************************************
 */
#include "system_clock.h"
#include "power_manager.h"

static GG_ClockProfile_t s_profile = GG_CLK_UNKNOWN;
static bool              s_lse_ok  = false;

bool Clock_InitLSE(void)
{
    RCC_OscInitTypeDef osc = {0};

    __HAL_RCC_PWR_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();

    __HAL_RCC_LSEDRIVE_CONFIG(RCC_LSEDRIVE_MEDIUMLOW);

    osc.OscillatorType = RCC_OSCILLATORTYPE_LSE;
    osc.LSEState       = RCC_LSE_ON;
    osc.PLL.PLLState   = RCC_PLL_NONE;

    if (HAL_RCC_OscConfig(&osc) == HAL_OK) {
        s_lse_ok = true;
        osc.OscillatorType = RCC_OSCILLATORTYPE_LSI;
        osc.LSIState       = RCC_LSI_OFF;
        osc.LSEState       = RCC_LSE_ON;
        (void)HAL_RCC_OscConfig(&osc);
        return true;
    }

    s_lse_ok = false;
    osc.OscillatorType = RCC_OSCILLATORTYPE_LSI;
    osc.LSIState       = RCC_LSI_ON;
    osc.PLL.PLLState   = RCC_PLL_NONE;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        Error_Handler();
    }
    return false;
}

bool Clock_IsLSEActive(void)
{
    return s_lse_ok;
}

uint32_t Clock_GetRTCClockHz(void)
{
    return s_lse_ok ? LSE_VALUE : LSI_VALUE;
}

GG_ClockProfile_t Clock_GetProfile(void)
{
    return s_profile;
}

HAL_StatusTypeDef SystemClock_Config_80MHz(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    if (__HAL_RCC_GET_SYSCLK_SOURCE() == RCC_SYSCLKSOURCE_STATUS_PLLCLK) {
        s_profile = GG_CLK_RUN_80MHZ;
        return HAL_OK;
    }

    if (READ_BIT(PWR->CR1, PWR_CR1_LPR) != 0U) {
        if (HAL_PWREx_DisableLowPowerRunMode() != HAL_OK) {
            return HAL_ERROR;
        }
    }
    if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1) != HAL_OK) {
        return HAL_ERROR;
    }

    osc.OscillatorType      = RCC_OSCILLATORTYPE_MSI;
    osc.MSIState            = RCC_MSI_ON;
    osc.MSICalibrationValue = RCC_MSICALIBRATION_DEFAULT;
    osc.MSIClockRange       = RCC_MSIRANGE_6;
    osc.PLL.PLLState        = RCC_PLL_ON;
    osc.PLL.PLLSource       = RCC_PLLSOURCE_MSI;
    osc.PLL.PLLM            = 1;
    osc.PLL.PLLN            = 40;
    osc.PLL.PLLP            = RCC_PLLP_DIV7;
    osc.PLL.PLLQ            = RCC_PLLQ_DIV2;
    osc.PLL.PLLR            = RCC_PLLR_DIV2;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        return HAL_ERROR;
    }

    clk.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                         RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV1;
    clk.APB2CLKDivider = RCC_HCLK_DIV1;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_4) != HAL_OK) {
        return HAL_ERROR;
    }

    if (s_lse_ok) {
        HAL_RCCEx_EnableMSIPLLMode();
    }

    s_profile = GG_CLK_RUN_80MHZ;
    return HAL_OK;
}

HAL_StatusTypeDef SystemClock_Config_2MHz_LP(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    clk.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                         RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_MSI;
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV1;
    clk.APB2CLKDivider = RCC_HCLK_DIV1;

    if (__HAL_RCC_GET_SYSCLK_SOURCE() == RCC_SYSCLKSOURCE_STATUS_PLLCLK) {
        if (HAL_RCC_ClockConfig(&clk, __HAL_FLASH_GET_LATENCY()) != HAL_OK) {
            return HAL_ERROR;
        }
    }

    osc.OscillatorType      = RCC_OSCILLATORTYPE_MSI;
    osc.MSIState            = RCC_MSI_ON;
    osc.MSICalibrationValue = RCC_MSICALIBRATION_DEFAULT;
    osc.MSIClockRange       = RCC_MSIRANGE_5;
    osc.PLL.PLLState        = RCC_PLL_OFF;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        return HAL_ERROR;
    }

    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_0) != HAL_OK) {
        return HAL_ERROR;
    }

    if (READ_BIT(PWR->CR1, PWR_CR1_LPR) == 0U) {
        if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE2) != HAL_OK) {
            return HAL_ERROR;
        }
        HAL_PWREx_EnableLowPowerRunMode();
    }

    if (s_lse_ok) {
        HAL_RCCEx_EnableMSIPLLMode();
    }

    s_profile = GG_CLK_LPRUN_2MHZ;
    return HAL_OK;
}

/* ========================================================================== */
/*  Stop 2 REAL con despertar por RTC (limpia PWR_CR1.LPR antes de WFI)       */
/* ========================================================================== */
static void stop2_sleep_until_rtc(void)
{
    if (s_profile != GG_CLK_LPRUN_2MHZ) {
        if (SystemClock_Config_2MHz_LP() != HAL_OK) {
            Error_Handler();
        }
    }

    /* RM0394 §5.3 / HAL_PWREx_EnterSTOP2Mode: LPR debe ser 0 antes de entrar
     * a Stop 2; de lo contrario el MCU entra en Stop 1 con LPR. */
    if (READ_BIT(PWR->CR1, PWR_CR1_LPR) != 0U) {
        if (HAL_PWREx_DisableLowPowerRunMode() != HAL_OK) {
            Error_Handler();
        }
    }

    __HAL_RCC_WAKEUPSTOP_CLK_CONFIG(RCC_STOP_WAKEUPCLOCK_MSI);

    for (;;) {
        __disable_irq();
        if (Power_RTC_WakeupFired()) {
            __enable_irq();
            break;
        }
        HAL_SuspendTick();
        HAL_PWREx_EnterSTOP2Mode(PWR_STOPENTRY_WFI);
        __enable_irq();
        HAL_ResumeTick();
    }

    Power_RTC_DisarmWakeup();

    /* Restaurar perfil operativo LP-Run 2 MHz (MSI + VOS2 + LPR=1). */
    if (SystemClock_Config_2MHz_LP() != HAL_OK) {
        Error_Handler();
    }
}

void Enter_Stop2_Mode(uint32_t seconds)
{
    uint32_t wuclk;
    uint32_t counter;

    if (seconds == 0U)       { seconds = 1U; }
    if (seconds > 131072U)   { seconds = 131072U; }

    if (seconds <= 65536U) {
        wuclk   = RTC_WAKEUPCLOCK_CK_SPRE_16BITS;
        counter = seconds - 1U;
    } else {
        wuclk   = RTC_WAKEUPCLOCK_CK_SPRE_17BITS;
        counter = seconds - 1U - 65536U;
    }

    Power_RTC_ArmWakeup(counter, wuclk);
    stop2_sleep_until_rtc();
}

void Enter_Stop2_Mode_ms(uint32_t milliseconds)
{
    const uint32_t tick_hz = Clock_GetRTCClockHz() / 16U;
    uint32_t ticks;

    if (milliseconds == 0U)     { milliseconds = 1U; }
    if (milliseconds > 32000U)  { milliseconds = 32000U; }

    ticks = (milliseconds * tick_hz + 999U) / 1000U;
    if (ticks == 0U)            { ticks = 1U; }
    if (ticks > 65536U)         { ticks = 65536U; }

    Power_RTC_ArmWakeup(ticks - 1U, RTC_WAKEUPCLOCK_RTCCLK_DIV16);
    stop2_sleep_until_rtc();
}
