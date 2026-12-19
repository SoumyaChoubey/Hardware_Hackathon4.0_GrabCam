/*
 * Glyph S3 Lucid — servo test on D15 (GPIO15), Vision Gripper Hub v2.4
 *
 * Power-on: servo goes to the centre (1500 us), waits 2 s, then sweeps gently
 * between 1300 and 1700 us, back and forth, forever. Change it from the USB console.
 * Safety: pulses always 1000..2000 us, at most 11 us per 20 ms (about 2 degrees).
 * The LED ring data pin (GPIO16) is held low so the ring stays dark.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/ledc.h"
#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"

#define PIN_SERVO   15      /* D15 -> J2 S (MG995 signal) */
#define PIN_RING    16      /* held low: ring off */
#define MIN_US      1000
#define MAX_US      2000
#define CENTER_US   1500

static volatile int now_us = CENTER_US, target_us = CENTER_US;
static volatile int step_us = 11;                 /* per 20 ms */
static volatile int sweep_lo = 1300, sweep_hi = 1700;
static volatile bool sweeping = false;

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void servo_write(int us)
{
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, (uint32_t)us * 16384u / 20000u);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static void servo_task(void *arg)
{
    TickType_t last = xTaskGetTickCount();
    int printed = -1;
    for (;;) {
        if (sweeping && now_us == target_us)
            target_us = (target_us == sweep_hi) ? sweep_lo : sweep_hi;
        if (now_us != target_us) {
            now_us += clampi(target_us - now_us, -step_us, step_us);
            servo_write(now_us);
        } else if (printed != now_us) {
            printf("at %d us\n", now_us);
            printed = now_us;
        }
        vTaskDelayUntil(&last, pdMS_TO_TICKS(20));
    }
}

static void help(void)
{
    printf("\nServo test on D15 (GPIO15). Commands, then Enter:\n"
           "  pos <us>          go to a pulse, %d..%d (stops sweeping)\n"
           "  center            go to %d us\n"
           "  sweep <lo> <hi>   sweep back and forth between two pulses\n"
           "  sweep             sweep again with the last range (%d..%d)\n"
           "  stop              stop where it is\n"
           "  speed <1..11>     us per 20 ms (11 = fastest allowed, about 2 deg)\n"
           "  status            show position, target, speed\n\n",
           MIN_US, MAX_US, CENTER_US, sweep_lo, sweep_hi);
}

static void run(char *line)
{
    char *a[3] = {0}; int n = 0;
    for (char *t = strtok(line, " \t"); t && n < 3; t = strtok(NULL, " \t")) a[n++] = t;
    if (!n) return;
    for (char *c = a[0]; *c; c++) *c = tolower((unsigned char)*c);
    long v1 = n > 1 ? strtol(a[1], NULL, 0) : 0, v2 = n > 2 ? strtol(a[2], NULL, 0) : 0;

    if (!strcmp(a[0], "help") || !strcmp(a[0], "?")) help();
    else if (!strcmp(a[0], "pos") && n == 2) {
        if (v1 < MIN_US || v1 > MAX_US) printf("pos must be %d..%d\n", MIN_US, MAX_US);
        else { sweeping = false; target_us = v1; printf("moving to %ld us\n", v1); }
    }
    else if (!strcmp(a[0], "center")) { sweeping = false; target_us = CENTER_US; printf("moving to %d us\n", CENTER_US); }
    else if (!strcmp(a[0], "sweep") && (n == 1 || n == 3)) {
        if (n == 3) {
            if (v1 > v2) { long t = v1; v1 = v2; v2 = t; }
            if (v1 < MIN_US || v2 > MAX_US || v2 - v1 < 20) { printf("range must be inside %d..%d and at least 20 us wide\n", MIN_US, MAX_US); return; }
            sweep_lo = v1; sweep_hi = v2;
        }
        target_us = sweep_lo; sweeping = true;
        printf("sweeping %d..%d us\n", sweep_lo, sweep_hi);
    }
    else if (!strcmp(a[0], "stop")) { sweeping = false; target_us = now_us; printf("stopped at %d us\n", now_us); }
    else if (!strcmp(a[0], "speed") && n == 2) {
        if (v1 < 1 || v1 > 11) printf("speed must be 1..11\n");
        else { step_us = v1; printf("speed %ld us per 20 ms\n", v1); }
    }
    else if (!strcmp(a[0], "status"))
        printf("now %d us, target %d us, speed %d, %s\n", now_us, target_us, step_us,
               sweeping ? "sweeping" : "holding");
    else printf("unknown command (type 'help')\n");
}

void app_main(void)
{
    /* servo PWM first, straight to the centre */
    ledc_timer_config_t t = { .speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_14_BIT,
                              .timer_num = LEDC_TIMER_0, .freq_hz = 50, .clk_cfg = LEDC_AUTO_CLK };
    ledc_timer_config(&t);
    ledc_channel_config_t c = { .gpio_num = PIN_SERVO, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_0,
                                .timer_sel = LEDC_TIMER_0, .duty = CENTER_US * 16384u / 20000u, .hpoint = 0 };
    ledc_channel_config(&c);

    gpio_reset_pin(PIN_RING);
    gpio_set_direction(PIN_RING, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_RING, 0);

    xTaskCreate(servo_task, "servo", 3072, NULL, 10, NULL);

    usb_serial_jtag_driver_config_t uc = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    usb_serial_jtag_driver_install(&uc);
    usb_serial_jtag_vfs_use_driver();
    setvbuf(stdin, NULL, _IONBF, 0);

    printf("\nGlyph servo test: D15 (GPIO15), 50 Hz. Centre now, sweep 1300..1700 us in 2 s.\n");
    help();
    vTaskDelay(pdMS_TO_TICKS(2000));
    if (target_us == CENTER_US && !sweeping) { target_us = sweep_lo; sweeping = true; printf("sweeping %d..%d us\n", sweep_lo, sweep_hi); }

    char line[64]; int len = 0;
    printf("> "); fflush(stdout);
    for (;;) {
        int ch = fgetc(stdin);
        if (ch == EOF) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
        if (ch == '\r' || ch == '\n') {
            if (len) { printf("\n"); line[len] = 0; run(line); len = 0; }
            printf("> "); fflush(stdout);
        } else if ((ch == 8 || ch == 127) && len) { len--; printf("\b \b"); fflush(stdout); }
        else if (isprint(ch) && len < (int)sizeof line - 1) { line[len++] = ch; putchar(ch); fflush(stdout); }
    }
}
