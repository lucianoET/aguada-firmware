// Rosto do Yeti no OLED SSD1306 128×64 I2C (env yeti_c3_oled) — mesma API de face.h que o
// ST7789 (face.cpp), em 1 bit: olhos, pálpebras, boca e extras por humor. O OLED divide o
// barramento I2C com os sensores; o Wire do core serializa as transações.
#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <math.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include "comm_config.h"
#include "yeti_config.h"
#include "face.h"
#include "face_anim.h"
#include "sensors.h"
#include "face_pages.h"

// Layout. OLED bicolor (YETI_OLED_BICOLOR): as 16 linhas da faixa amarela viram a
// barra de status (nome/estado, temperatura, rede, mensagens); o rosto fica nas 48 azuis.
// Com YETI_OLED_FLIP a faixa amarela fica embaixo: barra em 48..63, rosto em 0..47.
#if YETI_OLED_BICOLOR
#define BAR_H    16
#if YETI_OLED_FLIP
#define FACE_Y0  0
#define BAR_Y0   48
#else
#define FACE_Y0  16
#define BAR_Y0   0
#endif
#define EYE_H    28
#define EYE_CY   (FACE_Y0 + 20)
#define GAZE_Y   3
#define MOUTH_Y  (FACE_Y0 + 42)
#else
#define BAR_H    0
#define FACE_Y0  0
#define BAR_Y0   0
#define EYE_H    34
#define EYE_CY   25
#define GAZE_Y   5
#define MOUTH_Y  53
#endif

static Adafruit_SSD1306 s_oled(128, 64, &Wire, -1);
static bool s_ok = false;

static Mood     s_mood = MOOD_IDLE;
static float    s_gaze_in_x = NAN, s_gaze_in_y = NAN;
static float    s_mouth_in = 0;
static bool     s_net = false;
static uint32_t s_toast_until = 0;
static char     s_toast[22] = "";
static uint8_t  s_contrast = 0xFF;
static bool     s_power = true;

// Estado animado (aproxima dos alvos a cada quadro).
static float gx = 0, gy = 0, tgx = 0, tgy = 0;
static float lid = 0, mouth = 0, happy = 0;
static uint32_t next_saccade = 0;

static inline float approach(float v, float t, float k) { return v + (t - v) * k; }

void face_begin(void) {
    Wire.begin(YETI_PIN_SDA, YETI_PIN_SCL, 400000);
    Wire.beginTransmission(YETI_OLED_ADDR);
    s_ok = Wire.endTransmission() == 0 && s_oled.begin(SSD1306_SWITCHCAPVCC, YETI_OLED_ADDR);
    Serial.printf("[face] OLED 0x%02X %s\n", YETI_OLED_ADDR, s_ok ? "ok" : "AUSENTE");
    if (!s_ok) return;
    if (YETI_OLED_FLIP) s_oled.setRotation(2);
    s_oled.cp437(true);                          // \xF8 = °
    s_oled.clearDisplay();
    s_oled.display();
}

void face_set_mood(Mood m) { s_mood = m; }
Mood face_mood(void) { return s_mood; }
void face_set_gaze(float x, float y) { s_gaze_in_x = x; s_gaze_in_y = y; }
void face_set_mouth(float level) { s_mouth_in = constrain(level, 0.0f, 1.0f); }
void face_set_net(bool ok) { s_net = ok; }
void face_set_bored(bool b) { s_bored = b; }
void face_toast(const char *msg) {
    strncpy(s_toast, msg, sizeof(s_toast) - 1);
    s_toast_until = millis() + 2000;
}

// Brilho → contraste do SSD1306 (só manda quando muda bastante: cada comando é I2C).
void face_set_brightness(uint8_t v) {
    if (!s_ok || abs((int)v - (int)s_contrast) < 16) return;
    s_contrast = v;
    s_oled.ssd1306_command(SSD1306_SETCONTRAST);
    s_oled.ssd1306_command(v);
}

void face_set_power(bool on) {
    if (!s_ok || on == s_power) return;
    s_power = on;
    s_oled.ssd1306_command(on ? SSD1306_DISPLAYON : SSD1306_DISPLAYOFF);
}
bool face_power(void) { return s_power; }

static void center(const char *s, int y, int size) {
    s_oled.setTextSize(size);
    int w = strlen(s) * 6 * size;
    s_oled.setCursor(w < 128 ? (128 - w) / 2 : 0, y);
    s_oled.print(s);
}

// Olho: retângulo arredondado com pálpebra; ^ no feliz; sobrancelha brava no alarme.
static void draw_eye(int cx, int cy, int side, float sc = 1) {
    const int W = 26, H = (int)(EYE_H * sc);
    int h = (int)(H * (1.0f - lid));
    if (h < 3) h = 3;
    int top = cy - h / 2 + (H - h) / 4;
    s_oled.fillRoundRect(cx - W / 2, top, W, h, h < 14 ? h / 2 : 7, SSD1306_WHITE);
    if (happy > 0.05f) {
        int oy = (int)(cy + H * (1.05f - 0.5f * happy));
        s_oled.fillCircle(cx, oy, W * 0.62f, SSD1306_BLACK);
    }
    if (s_mood == MOOD_ALARM) {
        int ix = cx - side * W / 2;
        s_oled.fillTriangle(ix - side * 2, top - 1, cx + side * (W / 2 + 2), top - 1,
                            ix - side * 2, top + 13, SSD1306_BLACK);
    }
}

static void draw_dizzy(int cx, int cy) {
    float a = millis() * 0.008f;
    for (int r = 4; r <= 14; r += 5) {
        s_oled.drawCircle(cx, cy, r, SSD1306_WHITE);
        float b = a + r;
        s_oled.fillCircle(cx + (int)(r * cosf(b)), cy + (int)(r * sinf(b)), 2, SSD1306_WHITE);
    }
}

static void draw_face(void) {
    uint32_t now = millis();
    Quirks q = quirks_tick(s_mood, now);
    if (!isnan(s_gaze_in_x)) {
        tgx = s_gaze_in_x; tgy = s_gaze_in_y;
    } else if (q.look) {
        tgx = q.gx; tgy = q.gy;
    } else if (now >= next_saccade) {
        tgx = random(-100, 101) / 100.0f;
        tgy = random(-60, 61) / 100.0f;
        if (random(3) == 0) tgx = tgy = 0;
        next_saccade = now + random(1200, 4000) * (s_bored ? 2 : 1);
    }
    float gk = s_bored ? 0.15f : 0.4f;
    gx = approach(gx, tgx, gk);
    gy = approach(gy, tgy, gk);

    float lid_t = q.lid;
    if (s_mood == MOOD_SLEEPY) lid_t = 0.65f;
    if (quirk_blink(now) && s_mood != MOOD_ALARM && s_mood != MOOD_DIZZY) lid_t = 1.0f;
    lid = approach(lid, lid_t, 0.6f);
    happy = approach(happy, s_mood == MOOD_HAPPY ? 1.0f : 0.0f, 0.35f);
    mouth = approach(mouth, s_mouth_in, 0.5f);

    int shiver = s_mood == MOOD_COLD ? (int)random(-1, 2) : 0;
    int ex = (int)(gx * 8) + shiver, ey = (int)(gy * GAZE_Y);
    const int CY = EYE_CY;

    if (s_mood == MOOD_DIZZY) {
        draw_dizzy(38 + ex, CY + ey);
        draw_dizzy(90 + ex, CY + ey);
    } else {
        draw_eye(38 + ex, CY + ey, -1, q.eye_l);
        draw_eye(90 + ex, CY + ey, 1, q.eye_r);
    }

    int mx = 64 + ex / 2;
    if (s_mood == MOOD_HAPPY) {
        s_oled.drawLine(mx - 9, MOUTH_Y - 3, mx - 4, MOUTH_Y + 1, SSD1306_WHITE);
        s_oled.drawLine(mx - 4, MOUTH_Y + 1, mx + 4, MOUTH_Y + 1, SSD1306_WHITE);
        s_oled.drawLine(mx + 4, MOUTH_Y + 1, mx + 9, MOUTH_Y - 3, SSD1306_WHITE);
    } else if (s_mood == MOOD_TALK || s_mood == MOOD_LISTEN) {
        int h = 2 + (int)(mouth * (BAR_H ? 8 : 10));
        s_oled.fillRoundRect(mx - 7, MOUTH_Y - h / 2, 14, h, h / 2 < 3 ? h / 2 : 3, SSD1306_WHITE);
    } else if (s_mood == MOOD_ALARM) {
        s_oled.fillRect(mx - 10, MOUTH_Y - 2, 20, 3, SSD1306_WHITE);
    } else if (q.yawn > 0.05f) {                 // bocejo: boca que abre e fecha
        int h = 3 + (int)(q.yawn * 7);
        s_oled.fillRoundRect(mx - 4 - (int)(q.yawn * 2), MOUTH_Y - h / 2, 8 + (int)(q.yawn * 4), h, 3, SSD1306_WHITE);
    } else {
        s_oled.fillRect(mx - 4, MOUTH_Y - 1, 8, 2, SSD1306_WHITE);
    }

    if (s_mood == MOOD_SLEEPY) {
        s_oled.setTextSize(1);
        int k = (now / 600) % 3;
        for (int i = 0; i <= k; i++) { s_oled.setCursor(108 + i * 5, FACE_Y0 + 12 - i * 5); s_oled.print('z'); }
    } else if (s_mood == MOOD_HOT) {
        int dy = (now / 60) % 20;
        s_oled.fillCircle(118, FACE_Y0 + 12 + dy, 3, SSD1306_WHITE);
        s_oled.fillTriangle(115, FACE_Y0 + 11 + dy, 121, FACE_Y0 + 11 + dy, 118, FACE_Y0 + 5 + dy, SSD1306_WHITE);
    } else if (s_mood == MOOD_LISTEN) {
        int r = 3 + (int)(mouth * 6);
        s_oled.drawCircle(4, EYE_CY, r, SSD1306_WHITE);
        s_oled.drawCircle(123, EYE_CY, r, SSD1306_WHITE);
    }
}

// ── Telas dos sensores: 48 linhas azuis (bicolor) ou abaixo do título (monocor) ──
#if YETI_OLED_BICOLOR
#define PG_Y0 FACE_Y0
#else
#define PG_Y0 10
#endif

static void text_at(const char *s, int x, int y, int size) {
    s_oled.setTextSize(size);
    s_oled.setCursor(x, y);
    s_oled.print(s);
}

static void page_clima(const YetiSensors &v, int y) {
    char buf[24];
    if (isnan(v.temp_c)) snprintf(buf, sizeof(buf), "--.-\xF8" "C");
    else                 snprintf(buf, sizeof(buf), "%.1f\xF8" "C", v.temp_c);
    center(buf, y + 2, 2);
    if (isnan(v.rh)) snprintf(buf, sizeof(buf), "umidade --");
    else             snprintf(buf, sizeof(buf), "umidade %.0f%%", v.rh);
    center(buf, y + 22, 1);
    if (!isnan(v.temp_c)) {
        snprintf(buf, sizeof(buf), "sensacao %.0f\xF8" "C", feels_like(v.temp_c, v.rh));
        center(buf, y + 34, 1);
    }
}

static void page_luz(const YetiSensors &v, int y) {
    char buf[16];
    if (isnan(v.lux_v)) snprintf(buf, sizeof(buf), "-- lx");
    else                snprintf(buf, sizeof(buf), "%.0f lx", v.lux_v);
    center(buf, y + 2, 2);
    s_oled.drawRoundRect(14, y + 22, 100, 9, 3, SSD1306_WHITE);       // barra em escala log
    int w = isnan(v.lux_v) ? 0 : (int)(96 * lux_frac(v.lux_v));
    if (w > 0) s_oled.fillRoundRect(16, y + 24, w, 5, 2, SSD1306_WHITE);
    if (!isnan(v.lux_v)) center(lux_label(v.lux_v), y + 36, 1);
}

static void page_presenca(const YetiSensors &v, int y) {
    char buf[16];
    bool here = v.motion || (v.motion_ms && millis() - v.motion_ms < 10000);
    int cx = 22, cy = y + 18;                                          // bonequinho
    if (here) {
        s_oled.fillCircle(cx, cy - 6, 6, SSD1306_WHITE);
        s_oled.fillRoundRect(cx - 10, cy + 2, 20, 14, 6, SSD1306_WHITE);
    } else {
        s_oled.drawCircle(cx, cy - 6, 6, SSD1306_WHITE);
        s_oled.drawRoundRect(cx - 10, cy + 2, 20, 14, 6, SSD1306_WHITE);
    }
    if (v.motion && (millis() / 300) % 2) s_oled.drawCircle(cx, cy + 1, 21, SSD1306_WHITE);
    text_at(here ? "alguem" : "ninguem", 44, y + 8, 2);
    ago(buf, sizeof(buf), v.motion_ms);
    text_at(buf, 44, y + 30, 1);
}

static void page_movimento(const YetiSensors &v, int y) {
    char buf[12];
    const int cx = 26, cy = y + 23, R = 22;                            // nível de bolha
    s_oled.drawCircle(cx, cy, R, SSD1306_WHITE);
    s_oled.drawCircle(cx, cy, 7, SSD1306_WHITE);
    float bx, by;
    tilt_xy(v, &bx, &by);
    float m = sqrtf(bx * bx + by * by);
    if (m > 1) { bx /= m; by /= m; }
    s_oled.fillCircle(cx + (int)(bx * (R - 6)), cy + (int)(by * (R - 6)), 5, SSD1306_WHITE);
    float deg = tilt_deg(v);
    snprintf(buf, sizeof(buf), "%.0f\xF8", deg);
    text_at(buf, 58, y + 6, 2);
    text_at(deg < 5 ? "nivelado" : "inclinado", 58, y + 26, 1);
    if (v.shake_ms && millis() - v.shake_ms < 3000) text_at("tonto!", 58, y + 37, 1);
}

static void page_bateria(int y) {
    char buf[12];
    float vb = body_vbat();
    int pct = body_vbat_pct();
    bool usb = vb > 4.35f;                                             // acima de LiPo cheia = USB
    s_oled.drawRoundRect(6, y + 8, 56, 26, 4, SSD1306_WHITE);
    s_oled.fillRect(62, y + 16, 4, 10, SSD1306_WHITE);
    int w = pct * 50 / 100;
    if (pct < 15 && !usb && (millis() / 400) % 2) w = 0;               // fraca: pisca
    if (w > 0) s_oled.fillRect(9, y + 11, w, 20, SSD1306_WHITE);
    if (usb) {                                                         // raio
        s_oled.fillTriangle(37, y + 11, 27, y + 23, 34, y + 23, SSD1306_BLACK);
        s_oled.fillTriangle(34, y + 19, 41, y + 19, 31, y + 31, SSD1306_BLACK);
        text_at("USB", 74, y + 8, 2);
    } else {
        snprintf(buf, sizeof(buf), "%d%%", pct);
        text_at(buf, 74, y + 8, 2);
    }
    snprintf(buf, sizeof(buf), "%.2f V", vb);
    text_at(buf, 74, y + 28, 1);
}

static void page_rede(int y) {
    char buf[24];
    bool ok = WiFi.isConnected();
    center(ok ? "WiFi ok" : "sem WiFi", y, 2);
    snprintf(buf, sizeof(buf), "%.21s", wifi_name().c_str());     // nome da rede (21 cabem)
    center(buf, y + 18, 1);
    if (ok) {
        center(WiFi.localIP().toString().c_str(), y + 28, 1);
        snprintf(buf, sizeof(buf), "%d dBm  canal %d", (int)WiFi.RSSI(), (int)WiFi.channel());
        center(buf, y + 38, 1);
    }
}

static void draw_page(int p) {
    const YetiSensors &v = sensors();
    s_oled.setTextColor(SSD1306_WHITE);
    switch (p) {
        case PG_CLIMA:     page_clima(v, PG_Y0); break;
        case PG_LUZ:       page_luz(v, PG_Y0); break;
        case PG_PRESENCA:  page_presenca(v, PG_Y0); break;
        case PG_MOVIMENTO: page_movimento(v, PG_Y0); break;
        case PG_BATERIA:   page_bateria(PG_Y0); break;
        default:           page_rede(PG_Y0); break;
    }
}

// Título da tela e "n/N" numa linha (faixa amarela no bicolor, topo no monocor).
static void draw_title(int pg, int y) {
    char n[8];
    s_oled.setTextColor(SSD1306_WHITE);
    text_at(PAGE_TITLE[pg], 4, y, 1);
    snprintf(n, sizeof(n), "%d/%d", page_index() + 1, page_count());
    text_at(n, 124 - 6 * strlen(n), y, 1);
}

// Barra amarela (só no OLED bicolor): apagada com os olhos na tela. Acende com
// mensagem (volume, sem WiFi…) ou nas telas dos sensores, com o título.
static void draw_bar(int pg) {
    if (millis() < s_toast_until) {
        s_oled.setTextColor(SSD1306_WHITE);
        center(s_toast, BAR_Y0 + 4, 1);
    } else if (pg >= 0) {
        draw_title(pg, BAR_Y0 + 4);
    }
}

void face_draw(void) {
    if (!s_ok || !s_power) return;
    s_oled.clearDisplay();
    int pg = page_tick();
    if (pg >= 0) draw_page(pg);
    else         draw_face();

#if YETI_OLED_BICOLOR
    draw_bar(pg);
#else
    if (pg >= 0) draw_title(pg, 0);
    if (millis() < s_toast_until) {
        s_oled.fillRect(0, 55, 128, 9, SSD1306_WHITE);
        s_oled.setTextColor(SSD1306_BLACK);
        center(s_toast, 56, 1);
        s_oled.setTextColor(SSD1306_WHITE);
    }
    if (pg < 0) {
        if (s_net) s_oled.fillCircle(125, 2, 2, SSD1306_WHITE);
        else       s_oled.drawCircle(125, 2, 2, SSD1306_WHITE);
    }
#endif
    // Alarme: tela inteira pisca invertida (no OLED não há cor).
    s_oled.invertDisplay(s_mood == MOOD_ALARM && (millis() / 250) % 2);
    s_oled.display();
}
