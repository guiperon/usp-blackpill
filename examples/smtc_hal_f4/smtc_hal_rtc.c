/**
 * @file      smtc_hal_rtc.c
 *
 * @brief     RTC Hardware Abstraction Layer implementation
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

/*
 * -----------------------------------------------------------------------------
 * --- DEPENDENCIES ------------------------------------------------------------
 */

#include <time.h>
#include "smtc_hal_rtc.h"

#include "stm32f4xx_hal.h"
#include "smtc_hal_mcu.h"

/*
 * -----------------------------------------------------------------------------
 * --- PRIVATE MACROS-----------------------------------------------------------
 */

/*!
 * Calculates ceiling( X / N )
 */
#define DIVC( X, N ) ( ( ( X ) + ( N ) - 1 ) / ( N ) )

/*
 * -----------------------------------------------------------------------------
 * --- PRIVATE CONSTANTS -------------------------------------------------------
 */

/* clang-format off */

// sub-second number of bits
#define N_PREDIV_S                     10U

// Synchronous prediv
#define PREDIV_S                       ( ( 1U << N_PREDIV_S ) - 1U )

// Asynchronous prediv
#define PREDIV_A                       ( ( 1U << ( 15U - N_PREDIV_S ) ) - 1U )

// Sub-second mask definition
#define ALARM_SUBSECOND_MASK           ( N_PREDIV_S << RTC_ALRMASSR_MASKSS_Pos )

// RTC Time base in us
#define USEC_NUMBER                    1000000U
#define MSEC_NUMBER                    ( USEC_NUMBER / 1000 )

#define COMMON_FACTOR                  3U
#define CONV_NUMER                     ( MSEC_NUMBER >> COMMON_FACTOR )
#define CONV_DENOM                     ( 1U << ( N_PREDIV_S - COMMON_FACTOR ) )

/*!
 * Days, Hours, Minutes and seconds
 */
#define DAYS_IN_LEAP_YEAR              ( ( uint32_t ) 366U )
#define DAYS_IN_YEAR                   ( ( uint32_t ) 365U )
#define SECONDS_IN_1DAY                ( ( uint32_t ) 86400U )
#define SECONDS_IN_1HOUR               ( ( uint32_t ) 3600U )
#define SECONDS_IN_1MINUTE             ( ( uint32_t ) 60U )
#define MINUTES_IN_1HOUR               ( ( uint32_t ) 60U )
#define HOURS_IN_1DAY                  ( ( uint32_t ) 24U )

/*!
 * Correction factors
 */
#define DAYS_IN_MONTH_CORRECTION_NORM  ( ( uint32_t ) 0x99AAA0 )
#define DAYS_IN_MONTH_CORRECTION_LEAP  ( ( uint32_t ) 0x445550 )

/* clang-format on */

/*
 * -----------------------------------------------------------------------------
 * --- PRIVATE TYPES -----------------------------------------------------------
 */

/*
 * -----------------------------------------------------------------------------
 * --- PRIVATE VARIABLES -------------------------------------------------------
 */

static RTC_HandleTypeDef hal_rtc_handle;
static uint32_t          offset_to_test_wrapping = 0;
/*
 * -----------------------------------------------------------------------------
 * --- PRIVATE FUNCTIONS DECLARATION -------------------------------------------
 */

/*!
 * Converts time in ms to time in wake up timer ticks
 * Assuming WUCKSEL[2:0] = 000: RTCCLK/16 clock is selected
 *
 * \param[IN] milliseconds Time in milliseconds
 * \retval ticks Time in wake up timer ticks
 */
static uint32_t rtc_ms_2_wakeup_timer_tick( const uint32_t milliseconds );

/*!
 * Converts time in ticks to time in 100 us
 *
 * \param[IN] ticks Time in timer ticks
 * \retval milliseconds Time in 100 us
 */
static uint32_t rtc_tick_2_100us( const uint32_t tick );

/*!
 * Get the elapsed time in seconds and milliseconds since RTC initialization
 *
 * \param [OUT] milliseconds Number of milliseconds elapsed since RTC
 *                           initialization
 * \retval seconds           Number of seconds elapsed since RTC initialization
 */
static uint32_t rtc_get_calendar_time( uint16_t* milliseconds );

/*!
 * Get current full resolution RTC timestamp in ticks
 *
 * \retval timestamp_in_ticks Current timestamp in ticks
 */
static uint64_t rtc_get_timestamp_in_ticks( void );

/*!
 * Get current offset
 *
 *
 */
static uint32_t rtc_get_offset_to_test_wrapping( void );
/*
 * -----------------------------------------------------------------------------
 * --- PUBLIC FUNCTIONS DEFINITION ---------------------------------------------
 */

void hal_rtc_init( void )
{
    RTC_TimeTypeDef time;
    RTC_DateTypeDef date;

    hal_rtc_handle.Instance            = RTC;
    hal_rtc_handle.Init.HourFormat     = RTC_HOURFORMAT_24;
    hal_rtc_handle.Init.AsynchPrediv   = PREDIV_A;
    hal_rtc_handle.Init.SynchPrediv    = PREDIV_S;
    hal_rtc_handle.Init.OutPut         = RTC_OUTPUT_DISABLE;
    hal_rtc_handle.Init.OutPutPolarity = RTC_OUTPUT_POLARITY_HIGH;
    hal_rtc_handle.Init.OutPutType     = RTC_OUTPUT_TYPE_OPENDRAIN;

    if( HAL_RTC_Init( &hal_rtc_handle ) != HAL_OK )
    {
        mcu_panic( );
    }

    // Initialize RTC counter to 0
    date.Year    = 0;
    date.Month   = RTC_MONTH_JANUARY;
    date.Date    = 1;
    date.WeekDay = RTC_WEEKDAY_MONDAY;
    HAL_RTC_SetDate( &hal_rtc_handle, &date, RTC_FORMAT_BIN );

    /*at 0:0:0*/
    time.Hours          = 0;
    time.Minutes        = 0;
    time.Seconds        = 0;
    time.SubSeconds     = 0;
    time.TimeFormat     = 0;
    time.StoreOperation = RTC_DAYLIGHTSAVING_NONE;
    time.DayLightSaving = RTC_STOREOPERATION_RESET;
    HAL_RTC_SetTime( &hal_rtc_handle, &time, RTC_FORMAT_BIN );

    // Enable Direct Read of the calendar registers (not through Shadow
    // registers)
    HAL_RTCEx_EnableBypassShadow( &hal_rtc_handle );
}

uint32_t hal_rtc_get_time_s( void )
{
    uint16_t milliseconds = 0;
    return rtc_get_calendar_time( &milliseconds );
}

uint32_t hal_rtc_get_time_ms( void )
{
    uint32_t seconds             = 0;
    uint16_t milliseconds_div_10 = 0;

    seconds = rtc_get_calendar_time( &milliseconds_div_10 );

    return seconds * 1000 + ( milliseconds_div_10 / 10 );
}

void hal_rtc_wakeup_timer_set_ms( const int32_t milliseconds )
{
    uint32_t delay_ms_2_tick = rtc_ms_2_wakeup_timer_tick( ( milliseconds > 0 ) ? milliseconds : 1 );

    // Critical section: the Alarm A ISR also unlocks/relocks the RTC write protection (RTC_WPR); it must not run
    // in the middle of the HAL sequence.
    CRITICAL_SECTION_BEGIN( );
    HAL_RTCEx_DeactivateWakeUpTimer( &hal_rtc_handle );
    HAL_RTCEx_SetWakeUpTimer_IT( &hal_rtc_handle, delay_ms_2_tick, RTC_WAKEUPCLOCK_RTCCLK_DIV16 );
    CRITICAL_SECTION_END( );
}

void hal_rtc_wakeup_timer_stop( void )
{
    CRITICAL_SECTION_BEGIN( );
    HAL_RTCEx_DeactivateWakeUpTimer( &hal_rtc_handle );
    CRITICAL_SECTION_END( );
}

bool hal_rtc_wakeup_timer_clear_flag( void )
{
    const bool was_set = ( RTC->ISR & RTC_ISR_WUTF ) != 0;

    RTC->ISR = ( ~( RTC_ISR_WUTF | RTC_ISR_INIT ) ) | ( RTC->ISR & RTC_ISR_INIT );
    EXTI->PR = EXTI_PR_PR22;
    NVIC_ClearPendingIRQ( RTC_WKUP_IRQn );
    return was_set;
}

uint64_t hal_rtc_get_ticks( void )
{
    return rtc_get_timestamp_in_ticks( );  // raw time base, without the test wrapping offset
}

/*
 * --- Alarm A: modem timer (HAL_LP_TIMER_ID_1) --------------------------------
 *
 * The F411 has no LPTIM and TIM5 stops in STOP mode, so the modem timer uses RTC Alarm A (LSE, keeps running in
 * STOP). Resolution: 1 RTC tick = 1/1024 s. The alarm compares time-of-day + sub-seconds (date masked), so a long
 * delay is split into segments of at most 12 h; the ISR re-arms until the target time is reached.
 * Registers are written directly (no HAL lock): start/stop may be called from task context or from an ISR.
 */

#define RTC_TICKS_PER_DAY ( ( uint64_t ) SECONDS_IN_1DAY << N_PREDIV_S )
// Longest single alarm segment (< 24 h because the date is masked). Overridable only to test the re-arm path quickly.
#ifndef RTC_ALARM_MAX_SEGMENT_S
#define RTC_ALARM_MAX_SEGMENT_S ( 12U * SECONDS_IN_1HOUR )
#endif
#define RTC_ALARM_MAX_SEGMENT_TICKS ( ( uint64_t ) ( RTC_ALARM_MAX_SEGMENT_S ) << N_PREDIV_S )

static void ( *rtc_alarm_callback )( void ) = NULL;
static volatile bool rtc_alarm_armed        = false;
static uint64_t      rtc_alarm_target       = 0;

static inline uint32_t rtc_bcd( const uint32_t value )
{
    return ( ( value / 10U ) << 4 ) | ( value % 10U );
}

static inline void rtc_alarm_clear_flags( void )
{
    RTC->ISR = ( ~( RTC_ISR_ALRAF | RTC_ISR_INIT ) ) | ( RTC->ISR & RTC_ISR_INIT );
    EXTI->PR = EXTI_PR_PR17;
}

static void rtc_alarm_disable( void )
{
    RTC->WPR = 0xCA;
    RTC->WPR = 0x53;
    RTC->CR &= ~( RTC_CR_ALRAE | RTC_CR_ALRAIE );
    RTC->WPR = 0xFF;
    rtc_alarm_clear_flags( );
    NVIC_ClearPendingIRQ( RTC_Alarm_IRQn );
}

// Program Alarm A for `at` (absolute RTC ticks). Must be called with interrupts masked.
static void rtc_alarm_program( const uint64_t at )
{
    const uint32_t tod = ( uint32_t ) ( at % RTC_TICKS_PER_DAY );
    const uint32_t sec = tod >> N_PREDIV_S;
    const uint32_t ss  = PREDIV_S - ( tod & PREDIV_S );  // SSR counts down

    RTC->WPR = 0xCA;
    RTC->WPR = 0x53;
    RTC->CR &= ~( RTC_CR_ALRAE | RTC_CR_ALRAIE );
    while( ( RTC->ISR & RTC_ISR_ALRAWF ) == 0 )
    {
    }
    RTC->ALRMAR = RTC_ALRMAR_MSK4 | ( rtc_bcd( sec / SECONDS_IN_1HOUR ) << RTC_ALRMAR_HU_Pos ) |
                  ( rtc_bcd( ( sec / SECONDS_IN_1MINUTE ) % MINUTES_IN_1HOUR ) << RTC_ALRMAR_MNU_Pos ) |
                  ( rtc_bcd( sec % SECONDS_IN_1MINUTE ) << RTC_ALRMAR_SU_Pos );
    RTC->ALRMASSR = ALARM_SUBSECOND_MASK | ss;
    rtc_alarm_clear_flags( );
    RTC->CR |= RTC_CR_ALRAE | RTC_CR_ALRAIE;
    RTC->WPR = 0xFF;

    // The comparator misses a match that is less than 2 ticks away when the alarm is enabled (bench, 2026-12-08:
    // 3-5 of 1000 timers of 1-3 ms were lost - postponed by 24 h - each time the target was 1 tick away).
    // In that case (only 1-2 ms timers, or a tick boundary falling during programming) wait for `at` - at most one
    // tick, ~1 ms - and raise the IRQ by software: never early, never lost. A hardware match on top of it is
    // harmless: the ISR disarms the alarm on the first run.
    if( rtc_get_timestamp_in_ticks( ) + 1U >= at )
    {
        while( rtc_get_timestamp_in_ticks( ) < at )
        {
        }
        NVIC_SetPendingIRQ( RTC_Alarm_IRQn );
    }
}

static void rtc_alarm_arm_next_segment( const uint64_t now )
{
    const uint64_t remaining = rtc_alarm_target - now;
    const uint64_t segment   = ( remaining > RTC_ALARM_MAX_SEGMENT_TICKS ) ? RTC_ALARM_MAX_SEGMENT_TICKS : remaining;
    rtc_alarm_program( now + segment );
}

void hal_rtc_alarm_start_ms( const uint32_t milliseconds, void ( *callback )( void ) )
{
    // Round up to whole ticks: measured with this same RTC time base, the callback never runs early and runs
    // at most one tick (< 1 ms) late.
    uint64_t delay_ticks = ( ( ( uint64_t ) milliseconds << N_PREDIV_S ) + MSEC_NUMBER - 1U ) / MSEC_NUMBER;
    if( delay_ticks == 0 )
    {
        delay_ticks = 1;
    }

    CRITICAL_SECTION_BEGIN( );
    const uint64_t now = rtc_get_timestamp_in_ticks( );
    rtc_alarm_callback = callback;
    rtc_alarm_target   = now + delay_ticks;
    rtc_alarm_armed    = true;
    rtc_alarm_arm_next_segment( now );
    CRITICAL_SECTION_END( );
}

void hal_rtc_alarm_stop( void )
{
    CRITICAL_SECTION_BEGIN( );
    rtc_alarm_armed = false;
    rtc_alarm_disable( );
    CRITICAL_SECTION_END( );
}

int32_t hal_rtc_alarm_get_remaining_ms( void )
{
    int32_t remaining_ms = -1;

    CRITICAL_SECTION_BEGIN( );
    if( rtc_alarm_armed )
    {
        const uint64_t now = rtc_get_timestamp_in_ticks( );
        remaining_ms       = ( now >= rtc_alarm_target )
                                 ? 0
                                 : ( int32_t ) ( ( ( rtc_alarm_target - now ) * MSEC_NUMBER ) >> N_PREDIV_S );
    }
    CRITICAL_SECTION_END( );
    return remaining_ms;
}

void hal_rtc_alarm_irq_enable( void )
{
    HAL_NVIC_EnableIRQ( RTC_Alarm_IRQn );
}

void hal_rtc_alarm_irq_disable( void )
{
    HAL_NVIC_DisableIRQ( RTC_Alarm_IRQn );
}

void RTC_Alarm_IRQHandler( void )
{
    rtc_alarm_clear_flags( );

    if( !rtc_alarm_armed )
    {
        return;  // stale match (stopped timer, or the same time-of-day on a later day)
    }

    const uint64_t now = rtc_get_timestamp_in_ticks( );
    if( now < rtc_alarm_target )
    {
        rtc_alarm_arm_next_segment( now );  // long delay: next 12 h segment
        return;
    }

    rtc_alarm_armed = false;
    rtc_alarm_disable( );
    if( rtc_alarm_callback != NULL )
    {
        rtc_alarm_callback( );
    }
}
void hal_rtc_set_offset_to_test_wrapping( uint32_t offset )
{
    offset_to_test_wrapping = offset;
}

/*
 * -----------------------------------------------------------------------------
 * --- PRIVATE FUNCTIONS DEFINITION --------------------------------------------
 */

static uint32_t rtc_tick_2_100us( const uint32_t tick )
{
    uint32_t seconds    = tick >> N_PREDIV_S;
    uint32_t local_tick = tick & PREDIV_S;

    return ( uint32_t ) ( ( seconds * 10000 ) + ( ( local_tick * 10000 ) >> N_PREDIV_S ) );
}

static uint32_t rtc_ms_2_wakeup_timer_tick( const uint32_t milliseconds )
{
    uint32_t nb_tick = 0;
    // Compute is done for LSE @ 32.768kHz
    // Assuming that RTC_WAKEUPCLOCK_RTCCLK_DIV16 is used => tick is 488.281µs
    nb_tick = milliseconds * 2 + ( ( 6 * milliseconds ) >> 7 );
    return nb_tick;
}

static uint32_t rtc_get_calendar_time( uint16_t* milliseconds_div_10 )
{
    uint32_t ticks;

    uint64_t timestamp_in_ticks = rtc_get_timestamp_in_ticks( ) +
                                  ( uint64_t ) ( ( ( uint64_t ) rtc_get_offset_to_test_wrapping( ) ) << N_PREDIV_S );

    uint32_t seconds = ( uint32_t ) ( timestamp_in_ticks >> N_PREDIV_S );

    ticks = ( uint32_t ) timestamp_in_ticks & PREDIV_S;

    *milliseconds_div_10 = rtc_tick_2_100us( ticks );

    return seconds;
}

static uint64_t rtc_get_timestamp_in_ticks( void )
{
    uint64_t timestamp_in_ticks = 0;
    uint32_t correction;
    uint32_t seconds;

    RTC_TimeTypeDef time;
    RTC_DateTypeDef date;

    // Make sure it is correct due to asynchronous nature of RTC
    volatile uint32_t ssr;

    do
    {
        ssr = RTC->SSR;
        HAL_RTC_GetDate( &hal_rtc_handle, &date, RTC_FORMAT_BIN );
        HAL_RTC_GetTime( &hal_rtc_handle, &time, RTC_FORMAT_BIN );
    } while( ssr != RTC->SSR );

    // Calculate amount of elapsed days since 01/01/2000
    seconds = DIVC( ( DAYS_IN_YEAR * 3 + DAYS_IN_LEAP_YEAR ) * date.Year, 4 );

    correction = ( ( date.Year % 4 ) == 0 ) ? DAYS_IN_MONTH_CORRECTION_LEAP : DAYS_IN_MONTH_CORRECTION_NORM;

    seconds +=
        ( DIVC( ( date.Month - 1 ) * ( 30 + 31 ), 2 ) - ( ( ( correction >> ( ( date.Month - 1 ) * 2 ) ) & 0x03 ) ) );

    seconds += ( date.Date - 1 );

    // Convert from days to seconds
    seconds *= SECONDS_IN_1DAY;

    seconds += ( ( uint32_t ) time.Seconds + ( ( uint32_t ) time.Minutes * SECONDS_IN_1MINUTE ) +
                 ( ( uint32_t ) time.Hours * SECONDS_IN_1HOUR ) );

    timestamp_in_ticks = ( ( ( uint64_t ) seconds ) << N_PREDIV_S ) + ( PREDIV_S - time.SubSeconds );

    return timestamp_in_ticks;
}

void RTC_WKUP_IRQHandler( void )
{
    HAL_RTCEx_WakeUpTimerIRQHandler( &hal_rtc_handle );
}

void HAL_RTC_MspInit( RTC_HandleTypeDef* rtc_handle )
{
    __HAL_RCC_RTC_ENABLE( );
    HAL_NVIC_SetPriority( RTC_WKUP_IRQn, HAL_IRQ_PRIO_RTC_WAKEUP, 0 );
    HAL_NVIC_EnableIRQ( RTC_WKUP_IRQn );

    // Alarm A = modem timer: EXTI line 17 (rising edge) wakes the MCU from STOP. Same priority as the radio DIO
    // EXTI (HAL_IRQ_PRIO_MODEM) so that the two modem interrupts never preempt each other.
    EXTI->IMR |= EXTI_IMR_MR17;
    EXTI->RTSR |= EXTI_RTSR_TR17;
    HAL_NVIC_SetPriority( RTC_Alarm_IRQn, HAL_IRQ_PRIO_MODEM, 0 );
    HAL_NVIC_EnableIRQ( RTC_Alarm_IRQn );
}

void HAL_RTC_MspDeInit( RTC_HandleTypeDef* rtc_handle )
{
    __HAL_RCC_RTC_DISABLE( );
    HAL_NVIC_DisableIRQ( RTC_WKUP_IRQn );
    HAL_NVIC_DisableIRQ( RTC_Alarm_IRQn );
}
static uint32_t rtc_get_offset_to_test_wrapping( void )
{
    return offset_to_test_wrapping;
}

/* --- EOF ------------------------------------------------------------------ */
