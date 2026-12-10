#pragma once
#include <stdint.h>
#include <math.h>

// Sensores I2C do Yeti, todos opcionais (detectados no boot). Lidos numa task própria:
// IMU e MPR121 a 50 Hz, luz a 5 Hz, HTU21D/AHT a cada 5 s. O Wire é só desta task.

struct YetiSensors {
    bool  htu = false, aht = false, imu = false, lux = false, mpr = false;
    bool  bmi = false;                   // IMU é BMI160 (senão família MPU)
    bool  ldr = false, pir = false;      // LDR analógico / PIR digital
    volatile bool motion = false;        // PIR: saída alta agora
    uint32_t motion_ms = 0;              // millis() do último movimento (0 = nunca)
    float temp_c = NAN, rh = NAN;        // HTU21D ou AHT10/AHT2x
    float lux_v = NAN;                   // BH1750 ou LDR (aproximado)
    float ldr_mv = NAN;                  // LDR: tensão crua no pino (diagnóstico)
    float ax = 0, ay = 0, az = 1;        // g (IMU)
    float g0x = 0, g0y = 0, g0z = 1;     // gravidade em repouso (normalizada, do boot)
    bool  g0_ok = false;
    float gx = 0, gy = 0, gz = 0;        // °/s
    uint32_t shake_ms = 0;               // millis() do último chacoalhão
    uint32_t tap_ms = 0;                 // millis() da última batida no corpo
    volatile uint16_t touch = 0;         // MPR121: bit n = eletrodo En tocado
};

void sensors_begin(void);                // scan I2C + init; cria a task
const YetiSensors &sensors(void);

// Sensação térmica: índice de calor (NOAA/Rothfusz); abaixo de ~27 °C ou sem umidade
// vale a própria temperatura.
inline float feels_like(float t, float rh) {
    if (isnan(rh) || t < 26.7f) return t;
    float T = t * 1.8f + 32, R = rh;
    float hi = -42.379f + 2.04901523f * T + 10.14333127f * R - 0.22475541f * T * R
             - 6.83783e-3f * T * T - 5.481717e-2f * R * R + 1.22874e-3f * T * T * R
             + 8.5282e-4f * T * R * R - 1.99e-6f * T * T * R * R;
    float c = (hi - 32) / 1.8f;
    return c > t ? c : t;
}

// Inclinação contra a posição de repouso, nos eixos da tela: sx +direita, sy +baixo (~seno
// do ângulo). Com o IMU deitado (repouso = Z) equivale a sx = -ay, sy = ax.
inline void tilt_xy(const YetiSensors &v, float *sx, float *sy) {
    float n = sqrtf(v.ax * v.ax + v.ay * v.ay + v.az * v.az);
    if (n < 0.1f) { *sx = *sy = 0; return; }
    float dx = v.ax / n - v.g0x, dy = v.ay / n - v.g0y, dz = v.az / n - v.g0z;
    // e1 = eixo Y do sensor sem a parte da gravidade (eixo X se a gravidade for quase Y).
    float ex = 0, ey = 1, ez = 0;
    if (fabsf(v.g0y) > 0.9f) { ex = 1; ey = 0; }
    float k = ex * v.g0x + ey * v.g0y + ez * v.g0z;
    ex -= k * v.g0x; ey -= k * v.g0y; ez -= k * v.g0z;
    float m = sqrtf(ex * ex + ey * ey + ez * ez);
    ex /= m; ey /= m; ez /= m;
    // e2 = g0 × e1
    float fx = v.g0y * ez - v.g0z * ey, fy = v.g0z * ex - v.g0x * ez, fz = v.g0x * ey - v.g0y * ex;
    *sx = -(dx * ex + dy * ey + dz * ez);
    *sy = -(dx * fx + dy * fy + dz * fz);
}

inline float tilt_deg(const YetiSensors &v) {
    float n = sqrtf(v.ax * v.ax + v.ay * v.ay + v.az * v.az);
    if (n < 0.1f) return 0;
    float c = (v.ax * v.g0x + v.ay * v.g0y + v.az * v.g0z) / n;
    return acosf(c > 1 ? 1 : c < -1 ? -1 : c) * 57.2958f;
}
