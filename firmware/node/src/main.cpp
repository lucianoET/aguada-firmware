/*
 * Aguada Node Firmware v4.0
 * ESP32-C3 SuperMini
 *
 * Single binary: num_sensors=0 → relay mode, num_sensors>=1 → sensor mode
 * All config from NVS. Reservoir math stays on the server.
 * us_dist_cm() backed by NewPing median + percentage calculation.
 * Transmission every 60 seconds.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_wifi.h>
#include <esp_mac.h>
#include <esp_timer.h>
#include <esp_log.h>
#include <esp_task_wdt.h>
#include "protocol.h"
#include "node_config.h"
#include "nvs_config.h"
#include "espnow_radio.h"
#include "ultrasonic.h"
#include "ultrasonic_experiments.h"
#include "ultrasonic_dual.h"
#include "sensor_filter.h"
#include "mesh.h"
#include "crc16.h"
#include "ani_sensor.h"
#include "ani_web.h"
#include "light_sensor.h"
#include "sound_sensor.h"
#include "co2_scd41.h"
#include "probe_temp.h"
#include "current_ct.h"

// ── Pinagem AirQ / analisador de AC (ESP32-C3 SuperMini) ─────────────────────
// Todos os periféricos abaixo são opcionais e detectados em runtime.
//   GPIO0  livre (ADC1)          GPIO1  TC corrente (ADC1)    GPIO2  livre (strapping)
//   GPIO3  TEMT6000 (ADC1)       GPIO4  sonda EXT (1-Wire)    GPIO5  INMP441 SD
//   GPIO6/7 I2C (AHT21, ENS160, SCD41)                       GPIO8  LED  GPIO9 BOOT
//   GPIO10 sonda SUP (1-Wire)    GPIO20 INMP441 SCK           GPIO21 INMP441 WS
// ADC só em ADC1 (GPIO0–4): ADC2 não funciona com WiFi ligado.
#ifndef DEFAULT_LIGHT_PIN
#define DEFAULT_LIGHT_PIN 3
#endif
#ifndef CT_PIN
#define CT_PIN 1
#endif
#ifndef PROBE_EXT_PIN
#define PROBE_EXT_PIN 4
#endif
#ifndef PROBE_SUP_PIN
#define PROBE_SUP_PIN 10
#endif
#ifndef MIC_SD_PIN
#define MIC_SD_PIN 5
#endif
#ifndef MIC_SCK_PIN
#define MIC_SCK_PIN 20
#endif
#ifndef MIC_WS_PIN
#define MIC_WS_PIN 21
#endif
// ── Robustez do nó ultrassônico ──────────────────────────────────────────────
// Watchdog do loop: travou (NewPing, rádio, I2C) → reinicia sozinho.
#ifndef LOOP_WDT_TIMEOUT_S
#define LOOP_WDT_TIMEOUT_S 60
#endif
// Já entregou por unicast alguma vez e passou este tempo sem nenhuma entrega
// confirmada → reinicia (rádio preso). 0 desativa.
#ifndef LINK_LOSS_RESTART_S
#define LINK_LOSS_RESTART_S (6UL * 3600UL)
#endif
// Sem gateway conhecido: HELLO periódico para o gateway responder com ACK.
#ifndef GW_DISCOVER_S
#define GW_DISCOVER_S 300
#endif
// Limite de "fonte baixa" em décimos de V (padrão = bateria 3,2 V; fonte 5 V → 45).
#ifndef NODE_VBAT_LOW
#define NODE_VBAT_LOW VBAT_LOW_THRESHOLD
#endif
// DS18B20 junto ao sensor para compensar a velocidade do som. -1 = sem sonda
// (conversão fixa do NewPing, comportamento antigo).
#ifndef US_TEMP_PIN
#define US_TEMP_PIN -1
#endif
// Temperatura usada quando a sonda está configurada mas sem leitura recente.
#ifndef US_TEMP_DEFAULT_C
#define US_TEMP_DEFAULT_C 25.0f
#endif
#define US_TEMP_MAX_AGE_MS (10UL * 60UL * 1000UL)
// Sensor I2C de temperatura (HTU21D/HD21D 0x40 ou SHT3x 0x44, SDA G6 / SCL G7) como fonte
// da compensação; tem prioridade sobre a DS18B20. 0 = não procurar.
#ifndef US_TEMP_I2C
#define US_TEMP_I2C 0
#endif
#define US_TEMP_ANY (US_TEMP_PIN >= 0 || US_TEMP_I2C)
// ── Nó a bateria (deep sleep) ────────────────────────────────────────────────
// NODE_BATTERY=1: cada despertar mede, decide se transmite e volta a dormir; o
// rádio só liga quando há algo a enviar. Estado entre ciclos fica na RTC.
// Só vale para nó ultrassônico (num_sensors 1 ou 2); relay/ANI ignoram.
#ifndef NODE_BATTERY
#define NODE_BATTERY 0
#endif
#ifndef BAT_SLEEP_S
#define BAT_SLEEP_S 600              // período de medição (10 min)
#endif
#ifndef BAT_HEARTBEAT_CYCLES
#define BAT_HEARTBEAT_CYCLES 3       // sem mudança: reenvia a cada N ciclos (30 min)
#endif
#ifndef SENSOR_PWR_PIN
#define SENSOR_PWR_PIN -1            // GPIO que liga a alimentação dos sensores (HIGH = ligado)
#endif
#ifndef SENSOR_PWR_SETTLE_MS
#define SENSOR_PWR_SETTLE_MS 150     // HC-SR04/JSN estabilizam após energizar
#endif
// Partida suave dos sensores: G5 em PWM com duty crescente por SENSOR_SOFTSTART_MS antes
// de fechar a chave. Carrega os capacitores do boost aos poucos; sem isso o pico de partida
// derruba uma célula fraca e o ESP reinicia antes de transmitir. 0 = liga direto.
#ifndef SENSOR_SOFTSTART_MS
#define SENSOR_SOFTSTART_MS 20
#endif
#ifndef BAT_RX_WINDOW_MS
#define BAT_RX_WINDOW_MS 40          // escuta CMD_CONFIG/RESTART após transmitir
#endif
#ifndef BAT_HELLO_WAIT_MS
#define BAT_HELLO_WAIT_MS 200        // espera o ACK do HELLO para aprender o gateway
#endif
#ifndef BAT_WDT_S
#define BAT_WDT_S 10                 // ciclo acordado travou → reinicia (vira 1º boot)
#endif
// Corte por subtensão (Li-ion): abaixo de BAT_CUTOFF décimos de V o nó avisa uma vez
// e passa a só checar a pilha a cada BAT_CUTOFF_SLEEP_S, sem sensor nem rádio.
// Volta ao normal quando a pilha passa de BAT_CUTOFF + 0,2 V (recarregada). 0 = desativado.
#ifndef BAT_CUTOFF
#define BAT_CUTOFF 0
#endif
// Corte só depois de BAT_CUTOFF_CONFIRM ciclos seguidos abaixo do limite: uma leitura
// ruim (divisor de alta impedância, mau contato) não derruba o nó por 6 h.
#ifndef BAT_CUTOFF_CONFIRM
#define BAT_CUTOFF_CONFIRM 3
#endif
#ifndef BAT_CUTOFF_SLEEP_S
#define BAT_CUTOFF_SLEEP_S 21600     // 6 h
#endif
// ── Modos de funcionamento (nó a bateria) ────────────────────────────────────
//   NORMAL: mede a cada BAT_SLEEP_S, envia só com mudança, erro novo ou heartbeat.
//   TESTE : mede e envia a cada TEST_PERIOD_S, sempre, com diagnóstico no campo
//           "reserved": bits 0–2 = amostras válidas (0–5), bits 3–6 = motivo do último
//           boot (esp_reset_reason: 1 power-on, 2 pino EN/RESET, 3 software, 4 panic,
//           5–7 watchdog, 8 deep sleep, 9 queda de tensão), bit 7 = sensor religado
//           por ECHO preso.
// Depois de ligar ou de um RESET o nó fica TEST_BOOT_CYCLES ciclos em TESTE e volta
// sozinho ao NORMAL (instalação/bancada). NODE_TEST_MODE=1 fixa o TESTE.
#ifndef NODE_TEST_MODE
#define NODE_TEST_MODE 0
#endif
#ifndef TEST_PERIOD_S
#define TEST_PERIOD_S 30
#endif
// Leitura com TRIG compartilhado: 0 = sequencial (um sensor por vez, NewPing — padrão),
// 1 = simultânea (us_dual_echo, um disparo para os dois).
#ifndef US_DUAL_READ
#define US_DUAL_READ 0
#endif
#ifndef TEST_BOOT_CYCLES
#define TEST_BOOT_CYCLES 20          // 20 × 30 s = 10 min
#endif
#include "rgb_led.h"
#include <WebServer.h>
#include <DNSServer.h>

static const char *TAG = "node";

// ── State ────────────────────────────────────────────────────────────────────

static node_config_t g_cfg;
static uint16_t      g_seq = 0;
// Nó a bateria: tensão lida uma vez por ciclo, em repouso (sensores e rádio desligados),
// e repetida em todos os pacotes. INT8_MIN = sem cache (lê na hora).
static int8_t        g_vbat_cache = INT8_MIN;

// Deferred config-save flag — set in ESP-NOW callback, processed in loop()
static volatile bool g_config_save_pending = false;

// ANI-01 captive portal (only active in AIR_QUALITY mode)
static AniReading    g_last_ani   = {};
static uint32_t      g_last_ani_ms = 0;   // millis() of last captive-portal refresh
static LightReading  g_last_light = {};   // TEMT6000 ambient light (ANI/AirQ node)
static SoundReading  g_last_sound = {};   // INMP441 ambient noise (ANI/AirQ node)
static Co2Reading    g_last_co2   = {};   // SCD41 CO2 real (opcional)
static CurrentReading g_last_ct   = {};   // TC da condensadora (opcional)
static ProbeReading  g_last_probe[PROBE_COUNT] = {};   // sondas DS18B20 EXT / SUP
static WebServer     g_httpd(80);

static bool          g_ever_delivered    = false;   // já houve entrega unicast confirmada
static uint32_t      g_last_delivered_ms = 0;
static float         g_air_temp_c        = US_TEMP_DEFAULT_C;
static uint32_t      g_air_temp_ms       = 0;       // 0 = nunca leu a sonda
static DNSServer     g_dns;

static void send_hello(bool from_button = false);
static void send_relay_env(float temp_c, float hum_pct);

// Relay mode: track seen seq numbers to avoid re-forwarding duplicates
#define RELAY_SEEN_SIZE 32
static uint32_t s_relay_seen[RELAY_SEEN_SIZE];
static uint8_t  s_relay_seen_idx = 0;

#ifndef RELAY_BTN_PIN
#if defined(CONFIG_IDF_TARGET_ESP32C3)
#define RELAY_BTN_PIN 9
#else
#define RELAY_BTN_PIN 2
#endif
#endif

#ifndef RELAY_BTN_ACTIVE_LEVEL
#if defined(CONFIG_IDF_TARGET_ESP32C3)
#define RELAY_BTN_ACTIVE_LEVEL LOW
#else
#define RELAY_BTN_ACTIVE_LEVEL HIGH
#endif
#endif

#ifndef RELAY_I2C_SDA_PIN
#if defined(CONFIG_IDF_TARGET_ESP32C3)
#define RELAY_I2C_SDA_PIN 6
#define RELAY_I2C_SCL_PIN 7
#else
#define RELAY_I2C_SDA_PIN 21
#define RELAY_I2C_SCL_PIN 22
#endif
#endif

#ifndef RELAY_I2C_SCL_PIN
#if defined(CONFIG_IDF_TARGET_ESP32C3)
#define RELAY_I2C_SCL_PIN 7
#else
#define RELAY_I2C_SCL_PIN 22
#endif
#endif

#ifndef RELAY_I2C_ADDR_SHT3X
#define RELAY_I2C_ADDR_SHT3X 0x44
#endif

#ifndef RELAY_I2C_ADDR_HD21D
#define RELAY_I2C_ADDR_HD21D 0x40
#endif

#ifndef RELAY_I2C_CLOCK_HZ
#define RELAY_I2C_CLOCK_HZ 50000
#endif

typedef enum {
    RELAY_I2C_NONE = 0,
    RELAY_I2C_SHT3X,
    RELAY_I2C_HD21D,
} relay_i2c_sensor_t;

typedef struct {
    bool     button_last;
    bool     button_pressed;
    uint32_t button_press_ms;
    uint32_t last_led_pulse_ms;
    uint32_t led_off_deadline_ms;
    uint32_t last_i2c_read_ms;
    bool     i2c_ready;
    relay_i2c_sensor_t i2c_sensor;
} relay_aux_state_t;

static relay_aux_state_t g_relay_aux = {};

static bool relay_led_conflict(void) {
    return (g_cfg.num_sensors == 0) && (DEFAULT_LED_PIN == RELAY_BTN_PIN);
}

static bool relay_button_pressed_now(void) {
    return digitalRead(RELAY_BTN_PIN) == RELAY_BTN_ACTIVE_LEVEL;
}

// ── Helpers ───────────────────────────────────────────────────────────────────

static void led_set(bool on) {
    if (!g_cfg.led_enabled) return;
    if (relay_led_conflict()) return;
#if DEFAULT_LED_ACTIVE_LOW
    digitalWrite(DEFAULT_LED_PIN, on ? LOW : HIGH);
#else
    digitalWrite(DEFAULT_LED_PIN, on ? HIGH : LOW);
#endif
}

static void led_blink(int count, int ms) {
    for (int i = 0; i < count; i++) {
        led_set(true);  delay(ms);
        led_set(false); delay(ms);
    }
}

// Ajuste fino da leitura da pilha (tolerância dos resistores / ADC): tensão real ÷ lida.
#ifndef VBAT_CAL
#define VBAT_CAL 1.0f
#endif
static int8_t read_vbat(void) {
    if (!g_cfg.vbat_enabled) return -1;
    if (g_vbat_cache != INT8_MIN) return g_vbat_cache;
    // ADC calibrado (mV) — média de 8 amostras para reduzir ruído
    // vbat_div=1: direct connection; vbat_div=2: equal-resistor voltage divider
    // 4 warm-up reads first: allows ADC sampling capacitor to charge fully,
    // critical when source impedance is high (e.g. 100k–1M resistor divider)
    for (int i = 0; i < 4; i++) { analogReadMilliVolts(g_cfg.vbat_pin); delayMicroseconds(200); }
    uint32_t sum = 0;
    for (int i = 0; i < 8; i++) { sum += analogReadMilliVolts(g_cfg.vbat_pin); delayMicroseconds(200); }
    float div = (float)(g_cfg.vbat_div > 0 ? g_cfg.vbat_div : 1);
    float v = (sum / 8.0f) / 1000.0f * div * VBAT_CAL;
    return (int8_t)roundf(v * 10.0f);  // tenths of V, rounded
}

static bool relay_seen(uint16_t node_id, uint16_t seq) {
    uint32_t key = ((uint32_t)node_id << 16) | seq;
    for (int i = 0; i < RELAY_SEEN_SIZE; i++) {
        if (s_relay_seen[i] == key) {
            return true;
        }
    }
    s_relay_seen[s_relay_seen_idx % RELAY_SEEN_SIZE] = key;
    s_relay_seen_idx++;
    return false;
}

static bool relay_i2c_read_sht3x(float *temp_c, float *hum_pct) {
    Wire.beginTransmission(RELAY_I2C_ADDR_SHT3X);
    Wire.write(0x24);  // high repeatability
    Wire.write(0x00);  // clock stretching disabled
    if (Wire.endTransmission() != 0) {
        return false;
    }

    delay(20);  // conversion time (single-shot)

    if (Wire.requestFrom((uint8_t)RELAY_I2C_ADDR_SHT3X, (uint8_t)6) != 6) {
        return false;
    }

    uint16_t raw_t  = ((uint16_t)Wire.read() << 8) | Wire.read();
    (void)Wire.read();  // crc temp
    uint16_t raw_rh = ((uint16_t)Wire.read() << 8) | Wire.read();
    (void)Wire.read();  // crc rh

    *temp_c  = -45.0f + 175.0f * ((float)raw_t / 65535.0f);
    *hum_pct = 100.0f * ((float)raw_rh / 65535.0f);
    return true;
}

static bool relay_i2c_read_hd21d(float *temp_c, float *hum_pct) {
    // Temperature command (no hold master)
    Wire.beginTransmission(RELAY_I2C_ADDR_HD21D);
    Wire.write(0xF3);
    if (Wire.endTransmission() != 0) {
        return false;
    }
    delay(60);
    if (Wire.requestFrom((uint8_t)RELAY_I2C_ADDR_HD21D, (uint8_t)3) != 3) {
        return false;
    }
    uint16_t raw_t = ((uint16_t)Wire.read() << 8) | Wire.read();
    (void)Wire.read(); // crc
    raw_t &= 0xFFFC;

    // Humidity command (no hold master)
    Wire.beginTransmission(RELAY_I2C_ADDR_HD21D);
    Wire.write(0xF5);
    if (Wire.endTransmission() != 0) {
        return false;
    }
    delay(20);
    if (Wire.requestFrom((uint8_t)RELAY_I2C_ADDR_HD21D, (uint8_t)3) != 3) {
        return false;
    }
    uint16_t raw_rh = ((uint16_t)Wire.read() << 8) | Wire.read();
    (void)Wire.read(); // crc
    raw_rh &= 0xFFFC;

    *temp_c  = -46.85f + 175.72f * ((float)raw_t / 65536.0f);
    *hum_pct = -6.0f + 125.0f * ((float)raw_rh / 65536.0f);
    if (*hum_pct < 0.0f) *hum_pct = 0.0f;
    if (*hum_pct > 100.0f) *hum_pct = 100.0f;
    return true;
}

static uint8_t relay_i2c_probe_addr(uint8_t addr) {
    Wire.beginTransmission(addr);
    return Wire.endTransmission();
}

static void relay_i2c_bus_recovery(void) {
    pinMode(RELAY_I2C_SDA_PIN, INPUT_PULLUP);
    pinMode(RELAY_I2C_SCL_PIN, INPUT_PULLUP);

    int sda_before = digitalRead(RELAY_I2C_SDA_PIN);
    int scl_before = digitalRead(RELAY_I2C_SCL_PIN);
    Serial.printf("I2C idle before recovery: sda=%d scl=%d\n", sda_before, scl_before);

    if (sda_before == HIGH && scl_before == HIGH) {
        return;
    }

    // Common I2C recovery: 9 SCL pulses while SDA released, then STOP
    pinMode(RELAY_I2C_SCL_PIN, OUTPUT_OPEN_DRAIN);
    digitalWrite(RELAY_I2C_SCL_PIN, HIGH);
    delayMicroseconds(10);
    for (int i = 0; i < 9; i++) {
        digitalWrite(RELAY_I2C_SCL_PIN, LOW);
        delayMicroseconds(10);
        digitalWrite(RELAY_I2C_SCL_PIN, HIGH);
        delayMicroseconds(10);
    }

    pinMode(RELAY_I2C_SDA_PIN, OUTPUT_OPEN_DRAIN);
    digitalWrite(RELAY_I2C_SDA_PIN, LOW);
    delayMicroseconds(10);
    digitalWrite(RELAY_I2C_SCL_PIN, HIGH);
    delayMicroseconds(10);
    digitalWrite(RELAY_I2C_SDA_PIN, HIGH);
    delayMicroseconds(10);

    pinMode(RELAY_I2C_SDA_PIN, INPUT_PULLUP);
    pinMode(RELAY_I2C_SCL_PIN, INPUT_PULLUP);
    Serial.printf("I2C idle after recovery: sda=%d scl=%d\n",
                  digitalRead(RELAY_I2C_SDA_PIN),
                  digitalRead(RELAY_I2C_SCL_PIN));
}

static void relay_aux_init(void) {
    pinMode(RELAY_BTN_PIN, RELAY_BTN_ACTIVE_LEVEL == LOW ? INPUT_PULLUP : INPUT);
    g_relay_aux.button_last = relay_button_pressed_now();
    g_relay_aux.button_pressed = false;

    // On an ANI node the I2C bus belongs to the ENS160+AHT21 (ani_sensor.cpp).
    // relay_aux must NOT touch it: its blocking full-bus scan stalls boot ~126 s
    // and its bus recovery / Wire.begin() corrupt the ANI bus state. Keep only the
    // button + status LED + keepalive here; skip all aux-I2C work.
    if (g_cfg.sensor_type == SENSOR_TYPE_AIR_QUALITY) {
        g_relay_aux.i2c_ready  = false;
        g_relay_aux.i2c_sensor = RELAY_I2C_NONE;
        Serial.printf("RELAY_AUX btn=%d active=%s i2c=skipped(ANI owns bus) led_conflict=%s\n",
                      RELAY_BTN_PIN,
                      RELAY_BTN_ACTIVE_LEVEL == LOW ? "LOW" : "HIGH",
                      relay_led_conflict() ? "yes" : "no");
        return;
    }

    relay_i2c_bus_recovery();
    pinMode(RELAY_I2C_SDA_PIN, INPUT_PULLUP);
    pinMode(RELAY_I2C_SCL_PIN, INPUT_PULLUP);
    Wire.begin(RELAY_I2C_SDA_PIN, RELAY_I2C_SCL_PIN);
    Wire.setClock(RELAY_I2C_CLOCK_HZ);
    delay(50);
    uint8_t err_htu = relay_i2c_probe_addr(RELAY_I2C_ADDR_HD21D);
    uint8_t err_sht = relay_i2c_probe_addr(RELAY_I2C_ADDR_SHT3X);
    if (err_htu == 0) {
        g_relay_aux.i2c_ready = true;
        g_relay_aux.i2c_sensor = RELAY_I2C_HD21D;
    } else {
        if (err_sht == 0) {
            g_relay_aux.i2c_ready = true;
            g_relay_aux.i2c_sensor = RELAY_I2C_SHT3X;
        } else {
            g_relay_aux.i2c_ready = false;
            g_relay_aux.i2c_sensor = RELAY_I2C_NONE;
        }
    }

    const char *sensor_name = (g_relay_aux.i2c_sensor == RELAY_I2C_HD21D) ? "hd21d" :
                              (g_relay_aux.i2c_sensor == RELAY_I2C_SHT3X) ? "sht3x" : "none";

    // I2C bus scan — list all responding addresses for diagnostics
    Serial.printf("I2C cfg: clock=%luHz probe_0x40=%u probe_0x44=%u\n",
                  (unsigned long)RELAY_I2C_CLOCK_HZ,
                  (unsigned)err_htu,
                  (unsigned)err_sht);
    Serial.printf("I2C scan (sda=%d scl=%d): ", RELAY_I2C_SDA_PIN, RELAY_I2C_SCL_PIN);
    bool i2c_any = false;
    for (uint8_t addr = 1; addr < 127; addr++) {
        if (relay_i2c_probe_addr(addr) == 0) {
            Serial.printf("0x%02X ", addr);
            i2c_any = true;
        }
    }
    if (!i2c_any) Serial.printf("none");
    Serial.printf("\n");

    ESP_LOGI(TAG, "Relay aux: btn=%d i2c(sda=%d scl=%d) sensor=%s detected=%s",
             RELAY_BTN_PIN,
             RELAY_I2C_SDA_PIN,
             RELAY_I2C_SCL_PIN,
             sensor_name,
             g_relay_aux.i2c_ready ? "yes" : "no");
    Serial.printf("RELAY_AUX btn=%d active=%s i2c_sda=%d i2c_scl=%d sensor=%s detected=%s led_conflict=%s\n",
                  RELAY_BTN_PIN,
                  RELAY_BTN_ACTIVE_LEVEL == LOW ? "LOW" : "HIGH",
                  RELAY_I2C_SDA_PIN,
                  RELAY_I2C_SCL_PIN,
                  sensor_name,
                  g_relay_aux.i2c_ready ? "yes" : "no",
                  relay_led_conflict() ? "yes" : "no");
}

#if US_TEMP_I2C
static relay_i2c_sensor_t s_air_i2c = RELAY_I2C_NONE;

// Sensor I2C de temperatura do ar para a compensação (mesmos drivers do relay).
static void air_i2c_init(void) {
    relay_i2c_bus_recovery();
    Wire.begin(RELAY_I2C_SDA_PIN, RELAY_I2C_SCL_PIN);
    Wire.setClock(RELAY_I2C_CLOCK_HZ);
    delay(50);
    if (relay_i2c_probe_addr(RELAY_I2C_ADDR_HD21D) == 0)      s_air_i2c = RELAY_I2C_HD21D;
    else if (relay_i2c_probe_addr(RELAY_I2C_ADDR_SHT3X) == 0) s_air_i2c = RELAY_I2C_SHT3X;
    ESP_LOGI(TAG, "temperatura I2C (sda=%d scl=%d): %s", RELAY_I2C_SDA_PIN, RELAY_I2C_SCL_PIN,
             s_air_i2c == RELAY_I2C_HD21D ? "HTU21D/HD21D 0x40" :
             s_air_i2c == RELAY_I2C_SHT3X ? "SHT3x 0x44" : "nenhum");
}
#endif

static void relay_aux_tick(void) {
    uint32_t now = millis();
    static uint32_t last_keepalive_ms = 0;
    static int last_btn_raw = -1;

    // Periodic HELLO keepalive every 60s — keeps node online in bridge/HA
    if (now - last_keepalive_ms >= 60000) {
        last_keepalive_ms = now;
        send_hello(false);
    }

    // non-blocking status pulse: 30 ms every 2 s
    if (now - g_relay_aux.last_led_pulse_ms >= 2000) {
        g_relay_aux.last_led_pulse_ms = now;
        g_relay_aux.led_off_deadline_ms = now + 30;
        led_set(true);
    }
    if (g_relay_aux.led_off_deadline_ms != 0 && now >= g_relay_aux.led_off_deadline_ms) {
        g_relay_aux.led_off_deadline_ms = 0;
        led_set(false);
    }

    // button: short press -> HELLO, long press (>=5s) -> restart
    int raw = digitalRead(RELAY_BTN_PIN);
    bool pressed = relay_button_pressed_now();
    if (raw != last_btn_raw) {
        last_btn_raw = raw;
        Serial.printf("BTN raw=%d pressed=%d active=%s\n",
                      raw, pressed ? 1 : 0,
                      RELAY_BTN_ACTIVE_LEVEL == LOW ? "LOW" : "HIGH");
    }
    if (pressed && !g_relay_aux.button_last) {
        g_relay_aux.button_press_ms = now;
        g_relay_aux.button_pressed = true;
    }
    if (!pressed && g_relay_aux.button_last && g_relay_aux.button_pressed) {
        uint32_t dt = now - g_relay_aux.button_press_ms;
        g_relay_aux.button_pressed = false;
        if (dt >= 5000) {
            ESP_LOGW(TAG, "Relay button long-press (%lums): restart", (unsigned long)dt);
            delay(100);
            esp_restart();
        } else if (dt >= 40) {
            ESP_LOGI(TAG, "Relay button short-press (%lums): HELLO", (unsigned long)dt);
            send_hello(true);
        }
    }
    g_relay_aux.button_last = pressed;

    // optional local I2C telemetry log every 30s
    if (g_relay_aux.i2c_ready && (now - g_relay_aux.last_i2c_read_ms >= 30000)) {
        g_relay_aux.last_i2c_read_ms = now;
        float temp_c = 0.0f, hum = 0.0f;
        bool ok = false;
        if (g_relay_aux.i2c_sensor == RELAY_I2C_HD21D) {
            ok = relay_i2c_read_hd21d(&temp_c, &hum);
        } else if (g_relay_aux.i2c_sensor == RELAY_I2C_SHT3X) {
            ok = relay_i2c_read_sht3x(&temp_c, &hum);
        }

        if (ok) {
            const char *sensor_name = (g_relay_aux.i2c_sensor == RELAY_I2C_HD21D) ? "HD21D" : "SHT3x";
            ESP_LOGI(TAG, "Relay I2C %s: T=%.1fC RH=%.1f%%", sensor_name, temp_c, hum);
            send_relay_env(temp_c, hum);
        } else {
            ESP_LOGW(TAG, "Relay I2C read failed");
        }
    }
}

// ── Build & send a packet ─────────────────────────────────────────────────────

// Envio dos pacotes do próprio nó: unicast ao gateway quando conhecido (com
// fallback broadcast). O repasse de relay continua em broadcast (espnow_send).
static void node_tx(const espnow_packet_t *pkt) {
    if (espnow_send_gw(pkt)) {
        g_ever_delivered    = true;
        g_last_delivered_ms = millis();
    }
}

static void send_packet(uint8_t type, uint8_t sensor_id, uint16_t distance_cm, uint8_t percent) {
    espnow_packet_t pkt = {};
    pkt.version     = PROTO_VERSION;
    pkt.type        = type;
    pkt.node_id     = g_cfg.node_id;
    pkt.sensor_id   = sensor_id;
    pkt.ttl         = g_cfg.ttl_max;
    pkt.seq         = g_seq++;
    pkt.distance_cm = distance_cm;
    pkt.rssi        = 0; // filled by receiver
    pkt.vbat        = read_vbat();
    pkt.flags       = 0;
    pkt.reserved    = percent;

    if (pkt.vbat != -1 && pkt.vbat < NODE_VBAT_LOW)
        pkt.flags |= FLAG_LOW_BATTERY;
    if (distance_cm == DISTANCE_ERROR)
        pkt.flags |= FLAG_SENSOR_ERROR;

    node_tx(&pkt);

    led_blink(1, 30);
    ESP_LOGI(TAG, "TX type=0x%02X sid=%d dist=%d seq=%d", type, sensor_id, distance_cm, pkt.seq - 1);
}

static void send_hello(bool from_button) {
    espnow_packet_t pkt = {};
    pkt.version     = PROTO_VERSION;
    pkt.type        = PKT_HELLO;
    pkt.node_id     = g_cfg.node_id;
    pkt.sensor_id   = 0;
    pkt.ttl         = g_cfg.ttl_max;
    pkt.seq         = g_seq++;
    pkt.distance_cm = g_cfg.num_sensors;  // reuse field to carry num_sensors in HELLO
    pkt.vbat        = read_vbat();
    if (from_button) pkt.flags |= FLAG_BTN_HELLO;
    node_tx(&pkt);
    ESP_LOGI(TAG, "TX HELLO node_id=0x%04X num_sensors=%d btn=%d", g_cfg.node_id, g_cfg.num_sensors, from_button);
}

// Send relay I2C env telemetry as a HEARTBEAT with sensor_id=SENSOR_ID_ENV.
// Encoding: distance_cm = (int)(temp_c*10)+1000, reserved = hum% (uint8).
static void send_relay_env(float temp_c, float hum_pct) {
    espnow_packet_t pkt = {};
    pkt.version     = PROTO_VERSION;
    pkt.type        = PKT_HEARTBEAT;
    pkt.node_id     = g_cfg.node_id;
    pkt.sensor_id   = SENSOR_ID_ENV;
    pkt.ttl         = g_cfg.ttl_max;
    pkt.seq         = g_seq++;
    int enc = (int)(temp_c * 10.0f) + 1000;
    pkt.distance_cm = (uint16_t)(enc < 0 ? 0 : enc > 65000 ? 65000 : enc);
    float h = hum_pct < 0.0f ? 0.0f : hum_pct > 100.0f ? 100.0f : hum_pct;
    pkt.reserved    = (uint8_t)h;
    pkt.vbat        = read_vbat();
    node_tx(&pkt);
    ESP_LOGI(TAG, "TX ENV T=%.1f H=%.0f enc=%u hum=%u", temp_c, hum_pct, pkt.distance_cm, pkt.reserved);
}

// ── Receive callback ──────────────────────────────────────────────────────────

static void on_recv(const espnow_packet_t *pkt, const uint8_t *src_mac) {
    // Update neighbor table
    mesh_update_neighbor(pkt->node_id, src_mac, pkt->rssi, pkt->ttl);

    // ACK direto do gateway ao nosso HELLO → aprende o MAC e passa a unicast
    if (pkt->type == PKT_ACK && pkt->node_id == g_cfg.node_id && !(pkt->flags & FLAG_IS_RELAY)) {
        espnow_set_gateway(src_mac);
        return;
    }

    // Commands addressed to us
    if (pkt->node_id == g_cfg.node_id || pkt->node_id == 0xFFFF) {
        if (pkt->type == PKT_CMD_RESTART) {
            ESP_LOGI(TAG, "CMD_RESTART received");
            delay(100);
            esp_restart();
        }
        else if (pkt->type == PKT_CMD_CONFIG) {
            ESP_LOGI(TAG, "CMD_CONFIG received, scheduling save...");
            // Gateway encodes vbat config in spare fields:
            //   pkt->sensor_id  → vbat_pin     (0 = don't update)
            //   pkt->reserved   → vbat_enabled  (0=unchanged, 1=false, 2=true)
            //   pkt->distance_cm low byte  → vbat_div    (0 = don't update)
            //   pkt->distance_cm high byte → num_sensors (0,1,2) when FLAG_CFG_NUM_SENSORS is set
            if (pkt->sensor_id > 0)
                g_cfg.vbat_pin = pkt->sensor_id;
            if (pkt->reserved != 0)
                g_cfg.vbat_enabled = (pkt->reserved == 2);
            uint8_t cfg_vbat_div = (uint8_t)(pkt->distance_cm & 0xFF);
            if (cfg_vbat_div > 0 && cfg_vbat_div <= 8)
                g_cfg.vbat_div = cfg_vbat_div;

            if (pkt->flags & FLAG_CFG_NUM_SENSORS) {
                uint8_t cfg_num_sensors = (uint8_t)((pkt->distance_cm >> 8) & 0xFF);
                if (cfg_num_sensors <= 2) {
                    g_cfg.num_sensors = cfg_num_sensors;
                    g_cfg.sensor[0].enabled = (cfg_num_sensors >= 1);
                    g_cfg.sensor[1].enabled = (cfg_num_sensors >= 2);
                }
            }
            // Defer NVS write to loop() — NVS must not be called from WiFi task
            g_config_save_pending = true;
        }
    }

    // Relay: forward packets from other nodes if TTL > 0 and not already seen.
    // Active when num_sensors==0 (relay-only) OR relay_enabled flag is set (ANI sensor+relay).
    if (g_cfg.num_sensors == 0 || g_cfg.relay_enabled) {
        if (pkt->node_id != g_cfg.node_id && pkt->ttl > 0) {
            if (!relay_seen(pkt->node_id, pkt->seq)) {
                espnow_packet_t relay_pkt = *pkt;
                relay_pkt.ttl--;
                relay_pkt.flags |= FLAG_IS_RELAY;
                espnow_send(&relay_pkt);
                ESP_LOGD(TAG, "Relay: 0x%04X seq=%d ttl=%d", pkt->node_id, pkt->seq, relay_pkt.ttl);
            }
        }
    }
}

// ── ANI-01 air quality tick ───────────────────────────────────────────────────

// Local measurement cadence for the captive portal. Decoupled from the (slower)
// ESP-NOW send cadence so the local page stays "live" without adding radio traffic.
#define ANI_MEASURE_MS 8000

// Envia um canal extra AirQ/AC (SENSOR_ID_0xF0..0xF6) como HEARTBEAT.
// Canal nunca visto e sem leitura → não envia (a bridge só cria a entidade no HA
// quando o periférico existe). Canal já visto que deixa de ler → DISTANCE_ERROR.
static void send_ext_pkt(uint8_t sid, bool valid, uint32_t value, uint8_t extra);

static void send_ext(uint8_t sid, bool valid, uint32_t value, uint8_t extra) {
    static bool seen[8] = {};
    uint8_t idx = (uint8_t)(sid - SENSOR_ID_CO2);
    if (idx >= 8) return;
    if (!valid && !seen[idx]) return;
    if (valid) seen[idx] = true;
    send_ext_pkt(sid, valid, value, extra);
}

// Sem o filtro "só depois da 1ª leitura válida": o erro chega ao servidor mesmo
// quando a sonda nunca respondeu (sonda ausente/mal ligada vira diagnóstico).
static void send_ext_pkt(uint8_t sid, bool valid, uint32_t value, uint8_t extra) {
    espnow_packet_t pkt = {};
    pkt.version     = PROTO_VERSION;
    pkt.type        = PKT_HEARTBEAT;
    pkt.node_id     = g_cfg.node_id;
    pkt.sensor_id   = sid;
    pkt.ttl         = g_cfg.ttl_max;
    pkt.seq         = g_seq++;
    pkt.distance_cm = valid ? (uint16_t)(value > 65000 ? 65000 : value) : DISTANCE_ERROR;
    pkt.reserved    = valid ? extra : 0;
    pkt.vbat        = read_vbat();
    pkt.flags       = valid ? 0 : FLAG_SENSOR_ERROR;
    node_tx(&pkt);
    delay(20);   // espaçar a rajada: broadcast ESP-NOW não tem ACK nem fila grande
}

static void ani_service_web(void) {
    g_dns.processNextRequest();
    g_httpd.handleClient();
}

static uint32_t temp_enc(float t) {
    int v = (int)lroundf(t * 10.0f) + 1000;
    return v < 0 ? 0 : (uint32_t)v;
}

static void ani_send_extras(const AniReading &r) {
    const ProbeReading &pe = g_last_probe[PROBE_EXT];
    const ProbeReading &ps = g_last_probe[PROBE_SUP];
    send_ext(SENSOR_ID_CO2,     g_last_co2.valid, g_last_co2.co2_ppm, 0);
    send_ext(SENSOR_ID_T_EXT,   pe.valid, temp_enc(pe.temp_c), 0);
    send_ext(SENSOR_ID_T_SUP,   ps.valid, temp_enc(ps.temp_c), 0);
    send_ext(SENSOR_ID_CURRENT, g_last_ct.valid, (uint32_t)lroundf(g_last_ct.amps * 100.0f), 0);
    send_ext(SENSOR_ID_LIGHT,   g_last_light.valid, g_last_light.lux, g_last_light.pct);
    float pk = g_last_sound.peak_db;
    send_ext(SENSOR_ID_SOUND,   g_last_sound.valid,
             (uint32_t)lroundf(fmaxf(g_last_sound.db_spl, 0.0f) * 10.0f),
             (uint8_t)(pk < 0 ? 0 : pk > 255 ? 255 : lroundf(pk)));
    send_ext(SENSOR_ID_VOC,     r.valid, r.tvoc, r.aqi);
    ESP_LOGI(TAG, "EXT TX co2=%u/%d ext=%.1f/%d sup=%.1f/%d I=%.2fA/%d db=%.1f/%d",
             g_last_co2.co2_ppm, g_last_co2.valid, pe.temp_c, pe.valid, ps.temp_c, ps.valid,
             g_last_ct.amps, g_last_ct.valid, g_last_sound.db_spl, g_last_sound.valid);
}

static void ani_tick(void) {
    static uint32_t last_measure_ms = 0;
    static uint32_t last_send_ms    = 0;
    static bool     first_tick      = true;
    uint32_t now = millis();

    uint32_t send_ms = (uint32_t)g_cfg.interval_send_s * 1000;
    if (send_ms == 0) send_ms = 120000;

    // Gate on the fast local cadence; the first tick runs immediately so the
    // captive portal and the first ESP-NOW packet have real values within seconds.
    if (!first_tick && now - last_measure_ms < ANI_MEASURE_MS) return;
    last_measure_ms = now;

    bool do_send = first_tick || (now - last_send_ms >= send_ms);
    first_tick = false;

    AniReading r = ani_read();
    g_last_ani    = r;     // always refresh captive portal (valid flag included)
    g_last_ani_ms = now;
    g_last_light  = light_read();   // TEMT6000 — refresh every local tick too
    ESP_LOGI(TAG, "LIGHT raw=%u mv=%umV lux=%u pct=%u%%",
             g_last_light.raw, g_last_light.mv, g_last_light.lux, g_last_light.pct);
    // Leituras lentas (~0.6 s no total): atender o portal entre elas para a página
    // não "congelar" durante o tick.
    g_last_sound  = sound_read();   // INMP441 — janela I2S (~0.35 s)
    ani_service_web();
    static uint8_t scd_retry = 0;   // SCD41 hot-plug: tentar de novo a cada ~2 min
    if (!scd41_present() && ++scd_retry >= 15) { scd_retry = 0; scd41_init(); }
    g_last_co2    = scd41_read();   // SCD41 — só se presente
    g_last_ct     = current_read(); // TC — janela 200 ms, só se presente
    ani_service_web();
    probe_tick();                   // DS18B20 — lê conversão anterior, pede a próxima
    for (int i = 0; i < PROBE_COUNT; i++) g_last_probe[i] = probe_get((ProbeId)i);

    // Canais extra (SCD41, sondas, TC, luz, som, VOC) não dependem do AHT21/ENS160.
    if (do_send) ani_send_extras(r);

    if (!r.valid) {
        ESP_LOGW(TAG, "ANI read failed");
        led_blink(3, 200);   // 3 blinks lentos = falha de leitura
        if (do_send) {
            last_send_ms = now;
            // Send error packet so bridge knows sensor is alive but failing
            espnow_packet_t pkt = {};
            pkt.version     = PROTO_VERSION;
            pkt.type        = PKT_SENSOR;
            pkt.node_id     = g_cfg.node_id;
            pkt.sensor_id   = 1;
            pkt.ttl         = g_cfg.ttl_max;
            pkt.seq         = g_seq++;
            pkt.distance_cm = DISTANCE_ERROR;
            pkt.vbat        = read_vbat();
            pkt.flags       = FLAG_SENSOR_ERROR | FLAG_IS_AIR_QUALITY;
            node_tx(&pkt);
        }
        return;
    }

    if (!do_send) return;   // valid reading already cached for the page; skip radio
    last_send_ms = now;

    // Packet 1: eco2 + aqi (PKT_SENSOR, sensor_id=1, FLAG_IS_AIR_QUALITY)
    {
        espnow_packet_t pkt = {};
        pkt.version     = PROTO_VERSION;
        pkt.type        = PKT_SENSOR;
        pkt.node_id     = g_cfg.node_id;
        pkt.sensor_id   = 1;
        pkt.ttl         = g_cfg.ttl_max;
        pkt.seq         = g_seq++;
        pkt.distance_cm = r.eco2;
        pkt.reserved    = r.aqi;
        pkt.vbat        = read_vbat();
        pkt.flags       = FLAG_IS_AIR_QUALITY;
        node_tx(&pkt);
        ESP_LOGI(TAG, "ANI TX eco2=%uppm aqi=%u", r.eco2, r.aqi);
    }

    // Packet 2: temp + hum (existing SENSOR_ID_ENV encoding, reuses send_relay_env)
    send_relay_env(r.temp_c, r.hum_pct);

    led_blink(1, 30);   // 1 blink curto = leitura enviada com sucesso
}

// ── Sensor loop ───────────────────────────────────────────────────────────────

// Velocidade do som pela temperatura do ar: c = 331,3 + 0,606·T m/s.
// Recalcula r.distance_cm a partir do tempo de eco; false = fora da faixa.
static bool us_compensate(UltrasonicReading &r, float t, uint8_t sid) {
    float c = 331.3f + 0.606f * t;
    uint32_t cm = (uint32_t)lroundf((float)r.echo_us * c / 20000.0f);
    if (cm < 2 || cm > HC_MAX_RANGE_CM) return false;
    ESP_LOGD(TAG, "S%d eco=%luus T=%.1fC %u→%lu cm", sid, (unsigned long)r.echo_us,
             t, r.distance_cm, (unsigned long)cm);
    r.distance_cm = (uint16_t)cm;
    return true;
}

static sensor_filter_t g_filters[2];
static uint16_t        g_last_sent_cm[2];
static uint32_t        g_last_measure_ms[2];
static uint32_t        g_last_send_ms[2];

static void sensor_tick(uint8_t idx) {
    if (!g_cfg.sensor[idx].enabled) return;

    uint32_t now        = millis();
    uint32_t measure_ms = (uint32_t)g_cfg.interval_measure_s * 1000;
    uint32_t send_ms    = (uint32_t)g_cfg.interval_send_s    * 1000;
    if (measure_ms == 0) measure_ms = DEFAULT_MEASURE_S * 1000;
    if (send_ms    == 0) send_ms    = DEFAULT_SEND_S    * 1000;

    if (now - g_last_measure_ms[idx] < measure_ms) return;
    g_last_measure_ms[idx] = now;

    uint8_t sid = idx + 1;

    // TRIG compartilhado (node_reservatorio_2U): o outro sensor disparou junto com as
    // leituras anteriores; espera o eco dele terminar antes de disparar de novo.
    static uint32_t s_last_read_ms = 0;
    uint8_t other = idx ^ 1;
    if (g_cfg.num_sensors == 2 &&
        g_cfg.sensor[other].trig_pin == g_cfg.sensor[idx].trig_pin &&
        millis() - s_last_read_ms < 60) {
        delay(60);
    }

    UltrasonicReading r = us_dist_cm(
        g_cfg.sensor[idx].trig_pin,
        g_cfg.sensor[idx].echo_pin,
        5, 0, HC_MAX_RANGE_CM
    );
    s_last_read_ms = millis();

    if (!r.valid) {
        // Send error packet only once per send interval to avoid flooding
        if (now - g_last_send_ms[idx] >= send_ms) {
            g_last_send_ms[idx] = now;
            send_packet(PKT_SENSOR, sid, DISTANCE_ERROR, 0);
            Serial.printf("S%d dist: ERR\n", sid);
        }
        // Forget last good value: heartbeat_tick() skips DISTANCE_ERROR, so a dead
        // sensor stops being reported as a frozen level. Next valid read resends.
        g_last_sent_cm[idx] = DISTANCE_ERROR;
        return;
    }

#if US_TEMP_ANY
    // Com sonda configurada a escala é sempre esta (sem leitura recente → US_TEMP_DEFAULT_C),
    // para o nó não alternar entre duas conversões.
    {
        float t = (g_air_temp_ms && now - g_air_temp_ms < US_TEMP_MAX_AGE_MS)
                  ? g_air_temp_c : US_TEMP_DEFAULT_C;
        if (!us_compensate(r, t, sid)) return;
    }
#endif

    // Layer 1-2: outlier rejection + moving average
    uint16_t filtered = filter_update(&g_filters[idx], r.distance_cm);
    if (filtered == 0) return; // rejected by filter

    // Layer 3: send if threshold exceeded OR max interval elapsed
    int delta = abs((int)filtered - (int)g_last_sent_cm[idx]);
    bool threshold_ok = (g_last_sent_cm[idx] == DISTANCE_ERROR) ||
                        (delta >= (int)g_cfg.filter_threshold_cm);
    bool interval_ok  = (now - g_last_send_ms[idx] >= send_ms);

    if (threshold_ok || interval_ok) {
        g_last_send_ms[idx]  = now;
        g_last_sent_cm[idx]  = filtered;
        send_packet(PKT_SENSOR, sid, filtered, 0);
        Serial.printf("S%d dist: %u cm\n", sid, filtered);
    }
}

static void heartbeat_tick(void) {
    static uint32_t last_hb_ms = 0;
    uint32_t now  = millis();
    uint32_t hb_ms = (uint32_t)g_cfg.heartbeat_s * 1000;
    if (hb_ms == 0) hb_ms = DEFAULT_HEARTBEAT_S * 1000;

    if (now - last_hb_ms < hb_ms) return;
    last_hb_ms = now;

    for (uint8_t i = 0; i < 2; i++) {
        if (!g_cfg.sensor[i].enabled) continue;
        if (g_last_sent_cm[i] == DISTANCE_ERROR) continue; // no valid reading yet
        send_packet(PKT_HEARTBEAT, i + 1, g_last_sent_cm[i], 0);
    }
#if US_TEMP_ANY
    // Temperatura do ar da compensação, no canal extra T_EXT (mesma codificação do AirQ).
    // Só depois da 1ª leitura válida: nó montado sem sensor não manda erro a cada minuto.
    bool t_ok = g_air_temp_ms && now - g_air_temp_ms < US_TEMP_MAX_AGE_MS;
    send_ext(SENSOR_ID_T_EXT, t_ok, temp_enc(g_air_temp_c), 0);
#endif
}

// ── Ciclo a bateria (deep sleep) ──────────────────────────────────────────────
#if NODE_BATTERY
#include <esp_sleep.h>
#include <esp_now.h>

#if US_TEMP_PIN >= 0
#warning "NODE_BATTERY ignora a DS18B20 (conversão de 750 ms por ciclo); use HTU21D/SHT3x na I2C"
#endif

#define BAT_RTC_MAGIC 0xA6DA0B47UL

// Sobrevive ao deep sleep (RTC slow memory); zerado em power-on/reset.
typedef struct {
    uint32_t magic;
    uint32_t wakes;
    uint16_t seq;
    uint16_t last_sent_cm[2];
    uint8_t  cycles_since_tx[2];
    uint8_t  gw_mac[6];
    bool     gw_known;
    uint8_t  gw_miss;            // ciclos seguidos transmitindo sem entrega unicast
    bool     cutoff;             // pilha abaixo de BAT_CUTOFF: nó em espera
    uint16_t test_left;          // ciclos restantes em modo TESTE após o boot
    uint8_t  boot_reason;        // esp_reset_reason() do último boot que não foi despertar
    uint8_t  low_count;          // ciclos seguidos com a pilha abaixo do corte
} bat_rtc_t;
RTC_DATA_ATTR static bat_rtc_t s_bat;

static void bat_sensors_power(bool on) {
#if SENSOR_PWR_PIN >= 0
    // Chave no GND (BC548 low-side): com os sensores desligados o GND deles flutua.
    // TRIG em LOW daria a eles um terra pelo diodo de proteção do pino → consumo no sono.
    // Desligar = TRIG/ECHO em alta impedância antes de abrir a chave.
    if (!on) {
        for (uint8_t i = 0; i < 2; i++) {
            if (!g_cfg.sensor[i].enabled) continue;
            pinMode(g_cfg.sensor[i].trig_pin, INPUT);
            pinMode(g_cfg.sensor[i].echo_pin, INPUT);
        }
    }
    pinMode(SENSOR_PWR_PIN, OUTPUT);
#if SENSOR_SOFTSTART_MS > 0
    if (on) {
        const uint32_t period_us = 200;
        const uint32_t steps     = (uint32_t)SENSOR_SOFTSTART_MS * 1000 / period_us;
        for (uint32_t k = 1; k <= steps; k++) {
            uint32_t on_us = period_us * k / steps;
            digitalWrite(SENSOR_PWR_PIN, HIGH);
            delayMicroseconds(on_us);
            if (on_us < period_us) {
                digitalWrite(SENSOR_PWR_PIN, LOW);
                delayMicroseconds(period_us - on_us);
            }
        }
    }
#endif
    digitalWrite(SENSOR_PWR_PIN, on ? HIGH : LOW);
#else
    (void)on;
#endif
}

[[noreturn]] static void bat_sleep(bool radio_on, uint32_t period_s = BAT_SLEEP_S) {
    bat_sensors_power(false);
    if (radio_on) {
        esp_now_deinit();
        esp_wifi_stop();
    }
    s_bat.seq = g_seq;
    uint64_t period_us = (uint64_t)period_s * 1000000ULL;
    uint64_t awake_us  = (uint64_t)millis() * 1000ULL;
    uint64_t sleep_us  = (awake_us + 1000000ULL < period_us) ? period_us - awake_us : 1000000ULL;
    ESP_LOGI(TAG, "BAT: acordado %lu ms, rádio %s, dormindo %lu s",
             (unsigned long)millis(), radio_on ? "on" : "off", (unsigned long)(sleep_us / 1000000ULL));
    Serial.flush();
    esp_sleep_enable_timer_wakeup(sleep_us);
    esp_deep_sleep_start();
}

// Um ciclo completo: mede com o rádio desligado, decide, transmite se preciso, dorme.
[[noreturn]] static void battery_cycle(void) {
    esp_task_wdt_config_t wdt = {};
    wdt.timeout_ms    = BAT_WDT_S * 1000;
    wdt.trigger_panic = true;
    if (esp_task_wdt_reconfigure(&wdt) != ESP_OK) esp_task_wdt_init(&wdt);
    esp_task_wdt_add(NULL);

    bool first = esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TIMER ||
                 s_bat.magic != BAT_RTC_MAGIC;
    if (first) {
        memset(&s_bat, 0, sizeof(s_bat));
        s_bat.magic           = BAT_RTC_MAGIC;
        s_bat.last_sent_cm[0] = DISTANCE_ERROR;
        s_bat.last_sent_cm[1] = DISTANCE_ERROR;
        ESP_LOGI(TAG, "BAT: 1º boot, ciclo %ds, heartbeat a cada %d ciclos, sensores em G%d",
                 BAT_SLEEP_S, BAT_HEARTBEAT_CYCLES, SENSOR_PWR_PIN);
    }
    if (first) {
        s_bat.test_left   = TEST_BOOT_CYCLES;
        s_bat.boot_reason = (uint8_t)esp_reset_reason();
    }
    s_bat.wakes++;
    g_seq = s_bat.seq;
    const bool test = NODE_TEST_MODE || s_bat.test_left > 0;
    if (s_bat.test_left) s_bat.test_left--;
    const uint32_t period = test ? TEST_PERIOD_S : BAT_SLEEP_S;
    bool led_cfg = g_cfg.led_enabled;
    g_cfg.led_enabled = led_cfg && (first || test);   // cada piscada custa ~60 ms acordado

    // ── 0. Pilha: lida uma vez, em repouso; todos os pacotes do ciclo usam este valor
    g_vbat_cache = INT8_MIN;
    int8_t vb = read_vbat();
    g_vbat_cache = vb;
    bool cutoff_alert = false;
#if BAT_CUTOFF > 0
    if (vb != -1) {
        if (s_bat.cutoff && vb >= BAT_CUTOFF + 2) {
            s_bat.cutoff = false;
            ESP_LOGI(TAG, "BAT: pilha recarregada (%d,%d V), retomando", vb / 10, vb % 10);
        }
        if (s_bat.cutoff) bat_sleep(false, BAT_CUTOFF_SLEEP_S);
        s_bat.low_count = (vb < BAT_CUTOFF) ? (uint8_t)(s_bat.low_count + 1) : 0;
        if (s_bat.low_count >= BAT_CUTOFF_CONFIRM) {
            s_bat.low_count = 0;
            s_bat.cutoff = true;
            cutoff_alert = true;            // último envio, com FLAG_LOW_BATTERY
            ESP_LOGW(TAG, "BAT: pilha em %d,%d V < corte, entrando em espera", vb / 10, vb % 10);
        }
    }
#endif

    // ── 1. Medição, rádio desligado ──────────────────────────────────────────
    bat_sensors_power(true);
    uint32_t t_on = millis();

    float t_air = US_TEMP_DEFAULT_C;
    bool  t_ok  = false;
#if US_TEMP_I2C
    {   // lê a temperatura enquanto os sensores estabilizam
        float hum;
        air_i2c_init();
        if (s_air_i2c == RELAY_I2C_HD21D)      t_ok = relay_i2c_read_hd21d(&t_air, &hum);
        else if (s_air_i2c == RELAY_I2C_SHT3X) t_ok = relay_i2c_read_sht3x(&t_air, &hum);
        if (!t_ok) t_air = US_TEMP_DEFAULT_C;
    }
#endif
    uint32_t el = millis() - t_on;
    if (el < SENSOR_PWR_SETTLE_MS) delay(SENSOR_PWR_SETTLE_MS - el);

    uint16_t val[2]    = {DISTANCE_ERROR, DISTANCE_ERROR};
    uint8_t  nvalid[2] = {0, 0};
    bool     stuck[2]  = {false, false};
    bool shared_trig = g_cfg.num_sensors == 2 && g_cfg.sensor[0].enabled && g_cfg.sensor[1].enabled &&
                       g_cfg.sensor[0].trig_pin == g_cfg.sensor[1].trig_pin;
    if (shared_trig && US_DUAL_READ) {
        // um disparo, os dois ECHO medidos juntos
        const uint8_t trig = g_cfg.sensor[0].trig_pin;
        for (uint8_t i = 0; i < 2; i++) ultrasonic_init(trig, g_cfg.sensor[i].echo_pin);
        DualEcho d = us_dual_echo(trig, g_cfg.sensor[0].echo_pin, g_cfg.sensor[1].echo_pin,
                                  5, HC_MAX_RANGE_CM);
        // ECHO preso (clone do HC-SR04 sem eco): religa os sensores uma vez e repete
        if ((d.stuck[0] && !d.valid[0]) || (d.stuck[1] && !d.valid[1])) {
            stuck[0] = d.stuck[0]; stuck[1] = d.stuck[1];
            ESP_LOGW(TAG, "BAT: ECHO preso (S1=%d S2=%d), religando sensores", d.stuck[0], d.stuck[1]);
            bat_sensors_power(false);
            delay(100);
            bat_sensors_power(true);
            delay(SENSOR_PWR_SETTLE_MS);
            for (uint8_t i = 0; i < 2; i++) ultrasonic_init(trig, g_cfg.sensor[i].echo_pin);
            d = us_dual_echo(trig, g_cfg.sensor[0].echo_pin, g_cfg.sensor[1].echo_pin,
                             5, HC_MAX_RANGE_CM);
        }
        for (uint8_t i = 0; i < 2; i++) {
            nvalid[i] = d.nvalid[i];
            if (!d.valid[i]) continue;
            UltrasonicReading r = {us_echo_to_cm(d.echo_us[i]), 0, true, d.echo_us[i]};
#if US_TEMP_ANY
            if (!us_compensate(r, t_air, i + 1)) continue;
#endif
            val[i] = r.distance_cm;
        }
    } else {
        // Sequencial: um sensor por vez (NewPing, mediana de 5). Com TRIG compartilhado o
        // outro sensor dispara junto; espera o eco dele acabar antes de ler o seguinte.
        bool recycled = false;
        for (uint8_t i = 0; i < 2; i++) {
            if (!g_cfg.sensor[i].enabled) continue;
            ultrasonic_init(g_cfg.sensor[i].trig_pin, g_cfg.sensor[i].echo_pin);
            if (i == 1 && shared_trig) delay(60);
            // ECHO preso em HIGH (clone do HC-SR04 sem eco): espera até 100 ms; se não
            // baixar, religa os sensores uma vez por ciclo
            const uint8_t ep = g_cfg.sensor[i].echo_pin;
            uint32_t tw = millis();
            while (digitalRead(ep) && millis() - tw < 100) delay(2);
            if (digitalRead(ep)) {
                stuck[i] = true;
                if (!recycled) {
                    recycled = true;
                    ESP_LOGW(TAG, "BAT: ECHO%u preso, religando sensores", i + 1);
                    bat_sensors_power(false);
                    delay(100);
                    bat_sensors_power(true);
                    delay(SENSOR_PWR_SETTLE_MS);
                    for (uint8_t k = 0; k < 2; k++)
                        if (g_cfg.sensor[k].enabled)
                            ultrasonic_init(g_cfg.sensor[k].trig_pin, g_cfg.sensor[k].echo_pin);
                }
            }
            UltrasonicReading r = us_dist_cm(g_cfg.sensor[i].trig_pin,
                                             g_cfg.sensor[i].echo_pin, 5, 0, HC_MAX_RANGE_CM);
            if (!r.valid) continue;
#if US_TEMP_ANY
            if (!us_compensate(r, t_air, i + 1)) continue;
#endif
            val[i] = r.distance_cm;
            nvalid[i] = 5;   // NewPing não informa quantas amostras valeram
        }
    }
    bat_sensors_power(false);
    esp_task_wdt_reset();
    Serial.printf("BAT boot=%u ", s_bat.boot_reason);
    Serial.printf("BAT %s ciclo %lu (%lus): vbat=%d,%dV  S1=%u cm (%u ok%s)  S2=%u cm (%u ok%s)\n",
                  test ? "TESTE" : "NORMAL", (unsigned long)s_bat.wakes, (unsigned long)period,
                  vb / 10, vb < 0 ? 0 : vb % 10,
                  val[0], nvalid[0], stuck[0] ? ", preso" : "",
                  val[1], nvalid[1], stuck[1] ? ", preso" : "");

    // ── 2. Decide: mudança ≥ limiar, erro novo ou heartbeat ──────────────────
    bool want[2] = {false, false};
    bool any = false;
    for (uint8_t i = 0; i < 2; i++) {
        if (!g_cfg.sensor[i].enabled) continue;
        if (s_bat.cycles_since_tx[i] < 255) s_bat.cycles_since_tx[i]++;
        bool hb       = s_bat.cycles_since_tx[i] >= BAT_HEARTBEAT_CYCLES || cutoff_alert;
        uint16_t last = s_bat.last_sent_cm[i];
        if (test)
            want[i] = true;                                     // TESTE: envia sempre
        else if (val[i] == DISTANCE_ERROR)
            want[i] = first || hb || last != DISTANCE_ERROR;   // erro: avisa uma vez, depois só no heartbeat
        else
            want[i] = first || hb || last == DISTANCE_ERROR ||
                      abs((int)val[i] - (int)last) >= (int)g_cfg.filter_threshold_cm;
        any |= want[i];
        Serial.printf("S%d %s%u cm (último %u) → %s\n", i + 1,
                      val[i] == DISTANCE_ERROR ? "ERR " : "", val[i], last,
                      want[i] ? "envia" : "não envia");
    }
    if (!any) bat_sleep(false, period);

    // ── 3. Transmissão ────────────────────────────────────────────────────────
    mesh_init();
    espnow_init(g_cfg.espnow_channel, on_recv, nullptr);
    if (s_bat.gw_known) espnow_set_gateway(s_bat.gw_mac);
    if (first || !espnow_gateway_known()) {
        send_hello();
        uint32_t t0 = millis();
        while (!espnow_gateway_known() && millis() - t0 < BAT_HELLO_WAIT_MS) delay(5);
    }
    for (uint8_t i = 0; i < 2; i++) {
        if (!want[i]) continue;
        // TESTE: reserved = amostras válidas | motivo do boot << 3 | sensor religado << 7
        uint8_t diag = (uint8_t)((nvalid[i] & 0x07) | ((s_bat.boot_reason & 0x0F) << 3) | (stuck[i] ? 0x80 : 0));
        send_packet(PKT_SENSOR, i + 1, val[i], test ? diag : 0);
        s_bat.last_sent_cm[i]    = val[i];
        s_bat.cycles_since_tx[i] = 0;
    }
#if US_TEMP_ANY
    if (t_ok) send_ext(SENSOR_ID_T_EXT, true, temp_enc(t_air), 0);
#endif

    // Janela curta para CMD_CONFIG / CMD_RESTART do gateway
    uint32_t t_rx = millis();
    while (millis() - t_rx < BAT_RX_WINDOW_MS) delay(5);
    if (g_config_save_pending) {
        g_cfg.led_enabled = led_cfg;           // não gravar o LED desligado pelo ciclo
        esp_err_t err = nvs_config_save(&g_cfg);
        ESP_LOGI(TAG, "BAT: CMD_CONFIG salvo (err=%d), reiniciando", (int)err);
        s_bat.magic = 0;
        delay(50);
        esp_restart();
    }

    // Gateway trocado/sumido: 3 ciclos sem entrega unicast → esquece e refaz o HELLO
    if (g_ever_delivered) {
        s_bat.gw_miss = 0;
    } else if (++s_bat.gw_miss >= 3) {
        espnow_set_gateway(nullptr);
        s_bat.gw_miss = 0;
    }
    s_bat.gw_known = espnow_get_gateway(s_bat.gw_mac);
    bat_sleep(true, cutoff_alert ? BAT_CUTOFF_SLEEP_S : period);
}
#endif // NODE_BATTERY

// ── Setup ─────────────────────────────────────────────────────────────────────

void setup(void) {
    Serial.begin(115200);
#if NODE_BATTERY
    // Acordar do deep sleep sem esperar a serial: 200 ms a cada ciclo pesam na pilha.
    if (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TIMER) delay(200);
#else
    delay(200);
#endif

    // Get node_id from MAC — read directly from eFuse (works on clones where
    // WiFi.macAddress() returns 00:00:00:00:00:00 before WiFi is fully started)
    uint8_t mac[6];
    esp_efuse_mac_get_default(mac);
#if !NODE_BATTERY
    WiFi.mode(WIFI_STA);  // still needed for ESP-NOW (no nó a bateria, só se for transmitir)
#endif
    Serial.printf("MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

#if defined(DEFAULT_NODE_ID) && DEFAULT_NODE_ID != 0
    uint16_t node_id = DEFAULT_NODE_ID;
    Serial.printf("NOTE: node_id overridden by build flag: 0x%04X\n", node_id);
#else
    uint16_t node_id = ((uint16_t)mac[4] << 8) | mac[5];
    if (node_id == 0x0000) {
        // Some ESP32 clones have blank efuse — derive from full MAC bytes
        node_id = ((uint16_t)(mac[0] ^ mac[2] ^ mac[4]) << 8)
                | ((uint16_t)(mac[1] ^ mac[3] ^ mac[5]));
        if (node_id == 0x0000) node_id = 0xDEAD;  // absolute fallback
        Serial.printf("WARN: last 2 MAC bytes are 0x0000, derived node_id=0x%04X\n", node_id);
    }
#endif

    ESP_LOGI(TAG, "MAC: %02X:%02X:%02X:%02X:%02X:%02X  node_id=0x%04X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], node_id);

    // Load config from NVS
    nvs_config_load(&g_cfg, node_id);

    // LED init after config load so relay mode can avoid button pin conflicts
    if (!relay_led_conflict()) {
        pinMode(DEFAULT_LED_PIN, OUTPUT);
        led_set(false);
    } else {
        ESP_LOGW(TAG, "LED disabled: DEFAULT_LED_PIN=%d conflicts with RELAY_BTN_PIN=%d",
                 DEFAULT_LED_PIN, RELAY_BTN_PIN);
        Serial.printf("LED disabled: pin conflict on GPIO%d\n", RELAY_BTN_PIN);
    }

#if NODE_BATTERY
    // Nó ultrassônico a bateria: um ciclo e deep sleep (não retorna).
    if (g_cfg.num_sensors > 0 && g_cfg.sensor_type == SENSOR_TYPE_ULTRASONIC) {
        battery_cycle();
    }
#endif

    // Init mesh
    mesh_init();

    // Init ESP-NOW
    espnow_init(g_cfg.espnow_channel, on_recv, nullptr);

    if (g_cfg.num_sensors == 0 && g_cfg.sensor_type != SENSOR_TYPE_AIR_QUALITY) {
        ESP_LOGI(TAG, "Mode: RELAY");
        Serial.printf("RELAY_BOOT node=0x%04X ttl=%u channel=%u\n",
                      g_cfg.node_id, g_cfg.ttl_max, g_cfg.espnow_channel);
        relay_aux_init();
        led_blink(3, 100);
    } else if (g_cfg.sensor_type == SENSOR_TYPE_AIR_QUALITY) {
        ESP_LOGI(TAG, "Mode: ANI (air quality%s)",
                 g_cfg.relay_enabled ? "+relay" : "");
        Serial.printf("ANI_BOOT node=0x%04X relay=%d sda=%d scl=%d\n",
                      g_cfg.node_id, g_cfg.relay_enabled,
                      g_cfg.i2c_sda_pin, g_cfg.i2c_scl_pin);
        bool sensors_ok = ani_init(g_cfg.i2c_sda_pin, g_cfg.i2c_scl_pin);
        if (!sensors_ok) {
            led_blink(5, 100);   // 5 blinks rápidos = erro de sensor no boot
            ESP_LOGW(TAG, "ANI: one or both sensors not detected on I2C bus");
        }
        light_init(DEFAULT_LIGHT_PIN);   // TEMT6000 ambient light (analog, ADC1)
        sound_init(MIC_SCK_PIN, MIC_WS_PIN, MIC_SD_PIN);   // INMP441 (I2S)
        scd41_init();                    // SCD41 no mesmo I2C (Wire já iniciado por ani_init)
        probe_init(PROBE_EXT_PIN, PROBE_SUP_PIN);          // DS18B20 EXT / SUP
        current_init(CT_PIN);            // TC da condensadora (ADC1)
        relay_aux_init();

        // ── Captive portal AP ─────────────────────────────────────────────────
        // Start AP on same channel as ESP-NOW so both can coexist (WIFI_AP_STA).
        char ap_ssid[20];
        snprintf(ap_ssid, sizeof(ap_ssid), "ANI-%04X", g_cfg.node_id);
        WiFi.mode(WIFI_AP_STA);
        WiFi.softAP(ap_ssid, nullptr, g_cfg.espnow_channel);
        ESP_LOGI(TAG, "AP started: SSID=%s  IP=%s", ap_ssid,
                 WiFi.softAPIP().toString().c_str());

        // DNS: redirect all queries to our IP (captive portal)
        g_dns.start(53, "*", WiFi.softAPIP());

        // HTTP: serve data JSON + HTML page
        g_httpd.on("/data", HTTP_GET, []() {
            bool aht_ok = false, ens_ok = false;
            ani_status(&aht_ok, &ens_ok);
            uint32_t up_ms  = millis();
            uint32_t age_s  = g_last_ani_ms ? (up_ms - g_last_ani_ms) / 1000 : 0;
            bool     warmup = up_ms < 180000UL;   // ENS160 initial ~3 min startup
            const ProbeReading &pe = g_last_probe[PROBE_EXT];
            const ProbeReading &ps = g_last_probe[PROBE_SUP];
            char buf[900];
            snprintf(buf, sizeof(buf),
                "{\"valid\":%s,\"eco2\":%u,\"aqi\":%u,\"tvoc\":%u,"
                "\"temp_c\":%.1f,\"hum_pct\":%.0f,"
                "\"light\":%s,\"lux\":%u,\"lpct\":%u,\"lraw\":%u,"
                "\"sound\":%s,\"db\":%.1f,\"dbpk\":%.1f,"
                "\"scd\":%s,\"co2ok\":%s,\"co2\":%u,"
                "\"pext\":%s,\"text_ok\":%s,\"t_ext\":%.2f,"
                "\"psup\":%s,\"tsup_ok\":%s,\"t_sup\":%.2f,"
                "\"ct\":%s,\"amps\":%.2f,\"ct_bias\":%u,\"ct_clip\":%s,"
                "\"aht\":%s,\"ens\":%s,\"warmup\":%s,"
                "\"node\":\"%04X\",\"fw\":\"%s\",\"up\":%lu,\"heap\":%lu,\"age\":%lu}",
                g_last_ani.valid ? "true" : "false",
                g_last_ani.eco2, g_last_ani.aqi, g_last_ani.tvoc,
                g_last_ani.temp_c, g_last_ani.hum_pct,
                g_last_light.valid ? "true" : "false",
                g_last_light.lux, g_last_light.pct, g_last_light.raw,
                g_last_sound.valid ? "true" : "false",
                g_last_sound.db_spl, g_last_sound.peak_db,
                scd41_present() ? "true" : "false",
                g_last_co2.valid ? "true" : "false", g_last_co2.co2_ppm,
                pe.present ? "true" : "false", pe.valid ? "true" : "false", pe.temp_c,
                ps.present ? "true" : "false", ps.valid ? "true" : "false", ps.temp_c,
                g_last_ct.present ? "true" : "false", g_last_ct.amps, g_last_ct.bias_mv,
                g_last_ct.clipped ? "true" : "false",
                aht_ok ? "true" : "false",
                ens_ok ? "true" : "false",
                warmup ? "true" : "false",
                g_cfg.node_id, g_cfg.fw_version,
                (unsigned long)(up_ms / 1000),
                (unsigned long)ESP.getFreeHeap(),
                (unsigned long)age_s);
            g_httpd.sendHeader("Access-Control-Allow-Origin", "*");
            g_httpd.send(200, "application/json", buf);
        });
        g_httpd.on("/", HTTP_GET, []() {
            g_httpd.send_P(200, "text/html; charset=utf-8", ANI_WEB_HTML);
        });
        g_httpd.onNotFound([]() {
            g_httpd.sendHeader("Location", "http://192.168.4.1/");
            g_httpd.send(302, "text/plain", "");
        });
        g_httpd.begin();
        // ─────────────────────────────────────────────────────────────────────

        led_blink(2, 100);   // 2 blinks = boot ANI OK
    } else {
        ESP_LOGI(TAG, "Mode: SENSOR (num_sensors=%d)", g_cfg.num_sensors);

        // Init ultrasonic sensors + per-sensor filter state
        for (int i = 0; i < 2; i++) {
            filter_init(&g_filters[i], g_cfg.filter_window, g_cfg.filter_outlier_cm);
            g_last_sent_cm[i]  = DISTANCE_ERROR;
            g_last_measure_ms[i] = 0;
            g_last_send_ms[i]  = 0;
            if (g_cfg.sensor[i].enabled) {
                ultrasonic_init(g_cfg.sensor[i].trig_pin, g_cfg.sensor[i].echo_pin);
                ESP_LOGI(TAG, "  Sensor %d: TRIG=%d ECHO=%d", i+1,
                         g_cfg.sensor[i].trig_pin, g_cfg.sensor[i].echo_pin);
                if (g_cfg.vbat_enabled && (g_cfg.vbat_pin == g_cfg.sensor[i].trig_pin ||
                                           g_cfg.vbat_pin == g_cfg.sensor[i].echo_pin)) {
                    ESP_LOGW(TAG, "vbat_pin=%d colide com o sensor %d: vbat desativado",
                             g_cfg.vbat_pin, i + 1);
                    g_cfg.vbat_enabled = false;
                }
            }
        }
#if US_TEMP_PIN >= 0
        probe_init(US_TEMP_PIN, -1);   // DS18B20 do ar do reservatório na porta EXT
#endif
#if US_TEMP_I2C
        air_i2c_init();
#endif
        led_blink(2, 100);
    }

    // Announce on boot
    send_hello();

    esp_task_wdt_config_t wdt = {};
    wdt.timeout_ms    = LOOP_WDT_TIMEOUT_S * 1000;
    wdt.trigger_panic = true;
    if (esp_task_wdt_reconfigure(&wdt) != ESP_OK) esp_task_wdt_init(&wdt);
    esp_task_wdt_add(NULL);
    ESP_LOGI(TAG, "WDT %ds, gateway %s", LOOP_WDT_TIMEOUT_S,
             espnow_gateway_known() ? "conhecido (unicast)" : "desconhecido (broadcast)");
}

// Sem gateway conhecido: HELLO periódico para receber o ACK. Rádio sem nenhuma
// entrega confirmada por LINK_LOSS_RESTART_S (depois de já ter entregue) → reinicia.
static void link_tick(void) {
    static uint32_t last_discover_ms = 0;
    uint32_t now = millis();

    if (!espnow_gateway_known() && now - last_discover_ms >= GW_DISCOVER_S * 1000UL) {
        last_discover_ms = now;
        if (g_cfg.sensor_type != SENSOR_TYPE_AIR_QUALITY && g_cfg.num_sensors > 0)
            send_hello();   // relay e ANI já mandam HELLO a cada 60 s
    }

#if LINK_LOSS_RESTART_S > 0
    if (g_ever_delivered && now - g_last_delivered_ms >= LINK_LOSS_RESTART_S * 1000UL) {
        ESP_LOGE(TAG, "sem entrega confirmada há %lus: reiniciando",
                 (unsigned long)((now - g_last_delivered_ms) / 1000));
        delay(100);
        esp_restart();
    }
#endif
}

#if US_TEMP_ANY
// A cada 10 s: sensor I2C se houver, senão DS18B20 (conversão não-bloqueante: cada
// chamada lê a anterior e pede a próxima).
static void air_temp_tick(void) {
    static uint32_t last_ms = 0;
    uint32_t now = millis();
    if (last_ms && now - last_ms < 10000) return;
    last_ms = now;
    float t, hum;
    bool ok = false;
#if US_TEMP_I2C
    if (s_air_i2c == RELAY_I2C_HD21D)      ok = relay_i2c_read_hd21d(&t, &hum);
    else if (s_air_i2c == RELAY_I2C_SHT3X) ok = relay_i2c_read_sht3x(&t, &hum);
#endif
#if US_TEMP_PIN >= 0
    probe_tick();
    if (!ok) {
        ProbeReading p = probe_get(PROBE_EXT);
        ok = p.valid;
        t  = p.temp_c;
    }
#endif
    if (ok) {
        g_air_temp_c  = t;
        g_air_temp_ms = now ? now : 1;
    }
}
#endif

// ── Loop ──────────────────────────────────────────────────────────────────────

void loop(void) {
    esp_task_wdt_reset();
    link_tick();
    // Handle deferred config save (cannot call NVS from ESP-NOW WiFi callback)
    if (g_config_save_pending) {
        g_config_save_pending = false;
        esp_err_t err = nvs_config_save(&g_cfg);
        ESP_LOGI(TAG, "CMD_CONFIG save: vbat_pin=%d vbat_enabled=%d err=%d",
                 g_cfg.vbat_pin, g_cfg.vbat_enabled, (int)err);
        delay(100);
        esp_restart();
    }

    if (g_cfg.sensor_type == SENSOR_TYPE_AIR_QUALITY) {
        g_dns.processNextRequest();
        g_httpd.handleClient();
        ani_tick();
        relay_aux_tick();
    } else if (g_cfg.num_sensors > 0) {
#if US_TEMP_ANY
        air_temp_tick();
#endif
        for (uint8_t i = 0; i < 2; i++) {
            sensor_tick(i);
        }
        heartbeat_tick();
    } else {
        relay_aux_tick();
    }
    
    delay(50);
}
