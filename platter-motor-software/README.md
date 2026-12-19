# Platter motor software

The two jog platters are spun by FeeTech FS5103R continuous-rotation servos, driven by TIM1 PWM on a NUCLEO-L4R5ZI-P.

`servo_spin.c` is the current program. It is a standalone bare-metal `main.c` that spins both servos forward at about half speed (1300 µs) from power-up, with LED LD1 on. Change `FWD` to 1000 for full speed, or use `BACK` to reverse.

`platter_servo.c` and `platter_servo.h` are a HAL-based driver for use inside the control firmware: speed in percent, a per-servo stop trim, release, a self-test and optional console commands (`servo a 1500`, `servo b speed -30`, `servo a trim 1512`, `servo stop`, `servo off`, `servo test`). It is not yet called from `dj-board-software/nucleo/main.c`. That file's `MX_GPIO_Init` puts PE7-PE13 in alternate-function mode, so call `platter_servo_init()` after it to claim PE9 and PE11 for TIM1.

## Wiring

| From | To |
|---|---|
| Servo A signal (orange) | CN10-4, PE9 (TIM1_CH1) |
| Servo B signal (orange) | CN10-6, PE11 (TIM1_CH2) |
| Both servo reds | separate 5-6 V supply + (never the Nucleo 3V3 or 5V pins) |
| Both servo browns | separate supply - |
| Supply - | any Nucleo GND (shared signal ground) |

The servos take one pulse every 20 ms. 1500 µs stops them; shorter and longer pulses turn in opposite directions, faster the further from 1500 (saturating near 700 and 2300 µs). If a servo creeps at 1500, find its real stop point (often 1490 to 1510) and set it as the trim.

## Build

Create a STM32CubeIDE project for the NUCLEO-L4R5ZI-P and replace its `main.c` with `servo_spin.c`. The program needs no clock setup; it runs on the 4 MHz MSI reset clock with a timer prescaler of 4, so one timer tick is 1 µs.
