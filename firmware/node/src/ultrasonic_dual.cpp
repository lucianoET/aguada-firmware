#include "ultrasonic_dual.h"
#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_timer.h>

#define DUAL_GAP_MS       70      // entre disparos (HC-SR04 pede >= 60 ms)
#define DUAL_IDLE_WAIT_US 60000   // espera os ECHO voltarem a LOW antes de disparar
#define DUAL_START_US     6000    // folga até o ECHO subir após o disparo

static inline bool lvl(int8_t pin) { return pin >= 0 && gpio_get_level((gpio_num_t)pin); }

static void sort_u32(uint32_t *v, uint8_t n) {
    for (uint8_t i = 1; i < n; i++) {
        uint32_t x = v[i]; int8_t j = i - 1;
        while (j >= 0 && v[j] > x) { v[j + 1] = v[j]; j--; }
        v[j + 1] = x;
    }
}

DualEcho us_dual_echo(uint8_t trig, int8_t echo0, int8_t echo1, uint8_t samples, uint16_t max_cm) {
    DualEcho r = {};
    const int8_t echo[2] = {echo0, echo1};
    if (samples == 0 || samples > 9) samples = 5;
    const uint32_t max_echo_us = (uint32_t)max_cm * 58 + 1000;
    uint32_t buf[2][9];

    for (uint8_t s = 0; s < samples; s++) {
        int64_t t_shot = esp_timer_get_time();

        // ECHO ainda alto do disparo anterior (ou preso): espera; quem não baixar fica fora
        bool skip[2] = {echo[0] < 0, echo[1] < 0};
        int64_t tw = esp_timer_get_time();
        while ((lvl(echo[0]) || lvl(echo[1])) && esp_timer_get_time() - tw < DUAL_IDLE_WAIT_US) {}
        for (uint8_t i = 0; i < 2; i++)
            if (!skip[i] && lvl(echo[i])) { skip[i] = true; r.stuck[i] = true; }

        gpio_set_level((gpio_num_t)trig, 0); esp_rom_delay_us(2);
        gpio_set_level((gpio_num_t)trig, 1); esp_rom_delay_us(10);
        gpio_set_level((gpio_num_t)trig, 0);

        int64_t t0 = esp_timer_get_time();
        int64_t rise[2] = {0, 0}, fall[2] = {0, 0};
        bool done[2] = {skip[0], skip[1]};
        const int64_t limit = DUAL_START_US + max_echo_us;
        while (!(done[0] && done[1])) {
            int64_t now = esp_timer_get_time();
            if (now - t0 > limit) break;
            for (uint8_t i = 0; i < 2; i++) {
                if (done[i]) continue;
                bool h = gpio_get_level((gpio_num_t)echo[i]);
                if (!rise[i]) {
                    if (h) rise[i] = now;
                    else if (now - t0 > DUAL_START_US) done[i] = true;   // nunca subiu
                } else if (!h) {
                    fall[i] = now; done[i] = true;
                }
            }
        }
        for (uint8_t i = 0; i < 2; i++) {
            if (!rise[i] || !fall[i]) continue;
            uint32_t e = (uint32_t)(fall[i] - rise[i]);
            uint16_t cm = us_echo_to_cm(e);
            if (cm >= 2 && cm <= max_cm) buf[i][r.nvalid[i]++] = e;
        }

        int64_t wait_ms = DUAL_GAP_MS - (esp_timer_get_time() - t_shot) / 1000;
        if (s + 1 < samples && wait_ms > 0) delay((uint32_t)wait_ms);
    }

    for (uint8_t i = 0; i < 2; i++) {
        if (r.nvalid[i] < US_DUAL_MIN_VALID) continue;
        sort_u32(buf[i], r.nvalid[i]);
        r.echo_us[i] = buf[i][r.nvalid[i] / 2];
        r.valid[i]   = true;
    }
    return r;
}
