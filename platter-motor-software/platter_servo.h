/*
 * platter_servo.h - two FeeTech FS5103R continuous-rotation servos that spin the jog platters.
 *
 * Wiring (NUCLEO-L4R5ZI-P):
 *   Servo A signal (orange)  -> PE9  = TIM1_CH1, header CN10-4
 *   Servo B signal (orange)  -> PE11 = TIM1_CH2, header CN10-6
 *   Both red (V+)            -> separate 5-6 V supply, +   (never the Nucleo's 3V3 or 5V pins)
 *   Both brown (GND)         -> separate supply, -
 *   Supply -                 -> one wire to a Nucleo GND (shared ground for the signal)
 *
 * How the FS5103R is driven: one pulse every 20 ms (50 Hz). The pulse width sets speed and direction,
 * not position. 1500 us = stop (+/-5 us per the datasheet), shorter = one direction, longer = the
 * other, saturating around 700 / 2300 us. Dead band is about 10 us around the stop point.
 *
 * Usage:
 *   platter_servo_init();                 // once, after HAL_Init() and SystemClock_Config()
 *   platter_servo_set_speed(SERVO_A, 40);  // -100..100 percent, 0 = stop
 *   platter_servo_stop_all();
 *   platter_servo_console("servo a 1520"); // optional: hook into the serial console
 */
#ifndef PLATTER_SERVO_H
#define PLATTER_SERVO_H

#include <stdbool.h>
#include <stdint.h>

enum { SERVO_A = 0, SERVO_B = 1, SERVO_COUNT = 2 };

#define SERVO_MIN_US     700u   /* datasheet pulse range: 700-2300 us */
#define SERVO_MAX_US     2300u
#define SERVO_STOP_US    1500u  /* nominal stop; each servo's real stop point goes in its trim */
#define SERVO_SPAN_US    400u   /* +/-100 % speed maps to stop +/- this many us */

void platter_servo_init(void);

/* Raw pulse width in microseconds, clamped to 700-2300. 0 releases the servo (no pulses). */
void platter_servo_set_us(uint8_t servo, uint16_t us);

/* Speed in percent, -100..100. 0 = this servo's trimmed stop point. Sign sets direction. */
void platter_servo_set_speed(uint8_t servo, int8_t percent);

/* Stop point for one servo, found on the bench (see platter_servo_console "trim"). */
void platter_servo_set_trim(uint8_t servo, uint16_t stop_us);
uint16_t platter_servo_get_trim(uint8_t servo);

/* Both servos to their stop point (still holding pulses). */
void platter_servo_stop_all(void);

/* Both servos fully released: no pulses at all, motors unpowered. Safest state. */
void platter_servo_release_all(void);

/* Blocking bench test (about 14 s): stop, slow one way, stop, slow the other way, stop, release. */
void platter_servo_selftest(void);

/*
 * Optional console commands. Returns true if the line was a servo command. Prints a reply.
 *   servo a|b <us>        raw pulse, e.g. "servo a 1500"
 *   servo a|b speed <pct> e.g. "servo b speed -30"
 *   servo a|b trim <us>   save this servo's stop point, e.g. "servo a trim 1512"
 *   servo stop            both to their stop point
 *   servo off             release both (no pulses)
 *   servo test            run platter_servo_selftest()
 */
bool platter_servo_console(const char *line);

#endif
