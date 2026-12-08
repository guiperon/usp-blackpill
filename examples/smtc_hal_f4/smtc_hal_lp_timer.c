/*!
 * @file      smtc_hal_lp_timer.c
 *
 * @brief     "Low power" timer HAL - STM32F411 (Black Pill) port.
 *
 * The STM32F411 has no LPTIM.
 *   - HAL_LP_TIMER_ID_1 (modem timer): RTC Alarm A, see hal_rtc_alarm_start_ms() in smtc_hal_rtc.c.
 *     The RTC runs on the LSE and keeps running in STOP mode, so the modem timer wakes the MCU from STOP.
 *     Resolution 1/1024 s: measured with the RTC time base (smtc_modem_hal_get_time_in_ms), the callback runs
 *     between +0 and +1 ms after the requested delay.
 *   - HAL_LP_TIMER_ID_2 (only used by SX127x): 32-bit TIM2 at 10 kHz (100 us/tick), one-pulse.
 *     TIM2 stops in STOP mode: hal_mcu_*() do not enter STOP while it is running.
 *
 * The Clear BSD License
 * Copyright Semtech Corporation 2021. All rights reserved.
 */

#include <stdint.h>
#include <stdbool.h>

#include "smtc_hal_lp_timer.h"
#include "smtc_hal_mcu.h"
#include "smtc_hal_rtc.h"
#include "stm32f4xx_hal.h"

/*
 * -----------------------------------------------------------------------------
 * --- PRIVATE CONSTANTS -------------------------------------------------------
 */

#define HAL_LP_TIMER_NB 2
#define LP_TIMER_TICK_HZ 10000U  // 100 us per tick

/*
 * -----------------------------------------------------------------------------
 * --- PRIVATE VARIABLES -------------------------------------------------------
 */

static TIM_TypeDef* const lp_tim_instance[HAL_LP_TIMER_NB] = { NULL, TIM2 };  // ID_1 = RTC Alarm A
static const IRQn_Type    lp_tim_irqn[HAL_LP_TIMER_NB]     = { RTC_Alarm_IRQn, TIM2_IRQn };

static hal_lp_timer_irq_t lp_tim_irq[HAL_LP_TIMER_NB] = {
    { .context = NULL, .callback = NULL },
    { .context = NULL, .callback = NULL },
};

/*
 * -----------------------------------------------------------------------------
 * --- PRIVATE FUNCTIONS -------------------------------------------------------
 */

static uint32_t lp_timer_input_clock_hz( void )
{
    // On STM32F4, timer clock = PCLK1 if APB1 prescaler is 1, otherwise 2 x PCLK1
    const uint32_t pclk1 = HAL_RCC_GetPCLK1Freq( );
    return ( ( RCC->CFGR & RCC_CFGR_PPRE1 ) == RCC_CFGR_PPRE1_DIV1 ) ? pclk1 : ( 2U * pclk1 );
}

static void lp_timer_1_alarm_callback( void )
{
    if( lp_tim_irq[HAL_LP_TIMER_ID_1].callback != NULL )
    {
        lp_tim_irq[HAL_LP_TIMER_ID_1].callback( lp_tim_irq[HAL_LP_TIMER_ID_1].context );
    }
}

static void lp_timer_irq_handler( hal_lp_timer_id_t id )
{
    TIM_TypeDef* tim = lp_tim_instance[id];

    if( ( tim->SR & TIM_SR_UIF ) != 0 )
    {
        tim->SR = ~TIM_SR_UIF;  // rc_w0: clear only UIF
        tim->CR1 &= ~TIM_CR1_CEN;
        tim->DIER &= ~TIM_DIER_UIE;

        if( lp_tim_irq[id].callback != NULL )
        {
            lp_tim_irq[id].callback( lp_tim_irq[id].context );
        }
    }
}

/*
 * -----------------------------------------------------------------------------
 * --- PUBLIC FUNCTIONS DEFINITION ---------------------------------------------
 */

void hal_lp_timer_init( hal_lp_timer_id_t id )
{
    lp_tim_irq[id] = ( hal_lp_timer_irq_t ) { .context = NULL, .callback = NULL };

    if( id == HAL_LP_TIMER_ID_1 )
    {
        return;  // RTC Alarm A: EXTI/NVIC are set up by hal_rtc_init()
    }

    TIM_TypeDef* tim = lp_tim_instance[id];
    __HAL_RCC_TIM2_CLK_ENABLE( );

    tim->CR1  = TIM_CR1_OPM | TIM_CR1_URS;  // one-pulse, update IRQ only on overflow (not on UG)
    tim->DIER = 0;
    tim->PSC  = ( lp_timer_input_clock_hz( ) / LP_TIMER_TICK_HZ ) - 1U;
    tim->ARR  = 0xFFFFFFFFU;
    tim->EGR  = TIM_EGR_UG;  // load PSC now (URS set: no interrupt)
    tim->SR   = 0;

    HAL_NVIC_SetPriority( lp_tim_irqn[id], HAL_IRQ_PRIO_MODEM, 0 );
    HAL_NVIC_EnableIRQ( lp_tim_irqn[id] );
}

void hal_lp_timer_start( hal_lp_timer_id_t id, const uint32_t milliseconds, const hal_lp_timer_irq_t* tmr_irq )
{
    if( id == HAL_LP_TIMER_ID_1 )
    {
        hal_rtc_alarm_stop( );  // no stale callback with the new context
        lp_tim_irq[id] = *tmr_irq;
        hal_rtc_alarm_start_ms( milliseconds, lp_timer_1_alarm_callback );
        return;
    }

    TIM_TypeDef* tim = lp_tim_instance[id];

    uint64_t ticks = ( ( uint64_t ) milliseconds * LP_TIMER_TICK_HZ ) / 1000U;
    if( ticks == 0 )
    {
        ticks = 1;
    }
    if( ticks > 0xFFFFFFFFULL )
    {
        ticks = 0xFFFFFFFFULL;
    }

    tim->CR1 &= ~TIM_CR1_CEN;
    lp_tim_irq[id] = *tmr_irq;

    tim->ARR  = ( uint32_t ) ticks - 1U;  // update event when CNT goes ARR -> 0, i.e. after `ticks` ticks
    tim->CNT  = 0;
    tim->EGR  = TIM_EGR_UG;  // reload shadow registers (no IRQ thanks to URS)
    tim->SR   = ~TIM_SR_UIF;
    tim->DIER = TIM_DIER_UIE;
    tim->CR1 |= TIM_CR1_CEN;
}

void hal_lp_timer_stop( hal_lp_timer_id_t id )
{
    if( id == HAL_LP_TIMER_ID_1 )
    {
        hal_rtc_alarm_stop( );
        return;
    }

    TIM_TypeDef* tim = lp_tim_instance[id];

    tim->CR1 &= ~TIM_CR1_CEN;
    tim->DIER &= ~TIM_DIER_UIE;
    tim->SR = ~TIM_SR_UIF;
}

int32_t hal_lp_timer_get_remaining_ms( hal_lp_timer_id_t id )
{
    if( id == HAL_LP_TIMER_ID_1 )
    {
        return hal_rtc_alarm_get_remaining_ms( );
    }
    return ( ( lp_tim_instance[id]->CR1 & TIM_CR1_CEN ) != 0 ) ? 0 : -1;  // TIM2: "running" is enough here
}

void hal_lp_timer_irq_enable( hal_lp_timer_id_t id )
{
    HAL_NVIC_EnableIRQ( lp_tim_irqn[id] );
}

void hal_lp_timer_irq_disable( hal_lp_timer_id_t id )
{
    HAL_NVIC_DisableIRQ( lp_tim_irqn[id] );
}

void TIM2_IRQHandler( void )
{
    lp_timer_irq_handler( HAL_LP_TIMER_ID_2 );
}
