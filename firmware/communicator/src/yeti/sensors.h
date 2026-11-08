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
    float ax = 0, ay = 0, az = 1;        // g (IMU)
    float gx = 0, gy = 0, gz = 0;        // °/s
    uint32_t shake_ms = 0;               // millis() do último chacoalhão
    uint32_t tap_ms = 0;                 // millis() da última batida no corpo
    volatile uint16_t touch = 0;         // MPR121: bit n = eletrodo En tocado
};

void sensors_begin(void);                // scan I2C + init; cria a task
const YetiSensors &sensors(void);
