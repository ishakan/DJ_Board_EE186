/*
 * platter_servo.c - TIM1 PWM driver for the two FS5103R platter servos. See platter_servo.h.
 *
 * TIM1 runs at 1 MHz (1 tick = 1 us) with a 20 000-tick period, so the compare value is the pulse
 * width in microseconds. TIM1 is an advanced timer: its outputs stay off until BDTR.MOE is set.
 */
#include "platter_servo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stm32l4xx_hal.h"

static uint16_t trim_us[SERVO_COUNT] = {SERVO_STOP_US, SERVO_STOP_US};

static volatile uint32_t *ccr(uint8_t servo)
{
    return servo == SERVO_A ? &TIM1->CCR1 : &TIM1->CCR2;
}

static uint32_t tim1_clock_hz(void)
{
    /* Timers on APB2 run at PCLK2, or 2 x PCLK2 when the APB2 prescaler is not 1. */
    const uint32_t pclk2 = HAL_RCC_GetPCLK2Freq();
    return ((RCC->CFGR & RCC_CFGR_PPRE2) == RCC_CFGR_PPRE2_DIV1) ? pclk2 : 2u * pclk2;
}

void platter_servo_init(void)
{
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_TIM1_CLK_ENABLE();

    /* Start with the outputs held low so the servos see nothing until a pulse is chosen. */
    GPIO_InitTypeDef pins = {0};
    pins.Pin = GPIO_PIN_9 | GPIO_PIN_11;
    pins.Mode = GPIO_MODE_AF_PP;
    pins.Pull = GPIO_PULLDOWN;
    pins.Speed = GPIO_SPEED_FREQ_LOW;
    pins.Alternate = GPIO_AF1_TIM1;          /* PE9 = TIM1_CH1, PE11 = TIM1_CH2 */
    HAL_GPIO_Init(GPIOE, &pins);

    TIM1->CR1 = 0;
    TIM1->PSC = tim1_clock_hz() / 1000000u - 1u;   /* 1 tick = 1 us */
    TIM1->ARR = 20000u - 1u;                        /* 20 ms frame = 50 Hz */
    TIM1->CCR1 = 0;                                 /* 0 = no pulse (released) */
    TIM1->CCR2 = 0;
    TIM1->CCMR1 = (6u << TIM_CCMR1_OC1M_Pos) | TIM_CCMR1_OC1PE |   /* PWM mode 1, preload */
                  (6u << TIM_CCMR1_OC2M_Pos) | TIM_CCMR1_OC2PE;
    TIM1->CCER = TIM_CCER_CC1E | TIM_CCER_CC2E;
    TIM1->BDTR = TIM_BDTR_MOE;                      /* main output enable (advanced timer) */
    TIM1->CR1 = TIM_CR1_ARPE;
    TIM1->EGR = TIM_EGR_UG;                         /* load PSC/ARR now */
    TIM1->CR1 |= TIM_CR1_CEN;
}

void platter_servo_set_us(uint8_t servo, uint16_t us)
{
    if (servo >= SERVO_COUNT) return;
    if (us != 0) {
        if (us < SERVO_MIN_US) us = SERVO_MIN_US;
        if (us > SERVO_MAX_US) us = SERVO_MAX_US;
    }
    *ccr(servo) = us;
}

void platter_servo_set_speed(uint8_t servo, int8_t percent)
{
    if (servo >= SERVO_COUNT) return;
    if (percent > 100) percent = 100;
    if (percent < -100) percent = -100;
    const int32_t us = (int32_t)trim_us[servo] + (int32_t)percent * (int32_t)SERVO_SPAN_US / 100;
    platter_servo_set_us(servo, (uint16_t)us);
}

void platter_servo_set_trim(uint8_t servo, uint16_t stop_us)
{
    if (servo >= SERVO_COUNT || stop_us < 1400u || stop_us > 1600u) return;
    trim_us[servo] = stop_us;
}

uint16_t platter_servo_get_trim(uint8_t servo)
{
    return servo < SERVO_COUNT ? trim_us[servo] : 0;
}

void platter_servo_stop_all(void)
{
    for (uint8_t s = 0; s < SERVO_COUNT; ++s) platter_servo_set_speed(s, 0);
}

void platter_servo_release_all(void)
{
    for (uint8_t s = 0; s < SERVO_COUNT; ++s) platter_servo_set_us(s, 0);
}

void platter_servo_selftest(void)
{
    static const struct { int8_t pct; uint16_t ms; const char *what; } steps[] = {
        {0, 2000, "stop (should stand still)"},
        {25, 3000, "+25% (slow, one direction)"},
        {0, 2000, "stop"},
        {-25, 3000, "-25% (slow, other direction)"},
        {0, 2000, "stop"},
        {60, 2000, "+60% (about platter speed)"},
    };
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; ++i) {
        printf("servo test: %s\r\n", steps[i].what);
        for (uint8_t s = 0; s < SERVO_COUNT; ++s) platter_servo_set_speed(s, steps[i].pct);
        HAL_Delay(steps[i].ms);
    }
    platter_servo_release_all();
    puts("servo test: done, both released\r");
}

static int servo_index(const char *word)
{
    if (word == NULL) return -1;
    if (strcmp(word, "a") == 0 || strcmp(word, "A") == 0) return SERVO_A;
    if (strcmp(word, "b") == 0 || strcmp(word, "B") == 0) return SERVO_B;
    return -1;
}

bool platter_servo_console(const char *line)
{
    char buf[48];
    strncpy(buf, line, sizeof buf - 1);
    buf[sizeof buf - 1] = '\0';
    char *save = NULL;
    const char *cmd = strtok_r(buf, " \t\r\n", &save);
    if (cmd == NULL || strcmp(cmd, "servo") != 0) return false;

    const char *arg1 = strtok_r(NULL, " \t\r\n", &save);
    const char *arg2 = strtok_r(NULL, " \t\r\n", &save);
    const char *arg3 = strtok_r(NULL, " \t\r\n", &save);

    if (arg1 && strcmp(arg1, "stop") == 0) { platter_servo_stop_all(); puts("servo: both stopped\r"); return true; }
    if (arg1 && strcmp(arg1, "off") == 0)  { platter_servo_release_all(); puts("servo: both released\r"); return true; }
    if (arg1 && strcmp(arg1, "test") == 0) { platter_servo_selftest(); return true; }

    const int s = servo_index(arg1);
    if (s < 0 || arg2 == NULL) {
        puts("servo a|b <us> | servo a|b speed <pct> | servo a|b trim <us> | servo stop | off | test\r");
        return true;
    }
    if (strcmp(arg2, "speed") == 0 && arg3) {
        const int pct = atoi(arg3);
        platter_servo_set_speed((uint8_t)s, (int8_t)(pct > 100 ? 100 : pct < -100 ? -100 : pct));
        printf("servo %c: %d%% = %u us\r\n", 'A' + s, pct, (unsigned)*ccr((uint8_t)s));
    } else if (strcmp(arg2, "trim") == 0 && arg3) {
        platter_servo_set_trim((uint8_t)s, (uint16_t)atoi(arg3));
        platter_servo_set_speed((uint8_t)s, 0);
        printf("servo %c: stop point %u us\r\n", 'A' + s, (unsigned)platter_servo_get_trim((uint8_t)s));
    } else {
        platter_servo_set_us((uint8_t)s, (uint16_t)atoi(arg2));
        printf("servo %c: %u us\r\n", 'A' + s, (unsigned)*ccr((uint8_t)s));
    }
    return true;
}
