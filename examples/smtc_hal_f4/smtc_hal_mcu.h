/**
 * @file      smtc_hal_mcu.h
 *
 * @brief     MCU Hardware Abstraction Layer definition
 *
 * The Clear BSD License
 * Copyright Semtech Corporation 2025. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted (subject to the limitations in the disclaimer
 * below) provided that the following conditions are met:
 *     * Redistributions of source code must retain the above copyright
 *       notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above copyright
 *       notice, this list of conditions and the following disclaimer in the
 *       documentation and/or other materials provided with the distribution.
 *     * Neither the name of the Semtech corporation nor the
 *       names of its contributors may be used to endorse or promote products
 *       derived from this software without specific prior written permission.
 *
 * NO EXPRESS OR IMPLIED LICENSES TO ANY PARTY'S PATENT RIGHTS ARE GRANTED BY
 * THIS LICENSE. THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND
 * CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT
 * NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
 * PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL SEMTECH CORPORATION BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */
#ifndef __SMTC_HAL_MCU_H__
#define __SMTC_HAL_MCU_H__

#ifdef __cplusplus
extern "C" {
#endif

/*
 * -----------------------------------------------------------------------------
 * --- DEPENDENCIES ------------------------------------------------------------
 */

#include <stdint.h>   // C99 types
#include <stdbool.h>  // bool type

#include "smtc_hal_dbg_trace.h"

/*
 * -----------------------------------------------------------------------------
 * --- PUBLIC MACROS -----------------------------------------------------------
 */

/*!
 * Panic function for mcu issues
 */
#define mcu_panic( ... )                                    \
    do                                                      \
    {                                                       \
        SMTC_HAL_TRACE_ERROR( "mcu_panic:%s\n", __func__ ); \
        SMTC_HAL_TRACE_ERROR( "-> "__VA_ARGS__ );           \
        hal_mcu_reset( );                                   \
    } while( 0 );

/*!
 * No-op on MCU targets: soft reset is only needed on Linux where hal_mcu_reset()
 * cannot perform a real hardware reset.
 */
#define hal_mcu_set_reset_point( )

/*!
 * Begins critical section
 */
#define CRITICAL_SECTION_BEGIN( ) \
    uint32_t mask;                \
    hal_mcu_critical_section_begin( &mask )

/*!
 * Ends critical section
 */
#define CRITICAL_SECTION_END( ) hal_mcu_critical_section_end( &mask )
/*
 * -----------------------------------------------------------------------------
 * --- PUBLIC CONSTANTS --------------------------------------------------------
 */

/*!
 * NVIC priorities (STM32F411 port, 4 preemption bits, 0 = most urgent)
 *
 * - Radio DIO (EXTI) and the modem timer (TIM5) MUST share the same priority so that they
 *   never preempt each other (requirement of the USP porting guide).
 * - With FreeRTOS, every ISR that calls a "...FromISR" API (smtc_modem_hal_user_lbm_irq)
 *   must have a priority numerically >= configMAX_SYSCALL_INTERRUPT_PRIORITY (5 here).
 */
#ifndef HAL_IRQ_PRIO_MODEM
#define HAL_IRQ_PRIO_MODEM 6
#endif
#ifndef HAL_IRQ_PRIO_RTC_WAKEUP
#define HAL_IRQ_PRIO_RTC_WAKEUP 7
#endif

/*!
 * System clock (Black Pill: HSE 25 MHz -> PLL 96 MHz, 48 MHz available for USB)
 */
#define HAL_MCU_SYSCLK_HZ 96000000U

// 1: idle waits use STOP mode (default); 0: Sleep mode only (WFI, every clock keeps running)
#ifndef HAL_LOW_POWER_MODE
#define HAL_LOW_POWER_MODE 1
#endif

// STOP ends this long before the deadline / modem timer: time to restart HSE + PLL (measured: see README)
#ifndef HAL_STOP_WAKEUP_GUARD_MS
#define HAL_STOP_WAKEUP_GUARD_MS 3
#endif

// Shorter waits use Sleep mode: STOP would not save anything
#ifndef HAL_STOP_MIN_MS
#define HAL_STOP_MIN_MS 2
#endif

typedef struct hal_mcu_lp_stats_s
{
    uint32_t stop_count;      // STOP entries
    uint32_t stop_confirmed;  // wake-ups that found the core on HSI, i.e. STOP really happened
    uint32_t sleep_count;     // waits (or wait remainders) done in Sleep mode
    uint64_t stop_ticks;      // time spent in STOP (incl. clock restart), RTC ticks of 1/1024 s
    uint32_t max_restore_us;  // longest HSE + PLL restart after STOP
} hal_mcu_lp_stats_t;

/*
 * -----------------------------------------------------------------------------
 * --- PUBLIC TYPES ------------------------------------------------------------
 */

/*
 * -----------------------------------------------------------------------------
 * --- PUBLIC FUNCTIONS PROTOTYPES ---------------------------------------------
 */

/*!
 * Disable interrupts, begins critical section
 *
 * \param [IN] mask Pointer to a variable where to store the CPU IRQ mask
 */
void hal_mcu_critical_section_begin( uint32_t* mask );

/*!
 * Ends critical section
 *
 * \param [IN] mask Pointer to a variable where the CPU IRQ mask was stored
 */
void hal_mcu_critical_section_end( uint32_t* mask );

/*!
 * Disable all irq at mcu side
 */
void hal_mcu_disable_irq( void );

/*!
 * Enable all irq at mcu side
 */
void hal_mcu_enable_irq( void );

/*!
 * Initializes BSP used MCU
 */
void hal_mcu_init( void );

/*!
 * Reset mcu
 */
_Noreturn void hal_mcu_reset( void );

/*!
 * Blocking wait
 */
void hal_mcu_wait_us( const int32_t microseconds );

/*!
 * Sets the MCU in sleep mode for the given number of milliseconds.
 *
 * \param[IN] milliseconds Number of milliseconds to stay in sleep mode
 */
void hal_mcu_set_sleep_for_ms( const int32_t milliseconds );

/*!
 * @brief Wait in low power for at most `milliseconds`, returning early on any interrupt
 *
 * Must be called with interrupts masked (PRIMASK): a pending interrupt ends the wait and is served when the
 * caller unmasks. Uses STOP mode when the wait is long enough (see HAL_LOW_POWER_MODE), Sleep mode otherwise.
 * Used by hal_mcu_set_sleep_for_ms() and by the FreeRTOS tickless idle.
 */
void hal_mcu_low_power_wait_ms_masked( const uint32_t milliseconds );

/*!
 * @brief Low-power counters since boot (to check that STOP is really used, without a current meter)
 */
void hal_mcu_get_lp_stats( hal_mcu_lp_stats_t* stats );

/*!
 * Suspend low power process and avoid looping on it
 */
void hal_mcu_disable_low_power_wait( void );

/*!
 * Enable low power process
 */
void hal_mcu_enable_low_power_wait( void );

#ifdef __cplusplus
}
#endif

#endif  // __SMTC_HAL_MCU_H__

/* --- EOF ------------------------------------------------------------------ */
