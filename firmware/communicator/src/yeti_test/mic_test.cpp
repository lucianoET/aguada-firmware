// Teste de mic e falante do Yeti (env yeti_c3_mic_test), sem rede: o mesmo audio_io do
// firmware. Serial mostra o nível do mic (dBFS) a cada 100 ms. Segurar a cabeça (TTP223)
// grava até 3 s; ao soltar, toca de volta no falante. No boot toca um bip de 1 kHz.
#include <Arduino.h>
#include <math.h>
#include "comm_config.h"
#include "yeti_config.h"
#include "audio_io.h"

#define REC_MAX   (AUDIO_RATE_HZ * 3)       // 3 s
#define REC_GAIN  8                         // ×8 (+18 dB): voz a 20–40 cm fica audível

static int16_t s_rec[REC_MAX];
static int32_t s_raw[AUDIO_FRAME];
static int16_t s_pcm[AUDIO_FRAME];

static void beep(float hz, int ms) {
    float ph = 0, st = 2 * M_PI * hz / AUDIO_RATE_HZ;
    for (int k = 0; k < ms / 20; k++) {
        for (int i = 0; i < AUDIO_FRAME; i++) { s_pcm[i] = 8000 * sinf(ph); ph += st; }
        audio_write(s_pcm, AUDIO_FRAME);
    }
}

void setup() {
    Serial.begin(115200);
    delay(500);
    pinMode(YETI_PIN_TOUCH, INPUT);
    audio_init();
    audio_set_volume(80);
    Serial.printf("[mic] presente=%d · touch G%d · segure a cabeça para gravar 3 s\n",
                  audio_mic_present(), YETI_PIN_TOUCH);
    beep(1000, 300);
}

void loop() {
    static float peak = -120;
    static uint32_t last = 0;
    static size_t n = 0;
    static bool rec = false;

    audio_read_mic(s_raw, AUDIO_FRAME);
    // Tira o offset DC do INMP441 (média do bloco) antes de medir e gravar.
    double mean = 0;
    for (int i = 0; i < AUDIO_FRAME; i++) mean += s_raw[i];
    mean /= AUDIO_FRAME;
    static float dc_db = 0;
    dc_db = 20 * log10f(fabs(mean) / 8388608.0 + 1e-9);
    // Mesmo passa-alta de 100 Hz do VoiceDsp (PTT): mede o que sobra para o gate.
    static float hx1 = 0, hy1 = 0;
    double acc = 0, acc_hp = 0;
    for (int i = 0; i < AUDIO_FRAME; i++) {
        double v = (s_raw[i] - mean) / 8388608.0;
        acc += v * v;
        float hx = s_raw[i] / 8388608.0f, hy = 0.9615f * (hy1 + hx - hx1);
        hx1 = hx; hy1 = hy;
        acc_hp += hy * hy;
        int32_t x = ((int32_t)(s_raw[i] - mean) >> 8) * REC_GAIN;
        s_pcm[i] = x > 32767 ? 32767 : x < -32768 ? -32768 : x;
    }
    // Bit errado no I2S aparece como amostra isolada muito longe das vizinhas.
    static uint32_t spikes = 0, total = 0;
    static int32_t maxabs = 0;
    for (int i = 1; i < AUDIO_FRAME - 1; i++) {
        int32_t d = s_raw[i] - (s_raw[i - 1] + s_raw[i + 1]) / 2;
        if (abs(d) > 262144) spikes++;                // > 1/32 da escala de um salto só
        if (abs(s_raw[i]) > maxabs) maxabs = abs(s_raw[i]);
    }
    total += AUDIO_FRAME;
    static uint32_t last_sp = 0;
    if (millis() - last_sp >= 2000) {
        last_sp = millis();
        Serial.printf("[mic] picos isolados %lu de %lu amostras, max |x| %ld\n",
                      (unsigned long)spikes, (unsigned long)total, (long)maxabs);
        spikes = total = 0; maxabs = 0;
    }
    float db = 10 * log10f(acc / AUDIO_FRAME + 1e-12);
    if (db > peak) peak = db;
    static float peak_hp = -120;
    float db_hp = 10 * log10f(acc_hp / AUDIO_FRAME + 1e-12);
    if (db_hp > peak_hp) peak_hp = db_hp;

    bool t = digitalRead(YETI_PIN_TOUCH) == YETI_TOUCH_ACTIVE;
    if (t && !rec) { rec = true; n = 0; Serial.println("[mic] GRAVANDO..."); }
    if (rec && t && n + AUDIO_FRAME <= REC_MAX) { memcpy(s_rec + n, s_pcm, sizeof(s_pcm)); n += AUDIO_FRAME; }
    if (rec && (!t || n + AUDIO_FRAME > REC_MAX)) {
        rec = false;
        Serial.printf("[mic] tocando %.1f s\n", n / (float)AUDIO_RATE_HZ);
        for (size_t i = 0; i < n; i += AUDIO_FRAME) audio_write(s_rec + i, AUDIO_FRAME);
        while (digitalRead(YETI_PIN_TOUCH) == YETI_TOUCH_ACTIVE) delay(10);
        audio_flush_mic();
        Serial.println("[mic] pronto");
    }

    if (millis() - last >= 100) {
        last = millis();
        int bars = constrain((int)((peak + 90) / 2), 0, 40);
        char bar[41];
        memset(bar, '#', bars); bar[bars] = 0;
        Serial.printf("[mic] %6.1f dBFS  >100Hz %6.1f  (DC %5.1f) %s\n", peak, peak_hp, dc_db, bar);
        peak = peak_hp = -120;
    }
}
