#include <Arduino.h>
#include <Wire.h>
#include <math.h>
#include <esp_log.h>
#include "yeti_config.h"
#include "sensors.h"

static const char *TAG = "sens";

static YetiSensors s;
static uint8_t s_imu_addr = 0, s_lux_addr = 0;

const YetiSensors &sensors(void) { return s; }

static bool probe(uint8_t a) {
    Wire.beginTransmission(a);
    return Wire.endTransmission() == 0;
}

static bool wr(uint8_t a, uint8_t reg, int val = -1) {
    Wire.beginTransmission(a);
    Wire.write(reg);
    if (val >= 0) Wire.write((uint8_t)val);
    return Wire.endTransmission() == 0;
}

static int rd(uint8_t a, uint8_t *buf, int n) {
    int got = Wire.requestFrom((int)a, n);
    for (int i = 0; i < got; i++) buf[i] = Wire.read();
    return got;
}

// ── HTU21D (0x40): medida sem "hold master", tempo máx. 50 ms (T) e 16 ms (RH) ──
#define HTU_ADDR 0x40

static bool htu_read(uint8_t cmd, uint32_t wait_ms, uint16_t *raw) {
    if (!wr(HTU_ADDR, cmd)) return false;
    vTaskDelay(pdMS_TO_TICKS(wait_ms));
    uint8_t b[3];
    if (rd(HTU_ADDR, b, 3) != 3) return false;
    *raw = ((uint16_t)b[0] << 8 | b[1]) & 0xFFFC;
    return true;
}

// Grava temperatura e umidade com YETI_TEMP_OFFSET: mesma umidade absoluta (Magnus),
// então a relativa cai quando a temperatura corrigida sobe e vice-versa.
static void set_th(float t, float rh) {
    if (!isnan(t)) {
        float tc = t + YETI_TEMP_OFFSET;
        if (!isnan(rh)) rh *= expf(17.62f * t / (243.12f + t) - 17.62f * tc / (243.12f + tc));
        s.temp_c = tc;
    }
    if (!isnan(rh)) s.rh = constrain(rh, 0.0f, 100.0f);
}

static void htu_update(void) {
    uint16_t r;
    float t = NAN, h = NAN;
    if (htu_read(0xF3, 55, &r)) t = -46.85f + 175.72f * r / 65536.0f;
    if (htu_read(0xF5, 20, &r)) h = -6.0f + 125.0f * r / 65536.0f;
    set_th(t, h);
}

// ── AHT10 / AHT20 / AHT21 (0x38): disparo 0xAC 33 00, pronto em ~80 ms ──────────
// AHT10 calibra com 0xE1, AHT2x com 0xBE; tenta os dois até o bit CAL (3) subir.
#define AHT_ADDR 0x38

static bool aht_init(void) {
    uint8_t st = 0;
    for (uint8_t cmd : { 0xE1, 0xBE }) {
        if (wr(AHT_ADDR, 0x71) && rd(AHT_ADDR, &st, 1) == 1 && (st & 0x08)) return true;
        Wire.beginTransmission(AHT_ADDR);
        Wire.write(cmd); Wire.write(0x08); Wire.write(0x00);
        Wire.endTransmission();
        delay(20);
    }
    return wr(AHT_ADDR, 0x71) && rd(AHT_ADDR, &st, 1) == 1 && (st & 0x08);
}

static void aht_update(void) {
    Wire.beginTransmission(AHT_ADDR);
    Wire.write(0xAC); Wire.write(0x33); Wire.write(0x00);
    if (Wire.endTransmission() != 0) return;
    vTaskDelay(pdMS_TO_TICKS(85));
    uint8_t b[6];
    if (rd(AHT_ADDR, b, 6) != 6 || (b[0] & 0x80)) return;   // ainda ocupado: pula
    uint32_t h = ((uint32_t)b[1] << 12) | ((uint32_t)b[2] << 4) | (b[3] >> 4);
    uint32_t t = ((uint32_t)(b[3] & 0x0F) << 16) | ((uint32_t)b[4] << 8) | b[5];
    set_th(t * 200.0f / 1048576.0f - 50.0f, h * 100.0f / 1048576.0f);
}

// ── BMI160: ±2 g (16384 LSB/g), ±250 °/s (131,2 LSB/°/s), 100 Hz ──────────────
static void bmi_init(void) {
    wr(s_imu_addr, 0x7E, 0xB6);   // soft reset
    delay(15);
    wr(s_imu_addr, 0x7E, 0x11);   // acelerômetro: modo normal
    delay(5);
    wr(s_imu_addr, 0x7E, 0x15);   // giroscópio: modo normal
    delay(85);
    wr(s_imu_addr, 0x40, 0x28);   // ACC_CONF 100 Hz
    wr(s_imu_addr, 0x41, 0x03);   // ±2 g
    wr(s_imu_addr, 0x42, 0x28);   // GYR_CONF 100 Hz
    wr(s_imu_addr, 0x43, 0x03);   // ±250 °/s
}

// ── MPU6050/6500/9250: ±2 g, ±250 °/s, DLPF 44 Hz ──────────────────────────────
static void imu_init(void) {
    wr(s_imu_addr, 0x6B, 0x01);   // acorda, clock do giro X
    wr(s_imu_addr, 0x1A, 0x03);   // DLPF
    wr(s_imu_addr, 0x1B, 0x00);
    wr(s_imu_addr, 0x1C, 0x00);
}

static void imu_update(void) {
    uint8_t b[14];
    if (s.bmi) {                  // 0x0C: giro XYZ, depois acel XYZ, little-endian
        if (!wr(s_imu_addr, 0x0C) || rd(s_imu_addr, b, 12) != 12) return;
        auto v = [&](int i) { return (int16_t)(b[i + 1] << 8 | b[i]); };
        s.gx = v(0) / 131.2f;   s.gy = v(2) / 131.2f;   s.gz = v(4) / 131.2f;
        s.ax = v(6) / 16384.0f; s.ay = v(8) / 16384.0f; s.az = v(10) / 16384.0f;
    } else {
        if (!wr(s_imu_addr, 0x3B) || rd(s_imu_addr, b, 14) != 14) return;
        auto v = [&](int i) { return (int16_t)(b[i] << 8 | b[i + 1]); };
        s.ax = v(0) / 16384.0f; s.ay = v(2) / 16384.0f; s.az = v(4) / 16384.0f;
        s.gx = v(8) / 131.0f;   s.gy = v(10) / 131.0f;  s.gz = v(12) / 131.0f;
    }

    // Chacoalhão: |a| longe de 1 g em vários quadros seguidos. Batida: pico isolado.
    static uint8_t hard = 0;
    float dev = fabsf(sqrtf(s.ax * s.ax + s.ay * s.ay + s.az * s.az) - 1.0f);

    // Posição de repouso: média de 25 leituras paradas (~0,5 s) logo depois do boot.
    // A inclinação é medida contra ela, então o IMU pode ir em qualquer posição no corpo.
    static float sx = 0, sy = 0, sz = 0;
    static uint8_t n0 = 0;
    if (!s.g0_ok && dev < 0.05f) {
        sx += s.ax; sy += s.ay; sz += s.az;
        if (++n0 >= 25) {
            float n = sqrtf(sx * sx + sy * sy + sz * sz);
            s.g0x = sx / n; s.g0y = sy / n; s.g0z = sz / n;
            s.g0_ok = true;
            ESP_LOGI(TAG, "repouso do IMU: (%.2f %.2f %.2f)", s.g0x, s.g0y, s.g0z);
        }
    }
    if (dev > 0.8f) {
        if (++hard >= 6) { s.shake_ms = millis(); hard = 0; }
    } else {
        if (hard >= 1 && hard <= 2) s.tap_ms = millis();
        hard = 0;
    }
}

// ── MPR121 (0x5A): toque capacitivo por I2C (yeti_c3: o C3 não tem touch nativo) ──
// E0 = cabeça, E1 = braço esquerdo, E2 = braço direito. Limiares baixos: a fita fica
// atrás de 1,5–2 mm de PLA. Linha de base automática do próprio chip.
#define MPR_ADDR 0x5A

static void mpr_init(void) {
    wr(MPR_ADDR, 0x80, 0x63);                    // soft reset
    delay(2);
    wr(MPR_ADDR, 0x5E, 0x00);                    // parado para configurar
    for (uint8_t i = 0; i < 12; i++) {
        wr(MPR_ADDR, 0x41 + 2 * i, YETI_MPR_TOUCH);
        wr(MPR_ADDR, 0x42 + 2 * i, YETI_MPR_RELEASE);
    }
    static const uint8_t filt[][2] = {           // filtros do AN3944 (valores do datasheet)
        { 0x2B, 0x01 }, { 0x2C, 0x01 }, { 0x2D, 0x0E }, { 0x2E, 0x00 },
        { 0x2F, 0x01 }, { 0x30, 0x05 }, { 0x31, 0x01 }, { 0x32, 0x00 },
        { 0x33, 0x00 }, { 0x34, 0x00 }, { 0x35, 0x00 },
        { 0x5B, 0x11 },                          // debounce 1 toque / 1 soltura
        { 0x5C, 0x10 }, { 0x5D, 0x20 },          // 16 µA, 0,5 µs
    };
    for (auto &r : filt) wr(MPR_ADDR, r[0], r[1]);
    wr(MPR_ADDR, 0x5E, 0x80 | 3);                // E0..E2, baseline carregado da 1ª leitura
}

static void mpr_update(void) {
    uint8_t b[2];
    if (wr(MPR_ADDR, 0x00) && rd(MPR_ADDR, b, 2) == 2) s.touch = (b[0] | b[1] << 8) & 0x0FFF;
}

// ── BH1750: modo contínuo alta resolução (1 lx, 120 ms) ────────────────────────
static void lux_update(void) {
    uint8_t b[2];
    if (rd(s_lux_addr, b, 2) == 2) s.lux_v = ((uint16_t)b[0] << 8 | b[1]) / 1.2f;
}

// ── LDR: divisor LDR (3V3 → pino) + YETI_LDR_R (pino → GND) ──────────────────────
static void ldr_update(void) {
    float mv = analogReadMilliVolts(YETI_PIN_LDR);
    s.ldr_mv = mv;
    if (mv < 5) { s.lux_v = 0; return; }
    float r = YETI_LDR_R * (3300.0f - mv) / mv;              // resistência do LDR
    float lux = 10.0f * powf(fmaxf(r, 1.0f) / 10000.0f, -1.0f / 0.7f);
    s.lux_v = isnan(s.lux_v) ? lux : s.lux_v + (lux - s.lux_v) * 0.3f;
}

static void sensors_task(void *) {
    uint32_t t_htu = 0, t_lux = 0, t_log = 0;
    for (;;) {
        uint32_t now = millis();
        if (s.imu) imu_update();
        if (s.mpr) mpr_update();
        if ((s.lux || s.ldr) && now - t_lux >= 200) {
            t_lux = now;
            if (s.lux) lux_update(); else ldr_update();
        }
        if (s.pir) {
            s.motion = digitalRead(YETI_PIN_PIR) == HIGH;
            if (s.motion) s.motion_ms = now;
        }
        if ((s.htu || s.aht) && (t_htu == 0 || now - t_htu >= 5000)) {
            t_htu = now;
            if (s.htu) htu_update(); else aht_update();
        }
        if (now - t_log >= 10000) {
            t_log = now;
            Serial.printf("YETI t=%.1fC rh=%.0f%% lux=%.0f ldr=%.0fmV a=(%.2f %.2f %.2f) pir=%d\n",
                          s.temp_c, s.rh, s.lux_v, s.ldr_mv, s.ax, s.ay, s.az, s.pir ? (int)s.motion : -1);
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void sensors_begin(void) {
    Wire.begin(YETI_PIN_SDA, YETI_PIN_SCL, 400000);
    Serial.print("[i2c] scan:");
    for (uint8_t a = 1; a < 127; a++)
        if (probe(a)) Serial.printf(" 0x%02X", a);
    Serial.println();

    if (probe(HTU_ADDR)) {
        wr(HTU_ADDR, 0xFE);           // soft reset
        delay(15);
        s.htu = true;
    }
    if (!s.htu && probe(AHT_ADDR)) {
        s.aht = aht_init();
        ESP_LOGI(TAG, "AHT 0x38 %s", s.aht ? "calibrado" : "SEM CALIBRAÇÃO");
    }
    for (uint8_t a : { 0x68, 0x69 }) {
        if (!probe(a)) continue;
        uint8_t id = 0, who = 0;
        s_imu_addr = a;
        s.imu = true;
        if (wr(a, 0x00) && rd(a, &id, 1) == 1 && id == 0xD1) {   // CHIP_ID do BMI160
            s.bmi = true;
            ESP_LOGI(TAG, "IMU 0x%02X BMI160", a);
            bmi_init();
        } else {
            wr(a, 0x75); rd(a, &who, 1);
            ESP_LOGI(TAG, "IMU 0x%02X MPU WHO_AM_I=0x%02X", a, who);
            imu_init();
        }
        break;
    }
    for (uint8_t a : { 0x23, 0x5C }) {
        if (probe(a) && wr(a, 0x01) && wr(a, 0x10)) { s_lux_addr = a; s.lux = true; break; }
    }
    if (probe(MPR_ADDR)) { mpr_init(); s.mpr = true; }
    if (!s.lux && YETI_PIN_LDR >= 0) {
        analogRead(YETI_PIN_LDR); analogSetPinAttenuation(YETI_PIN_LDR, ADC_11db);  // analogRead registra o canal antes
        s.ldr = true;
        ldr_update();
    }
    if (YETI_PIN_PIR >= 0) { pinMode(YETI_PIN_PIR, INPUT_PULLDOWN); s.pir = true; }
    ESP_LOGI(TAG, "HTU21D %s, AHT %s, IMU %s, BH1750 %s, MPR121 %s, LDR %s, PIR %s",
             s.htu ? "ok" : "--", s.aht ? "ok" : "--", s.imu ? (s.bmi ? "BMI160" : "MPU") : "--",
             s.lux ? "ok" : "--", s.mpr ? "ok" : "--", s.ldr ? "ok" : "--", s.pir ? "ok" : "--");
    xTaskCreate(sensors_task, "sens", 3072, nullptr, 1, nullptr);
}
