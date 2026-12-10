// Yeti — boneco de mesa com rosto no ST7789 240×240, mic (1 ou 2), falante, touch na
// cabeça e nos braços, LEDs nas bochechas e sensores (HTU21D, IMU, BH1750). É um communicator: fala por PTT (segurar a cabeça),
// toca os anúncios dos outros nodes e reage aos alarmes do Aguada. Doc: YETI.md
#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_now.h>
#include <esp_log.h>
#include <math.h>
#include "comm_config.h"
#include "yeti_config.h"
#include "protocol.h"
#include "audio_io.h"
#include "voice_dsp.h"
#include "voice_net.h"
#include "alarm.h"
#include "tones.h"
#include "ulaw.h"
#include "face.h"
#include "sensors.h"
#include "body.h"
#include "web.h"

static const char *TAG = "yeti";

static uint16_t s_node_id = 0;
static volatile bool  s_ptt = false;
static volatile bool  s_on_air = false;
static volatile float s_level = 0;           // nível da voz (mic no ar ou falante) 0..1
static volatile float s_sound_dir = 0;       // -1 esquerda .. +1 direita (mics estéreo)
static volatile uint32_t s_sound_ms = 0;     // millis() do último som alto

// Papagaio: o PTT grava em µ-law e, ao soltar, o Yeti repete com voz fina.
static uint8_t *s_rec = nullptr;
static size_t   s_rec_cap = 0;
static volatile bool s_parrot = false;       // repetindo (boca mexe, humor "falando")

// ── Efeitos sonoros ─────────────────────────────────────────────────────────────
enum Sfx : uint8_t { SFX_NONE, SFX_BOOT, SFX_HAPPY, SFX_BEEP };
static volatile Sfx s_sfx = SFX_NONE;

// Um bloco de 20 ms do efeito; false = acabou.
static bool sfx_block(int16_t *out, size_t n, Sfx k, int i) {
    static const float boot[]  = { 523.3f, 659.3f, 784.0f, 1046.5f };
    static const float happy[] = { 880.0f, 1174.7f, 1568.0f };
    switch (k) {
        case SFX_BOOT:  if (i >= 16) return false; tone_fill(out, n, boot[i / 4], 0.3f); return true;
        case SFX_HAPPY: if (i >= 9)  return false; tone_fill(out, n, happy[i / 3], 0.25f * (1 - (i % 3) / 4.0f)); return true;
        case SFX_BEEP:  if (i >= 4)  return false; tone_fill(out, n, 1000, 0.3f); return true;
        default: return false;
    }
}

static float rms01(const int16_t *p, size_t n) {
    float acc = 0;
    for (size_t i = 0; i < n; i++) acc += (float)p[i] * p[i];
    float db = 10.0f * log10f(acc / n / (32768.0f * 32768.0f) + 1e-9f);   // dBFS
    return constrain((db + 45.0f) / 40.0f, 0.0f, 1.0f);                  // −45..−5 dBFS
}

// Ocioso com 2 mics: som alto de um lado → o Yeti olha para lá. Bloqueia 20 ms no I2S.
static void sound_dir(const int16_t *pcm) {
    if (rms01(pcm, AUDIO_FRAME) < YETI_SOUND_LEVEL) return;
    float l, r;
    audio_mic_energy(&l, &r);
    float d = (sqrtf(r) - sqrtf(l)) / (sqrtf(r) + sqrtf(l) + 1e-6f);   // -1..1
    s_sound_dir = s_sound_dir * 0.6f + constrain(d * 3.0f, -1.0f, 1.0f) * 0.4f;
    s_sound_ms = millis();
}

static void listen_dir(int32_t *raw, int16_t *pcm) {
    audio_read_mic(raw, AUDIO_FRAME);
    for (int i = 0; i < AUDIO_FRAME; i++) pcm[i] = raw[i] >> 8;
    sound_dir(pcm);
}

// Pré-gravação do papagaio: anel com os últimos YETI_PARROT_PRE_MS do mic (µ-law).
#define PRE_N (YETI_PARROT_PRE_MS * AUDIO_RATE_HZ / 1000)
static uint8_t s_pre[PRE_N];
static size_t  s_pre_w = 0;                  // total escrito (posição = % PRE_N)

// ── Task de áudio (mesmo fluxo do communicator + efeitos e nível p/ a boca) ─────
static void audio_task(void *) {
    static int32_t raw[AUDIO_FRAME];
    static int16_t pcm[AUDIO_FRAME];
    VoiceDsp dsp;
    bool was_tx = false;
    int  chime = 0;
    Sfx  sfx = SFX_NONE;
    int  sfx_i = 0;
    size_t rec_n = 0;          // amostras gravadas no PTT atual
    float  rec_peak = 0;
    float  play_pos = -1;      // posição da repetição (<0 = parado)

    for (;;) {
        if (s_ptt) {
            if (!was_tx) {
                rec_n = 0;
                rec_peak = 0;
                play_pos = -1;
                s_parrot = false;
                voice_rx_enable(false);
                if (YETI_PARROT && s_rec) {
                    // Começa pelo que já foi dito enquanto o dedo segurava; sem bipe (abriria um buraco).
                    size_t n = s_pre_w < PRE_N ? s_pre_w : PRE_N;
                    for (size_t i = 0; i < n; i++) s_rec[rec_n++] = s_pre[(s_pre_w - n + i) % PRE_N];
                    chime = 24;
                } else {
                    dsp.reset();
                    chime = COMM_PTT_CHIME ? 0 : 24;
                }
                was_tx = true;
                s_on_air = true;
            }
            if (chime_block(pcm, AUDIO_FRAME, chime)) {
                chime++;
                voice_send(pcm, AUDIO_FRAME, false);
                vTaskDelay(pdMS_TO_TICKS(20));
                if (chime == 24) audio_flush_mic();
                continue;
            }
            audio_read_mic(raw, AUDIO_FRAME);
            dsp.process(raw, pcm, AUDIO_FRAME);
            voice_send(pcm, AUDIO_FRAME, false);
            s_level = rms01(pcm, AUDIO_FRAME);
            if (s_rec && rec_n + AUDIO_FRAME <= s_rec_cap) {
                for (int i = 0; i < AUDIO_FRAME; i++) s_rec[rec_n++] = ulaw_encode(pcm[i]);
                if (s_level > rec_peak) rec_peak = s_level;
            }
            continue;
        }
        if (was_tx) {
            memset(pcm, 0, sizeof(pcm));
            voice_send(pcm, AUDIO_FRAME, true);
            voice_rx_enable(true);
            was_tx = false;
            s_on_air = false;
            Serial.printf("YETI_EVT ptt=0 gravado=%.1fs pico=%.2f\n", rec_n / (float)AUDIO_RATE_HZ, (double)rec_peak);
            if (YETI_PARROT && rec_n > AUDIO_RATE_HZ / 4 && rec_peak >= YETI_PARROT_MIN) {
                play_pos = 0;
                s_parrot = true;
            }
        }

        if (alarm_siren_on()) {
            siren_block(pcm, AUDIO_FRAME);
            audio_write(pcm, AUDIO_FRAME);
        } else if (play_pos >= 0) {
            // Reamostra com interpolação linear: passo > 1 sobe o tom (voz de boneco).
            for (int i = 0; i < AUDIO_FRAME; i++) {
                size_t k = (size_t)play_pos;
                if (k + 1 >= rec_n) { pcm[i] = 0; continue; }
                float a = ulaw_decode(s_rec[k]), b = ulaw_decode(s_rec[k + 1]);
                pcm[i] = (int16_t)(a + (b - a) * (play_pos - k));
                play_pos += YETI_PARROT_PITCH;
            }
            s_level = rms01(pcm, AUDIO_FRAME);
            audio_write(pcm, AUDIO_FRAME);
            if ((size_t)play_pos + 1 >= rec_n) { play_pos = -1; s_parrot = false; s_level = 0; }
        } else if (voice_pop(pcm, AUDIO_FRAME)) {
            s_level = rms01(pcm, AUDIO_FRAME);
            audio_write(pcm, AUDIO_FRAME);
        } else {
            if (s_sfx != SFX_NONE) {
                static const char *const nm[] = { "", "boot", "feliz", "bipe" };
                Serial.printf("YETI_EVT som=%s\n", nm[s_sfx]);
                sfx = s_sfx; sfx_i = 0; s_sfx = SFX_NONE;
            }
            if (sfx != SFX_NONE && sfx_block(pcm, AUDIO_FRAME, sfx, sfx_i++)) {
                audio_write(pcm, AUDIO_FRAME);
            } else {
                sfx = SFX_NONE;
                s_level = 0;
                if (YETI_PARROT && s_rec) {
                    audio_read_mic(raw, AUDIO_FRAME);
                    dsp.process(raw, pcm, AUDIO_FRAME);
                    for (int i = 0; i < AUDIO_FRAME; i++) s_pre[s_pre_w++ % PRE_N] = ulaw_encode(pcm[i]);
                    if (audio_mic_stereo()) sound_dir(pcm);
                } else if (audio_mic_stereo()) listen_dir(raw, pcm);
                else vTaskDelay(pdMS_TO_TICKS(5));
            }
        }
    }
}

// ── Touch da cabeça: toque = carinho, 2 toques = clima, 3 = volume, segurar = PTT ─
static uint32_t s_happy_until = 0, s_awake_until = 0;
static uint32_t s_interact_ms = 0;               // última interação direta (tédio)

static void on_taps(int n) {
    Serial.printf("YETI_EVT toques=%d\n", n);
    s_awake_until = millis() + 10000;
    s_interact_ms = millis();
    if (!face_power()) return;                   // tela apagada: o toque só acorda
    if (n == 1) {
        if (face_info_next()) return;            // nas telas: um toque = próxima
        s_happy_until = millis() + 2500;
        s_sfx = SFX_HAPPY;
    } else if (n == 2) {
        if (face_info_active()) face_info_close();
        else                    face_show_info(YETI_INFO_MS);
    } else {
        uint8_t v = audio_volume();
        v = v >= 100 ? 25 : (v / 25 + 1) * 25;
        audio_set_volume(v);
        char m[24];
        snprintf(m, sizeof(m), "volume %u%%", v);
        face_toast(m);
        s_sfx = SFX_BEEP;
    }
}

static void touch_tick(void) {
    static bool down = false, held = false;
    static uint32_t t0 = 0, last_up = 0;
    static int taps = 0;
    uint32_t now = millis();
#if YETI_TOUCH_MPR121
    bool t = sensors().touch & 0x01;              // E0 = cabeça
#else
    // Debounce de 30 ms: botão mecânico quica e contaria toques a mais (TTP223 não quica).
    static bool raw_last = false, stable = false;
    static uint32_t t_raw = 0;
    bool raw = digitalRead(YETI_PIN_TOUCH) == YETI_TOUCH_ACTIVE;
    if (raw != raw_last) { raw_last = raw; t_raw = now; }
    if (now - t_raw >= 30) stable = raw;
    bool t = stable;
#endif

    if (t && !down) { down = true; held = false; t0 = now; }
    if (t && down && !held && now - t0 >= YETI_HOLD_PTT_MS) {
        held = true;
        taps = 0;
        if (!audio_mic_present())    face_toast("sem microfone");
        else if (!voice_net_ready() && !(YETI_PARROT && s_rec)) face_toast("sem WiFi");
        else                         s_ptt = true;
    }
    if (!t && down) {
        down = false;
        if (held) s_ptt = false;
        else { taps++; last_up = now; }
    }
    if (taps && !down && now - last_up > YETI_TAP_GAP_MS) { on_taps(taps); taps = 0; }
}

// ── Humor, olhar e brilho a partir do estado ────────────────────────────────────
static void mood_tick(void) {
    const YetiSensors &v = sensors();
    uint32_t now = millis();

    // Escuro contínuo → dorme; toque ou batida acorda por 10 s.
    static uint32_t dark_since = 0;
    bool dark = (v.lux || v.ldr) && !isnan(v.lux_v) && v.lux_v < YETI_DARK_LUX;
    if (!dark) dark_since = 0;
    else if (!dark_since) dark_since = now;
    if (v.tap_ms && now - v.tap_ms < 200) s_awake_until = now + 10000;
    // PIR: movimento acorda; chegada depois de YETI_PIR_GREET_S vazio = cumprimento.
    static bool was_motion = false;
    static uint32_t quiet_since = 0;
    if (v.pir) {
        if (v.motion && !was_motion) {
            Serial.println("YETI_EVT pir=1");
            uint32_t away = quiet_since ? now - quiet_since : 0;
            if (away > YETI_PIR_GREET_S * 1000UL) s_happy_until = now + 2500;
            if (away > YETI_PIR_GREET_SFX_S * 1000UL) s_sfx = SFX_HAPPY;   // som só após ausência longa
        }
        if (!v.motion && was_motion) quiet_since = now;
        if (v.motion) s_awake_until = now + 10000;
        was_motion = v.motion;
    }
    bool sleepy = dark_since && now - dark_since > YETI_DARK_S * 1000UL && now > s_awake_until;

    // Calor/frio com histerese; enquanto dura, o suor/tremor aparece de tempos em tempos.
    static int8_t thermal = 0;                   // +1 quente, -1 frio
    static uint32_t feel_next = 0, feel_until = 0;
    if (!isnan(v.temp_c)) {
        float f = feels_like(v.temp_c, v.rh);
        int8_t was = thermal;
        if      (thermal != 1  && f >= YETI_HOT_C)                         thermal = 1;
        else if (thermal != -1 && v.temp_c <= YETI_COLD_C)                 thermal = -1;
        else if (thermal == 1  && f < YETI_HOT_C - YETI_TEMP_HYST)         thermal = 0;
        else if (thermal == -1 && v.temp_c > YETI_COLD_C + YETI_TEMP_HYST) thermal = 0;
        if (thermal && thermal != was) feel_next = now;
    }
    if (thermal && now >= feel_next) {
        feel_until = now + YETI_FEEL_SHOW_MS;
        feel_next = now + YETI_FEEL_EVERY_S * 1000UL;
    }
    bool feel = thermal && now < feel_until;

    Mood m = MOOD_IDLE;
    if (alarm_code() != ALARM_CLEAR)                 m = MOOD_ALARM;
    else if (s_on_air || s_parrot)                   m = MOOD_TALK;
    else if (voice_talker())                         m = MOOD_LISTEN;
    else if (v.shake_ms && now - v.shake_ms < 3000)  m = MOOD_DIZZY;
    else if (now < s_happy_until)                    m = MOOD_HAPPY;
    else if (sleepy)                                 m = MOOD_SLEEPY;
    else if (feel && thermal > 0)                    m = MOOD_HOT;
    else if (feel)                                   m = MOOD_COLD;
    face_set_mood(m);

    // Modo noite: dormindo há YETI_NIGHT_OFF_S (escuro, sem movimento nem toque) → apaga a
    // tela. Qualquer coisa que tire do sono (luz, PIR, toque, alarme) acende de novo.
    static uint32_t sleep_t0 = 0;
    if (m != MOOD_SLEEPY) sleep_t0 = 0;
    else if (!sleep_t0) sleep_t0 = now;
    bool off = sleep_t0 && now - sleep_t0 > YETI_NIGHT_OFF_S * 1000UL && !face_info_active();
    if (off == face_power()) {
        face_set_power(!off);
        Serial.printf("YETI_EVT tela=%s\n", off ? "apagada" : "acesa");
    }

    // Tédio: tempo sem ninguém mexer (carinho, PTT, braços, chacoalhar, voz, cumprimento).
    if (m != MOOD_IDLE && m != MOOD_SLEEPY && m != MOOD_HOT && m != MOOD_COLD) s_interact_ms = now;
    face_set_bored(m == MOOD_IDLE && now - s_interact_ms > YETI_BORED_S * 1000UL);
    face_set_mouth(s_level);
    face_set_net(voice_net_ready());

    // Inclinar o boneco puxa o olhar; parado, olha sozinho.
    float tx = 0, ty = 0;
    if (v.imu && v.g0_ok) tilt_xy(v, &tx, &ty);
    if ((fabsf(tx) > 0.2f || fabsf(ty) > 0.2f) && m != MOOD_DIZZY)
        face_set_gaze(constrain(tx * 2.0f, -1.0f, 1.0f), constrain(ty * 2.0f, -1.0f, 1.0f));
    else if (s_sound_ms && now - s_sound_ms < 1500 && m == MOOD_IDLE)
        face_set_gaze(s_sound_dir, 0);
    else
        face_set_gaze(NAN, NAN);

    // Backlight segue a luz ambiente (20..255); sem sensor, fixo.
    uint8_t bl = 160;
    if ((v.lux || v.ldr) && !isnan(v.lux_v)) bl = (uint8_t)constrain(20 + 60.0f * log10f(v.lux_v + 1), 20.0f, 255.0f);
    if (m == MOOD_ALARM || m == MOOD_TALK) bl = 255;
    if (m == MOOD_SLEEPY) bl = 12;
    static uint8_t cur = 0;
    if (bl != cur) { cur = cur + (bl > cur ? 1 : -1) * max(1, abs(bl - cur) / 8); face_set_brightness(cur); }
    body_leds(m, cur, s_level);
}

// ── Braços: toque D = sim, toque E = não, segurar = gatilho, os dois = abraço ───
// Cada evento sai também na serial (YETI_EVT ...) para quem quiser automatizar.
static void arms_tick(void) {
    ArmEvt e = body_arms_tick();
    if (e == ARM_NONE) return;
    static const char *const name[] = { "", "nao", "sim", "gatilho_E", "gatilho_D", "abraco" };
    Serial.printf("YETI_EVT braco=%s\n", name[e]);
    s_awake_until = millis() + 10000;
    s_interact_ms = millis();
    switch (e) {
        case ARM_TAP_R:  face_toast("sim");  body_leds_flash(0, 160, 0, 400);  s_sfx = SFX_BEEP; break;
        case ARM_TAP_L:  face_toast("nao");  body_leds_flash(160, 0, 0, 400);  s_sfx = SFX_BEEP; break;
        case ARM_HOLD_L: face_toast("gatilho E"); body_leds_flash(160, 90, 0, 600); break;
        case ARM_HOLD_R: face_toast("gatilho D"); body_leds_flash(160, 90, 0, 600); break;
        case ARM_HUG:
            s_happy_until = millis() + 3000;
            s_sfx = SFX_HAPPY;
            body_leds_flash(200, 40, 90, 1500);
            break;
        default: break;
    }
}

// Bateria: aviso ao cair abaixo de YETI_VBAT_LOW (de novo a cada 5 min).
static void vbat_tick(void) {
    static uint32_t warned = 0;
    float v = body_vbat();
    if (isnan(v) || v >= YETI_VBAT_LOW) return;
    if (!warned || millis() - warned > 300000) {
        warned = millis();
        face_toast("bateria fraca");
        body_leds_flash(160, 90, 0, 1000);
    }
}

static void ui_task(void *) {
    uint32_t last = 0;
    for (;;) {
        touch_tick();
        arms_tick();
        vbat_tick();
        alarm_tick();
        web_tick();
        uint32_t now = millis();
        if (now - last >= 1000 / YETI_FPS) {
            last = now;
            mood_tick();
            face_draw();
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// O audio_task só lê s_rec entre um PTT e o fim da repetição; zerar o ponteiro antes de
// liberar e esperar um pouco basta (ninguém grava voz enquanto o firmware sobe).
void yeti_ram_release(void) {
    uint8_t *p = s_rec;
    if (!p) return;
    s_rec = nullptr;
    s_rec_cap = 0;
    vTaskDelay(pdMS_TO_TICKS(100));
    free(p);
}

void yeti_ram_restore(void) {
    if (!YETI_PARROT || s_rec) return;
    uint8_t *p = (uint8_t *)malloc(YETI_PARROT_S * AUDIO_RATE_HZ);
    if (!p) return;
    s_rec_cap = YETI_PARROT_S * AUDIO_RATE_HZ;
    s_rec = p;
}

// ── Setup ───────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    delay(300);
    if (!YETI_TOUCH_MPR121)  // botão ao GND (ativo LOW) usa pull-up interno; TTP223 empurra a saída
        pinMode(YETI_PIN_TOUCH, YETI_TOUCH_ACTIVE == LOW ? INPUT_PULLUP : INPUT);
    face_begin();
    face_toast("iniciando...");
    face_draw();
    sensors_begin();
    body_begin();

    WiFi.setHostname(web_host());                // nome do Yeti na lista do roteador
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    uint8_t mac[6];
    WiFi.macAddress(mac);
    s_node_id = ((uint16_t)mac[4] << 8) | mac[5];
    bool have_wifi = strlen(WIFI_SSID) > 0;
    if (have_wifi) {
        WiFi.begin(WIFI_SSID, WIFI_PASS);
        uint32_t t0 = millis();
        while (!WiFi.isConnected() && millis() - t0 < 15000) delay(100);
    }
    if (!WiFi.isConnected()) {
        esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
        ESP_LOGW(TAG, "%s — só alarme por ESP-NOW (canal %d)",
                 have_wifi ? "WiFi falhou" : "sem SSID", ESPNOW_CHANNEL);
    }
    if (esp_now_init() != ESP_OK) ESP_LOGE(TAG, "esp_now_init falhou");
    alarm_init(s_node_id);
    if (WiFi.isConnected()) voice_net_begin(s_node_id, alarm_on_remote);

    audio_init();
    if (YETI_PARROT) {
        s_rec_cap = YETI_PARROT_S * AUDIO_RATE_HZ;
        s_rec = (uint8_t *)malloc(s_rec_cap);
        if (!s_rec) s_rec_cap = 0;
        ESP_LOGI(TAG, "papagaio: %s (%u s)", s_rec ? "ok" : "sem RAM", (unsigned)YETI_PARROT_S);
    }
    s_sfx = SFX_BOOT;
    web_begin(s_node_id);

    uint8_t ch; wifi_second_chan_t sc;
    esp_wifi_get_channel(&ch, &sc);
    Serial.printf("YETI_BOOT node=0x%04X name=%s zone=%u wifi=%s ip=%s canal=%u mic=%d estereo=%d vbat=%.2f\n",
                  s_node_id, COMM_NAME, COMM_ZONE, WiFi.isConnected() ? "ok" : "--",
                  WiFi.localIP().toString().c_str(), ch, audio_mic_present(),
                  audio_mic_stereo(), (double)body_vbat());

    xTaskCreate(audio_task, "audio", 6144, nullptr, 5, nullptr);
    xTaskCreate(ui_task,    "ui",    8192, nullptr, 2, nullptr);   // + servidor web
}

// Vigia do link: às vezes o rádio fica "conectado" mas surdo (não responde nem ARP, sem
// evento de queda). A cada 10 s abre TCP no roteador; 3 falhas seguidas → reconecta.
static void link_watch(void) {
    static uint32_t last = 0;
    static uint8_t fails = 0;
    if (!WiFi.isConnected() || millis() - last < 10000) return;
    last = millis();
    WiFiClient c;
    bool ok = c.connect(WiFi.gatewayIP(), 80, 1500);
    c.stop();
    if (ok) { if (fails) Serial.printf("YETI_EVT link=ok (após %u falhas)\n", fails); fails = 0; return; }
    fails++;
    Serial.printf("YETI_EVT link=falha %u rssi=%d\n", fails, WiFi.RSSI());
    if (fails >= 3) {
        Serial.println("YETI_EVT wifi=reconectando");
        fails = 0;
        WiFi.disconnect();
        WiFi.begin(WIFI_SSID, WIFI_PASS);
    }
}

void loop() {
    static uint32_t last = 0;
    if (strlen(WIFI_SSID) && !WiFi.isConnected() && millis() - last > 10000) {
        last = millis();
        WiFi.reconnect();
    }
    link_watch();
    if (WiFi.isConnected() && !voice_net_ready()) voice_net_begin(s_node_id, alarm_on_remote);
    delay(100);
}
