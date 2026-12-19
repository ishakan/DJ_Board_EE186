/*
 * servo_spin: continuously spins two FS5103R continuous servos on a spare NUCLEO-L4R5ZI-P.
 *
 * Wiring:  servo A signal -> CN10-4 (PE9,  TIM1 CH1)
 *          servo B signal -> CN10-6 (PE11, TIM1 CH2)
 *          servo red/brown -> separate 5 V supply, its GND joined to a Nucleo GND
 *
 * What it does: both servos spin forward continuously from power-up
 * (green LED LD1 on). For full speed change FWD to 1000; to reverse, use BACK.
 *
 * How a continuous servo listens: one pulse every 20 ms.
 *   1500 us = stop, shorter = one direction, longer = the other.
 *   The further from 1500, the faster (full speed around 700 / 2300 us).
 *
 * No clock setup: the chip starts on its 4 MHz internal clock, which is all we need.
 */
#include "stm32l4xx.h"

#define STOP 1500   /* us */
#define FWD  1300   /* us, about half speed one way */
#define BACK 1700   /* us, about half speed the other way */

static void set_servos(int a_us, int b_us)
{
    TIM1->CCR1 = a_us;   /* timer counts in microseconds, so this is the pulse width */
    TIM1->CCR2 = b_us;
    if (a_us != STOP || b_us != STOP) GPIOC->BSRR = 1u << 7;          /* LED on  */
    else                              GPIOC->BSRR = 1u << (7 + 16);   /* LED off */
}

int main(void)
{
    /* 1. Turn on the clocks for port C (LED), port E (servo pins) and timer 1. */
    RCC->AHB2ENR |= RCC_AHB2ENR_GPIOCEN | RCC_AHB2ENR_GPIOEEN;
    RCC->APB2ENR |= RCC_APB2ENR_TIM1EN;

    /* 2. LED pin PC7 = plain output. */
    GPIOC->MODER = (GPIOC->MODER & ~(3u << 14)) | (1u << 14);

    /* 3. PE9 and PE11 = "alternate function 1", which hands them to timer 1. */
    GPIOE->MODER = (GPIOE->MODER & ~((3u << 18) | (3u << 22))) | (2u << 18) | (2u << 22);
    GPIOE->AFR[1] = (GPIOE->AFR[1] & ~((0xFu << 4) | (0xFu << 12))) | (1u << 4) | (1u << 12);

    /* 4. Timer 1: tick every 1 us (4 MHz / 4), wrap every 20 000 ticks = 20 ms. */
    TIM1->PSC  = 4 - 1;
    TIM1->ARR  = 20000 - 1;
    TIM1->CCR1 = STOP;
    TIM1->CCR2 = STOP;
    TIM1->CCMR1 = (6u << TIM_CCMR1_OC1M_Pos) | TIM_CCMR1_OC1PE     /* PWM mode 1, channel 1 */
                | (6u << TIM_CCMR1_OC2M_Pos) | TIM_CCMR1_OC2PE;    /* PWM mode 1, channel 2 */
    TIM1->CCER = TIM_CCER_CC1E | TIM_CCER_CC2E;   /* connect both channels to their pins */
    TIM1->BDTR = TIM_BDTR_MOE;                    /* timer 1 needs this "main output enable" */
    TIM1->CR1  = TIM_CR1_ARPE;
    TIM1->EGR  = TIM_EGR_UG;                      /* load the settings above */
    TIM1->SR   = 0;
    TIM1->CR1 |= TIM_CR1_CEN;                     /* go */

    /* Both servos spin forward at about half speed, forever. */
    set_servos(FWD, FWD);
    while (1) { }
}
