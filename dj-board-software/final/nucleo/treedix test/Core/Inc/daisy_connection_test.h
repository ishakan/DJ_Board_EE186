#ifndef EE186_DAISY_CONNECTION_TEST_H
#define EE186_DAISY_CONNECTION_TEST_H

/* Include in main.c after the generated HAL includes. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

static void DaisyConnectionTest(void)
{
    const uint32_t sample_ms = 250;
    const uint32_t minimum_half_cycle_ms = 900;
    const uint32_t maximum_half_cycle_ms = 1100;
    const uint32_t timeout_ms = 1500;

    printf("Daisy connection test started\r\n");
    uint32_t now = HAL_GetTick();
    uint32_t last_sample = now - sample_ms;
    uint32_t last_edge = now;
    GPIO_PinState previous = HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_0);
    unsigned good_intervals = 0;
    bool have_edge = false;
    bool reported_timeout = false;

    for (;;)
    {
        now = HAL_GetTick();
        GPIO_PinState current = HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_0);
        if (current != previous)
        {
            uint32_t interval = now - last_edge;
            printf("EDGE %s\r\n", current == GPIO_PIN_SET ? "rising" : "falling");
            if (have_edge)
            {
                if (interval >= minimum_half_cycle_ms &&
                    interval <= maximum_half_cycle_ms)
                {
                    if (good_intervals < 4 && ++good_intervals == 4)
                        printf("PASS: four consecutive valid half-cycles\r\n");
                }
                else
                {
                    good_intervals = 0;
                    printf("FAIL: half-cycle %lu ms\r\n", (unsigned long)interval);
                }
            }
            previous = current;
            last_edge = now;
            have_edge = true;
            reported_timeout = false;
        }
        else if (!reported_timeout && now - last_edge >= timeout_ms)
        {
            printf("FAIL: no edge for 1500 ms (input %s)\r\n",
                   current == GPIO_PIN_SET ? "HIGH" : "LOW");
            good_intervals = 0;
            have_edge = false;
            reported_timeout = true;
        }

        if (now - last_sample >= sample_ms)
        {
            last_sample = now;
            printf("%s\r\n", current == GPIO_PIN_SET ? "HIGH" : "LOW");
        }
        HAL_Delay(5);
    }
}

#endif
