#include <Arduino.h>
#include <math.h>
#include <WiFi.h>
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "comm_config.h"
#include "yeti_config.h"
#include "face.h"
#include "face_anim.h"
#include "sensors.h"
#include "face_pages.h"

// Módulo 1.3" de 7 pinos: sem CS, por isso SPI modo 3. Controlador 240×320 com painel
// 240×240; o LovyanGFX ajusta o offset de cada rotação pelo memory_height.
class YetiLcd : public lgfx::LGFX_Device {
    lgfx::Panel_ST7789 _panel;
    lgfx::Bus_SPI      _bus;
    lgfx::Light_PWM    _light;

public:
    YetiLcd() {
        auto b = _bus.config();
        b.spi_host   = SPI2_HOST;
        b.spi_mode   = 3;
        b.freq_write = YETI_TFT_HZ;
        b.freq_read  = 16000000;
        b.spi_3wire  = true;
        b.use_lock   = true;
        b.dma_channel = SPI_DMA_CH_AUTO;
        b.pin_sclk = YETI_PIN_TFT_SCK;
        b.pin_mosi = YETI_PIN_TFT_MOSI;
        b.pin_miso = -1;
        b.pin_dc   = YETI_PIN_TFT_DC;
        _bus.config(b);
        _panel.setBus(&_bus);

        auto p = _panel.config();
        p.pin_cs   = -1;
        p.pin_rst  = YETI_PIN_TFT_RST;
        p.pin_busy = -1;
        p.memory_width  = 240;
        p.memory_height = 320;
        p.panel_width   = 240;
        p.panel_height  = 240;
        p.readable  = false;
        p.invert    = true;          // IPS: cores invertidas no ST7789
        p.rgb_order = false;
        p.bus_shared = false;
        _panel.config(p);

        auto l = _light.config();
        l.pin_bl = YETI_PIN_TFT_BL;
        l.invert = false;
        l.freq   = 12000;
        l.pwm_channel = YETI_TFT_BL_CH;
        _light.config(l);
        _panel.setLight(&_light);

        setPanel(&_panel);
    }
};

static YetiLcd      s_lcd;
static LGFX_Sprite  s_spr(&s_lcd);
static bool         s_ok = false;

static Mood     s_mood = MOOD_IDLE;
static uint32_t s_mood_since = 0;
static float    s_gaze_in_x = NAN, s_gaze_in_y = NAN;
static float    s_mouth_in = 0;
static bool     s_net = false;
static uint32_t s_toast_until = 0;
static char     s_toast[24] = "";

// Estado animado (aproxima dos alvos a cada quadro).
static float gx = 0, gy = 0, tgx = 0, tgy = 0;   // olhar
static float lid = 0;                            // 0 aberto .. 1 fechado
static float mouth = 0;
static float happy = 0;                          // 0..1 olhos ^ ^
static uint32_t next_saccade = 0;

static inline float approach(float v, float t, float k) { return v + (t - v) * k; }

void face_begin(void) {
    s_ok = s_lcd.init();
    s_lcd.setRotation(YETI_TFT_ROTATION);
    s_lcd.setBrightness(160);
    s_lcd.fillScreen(TFT_BLACK);
    s_spr.setColorDepth(16);
    s_spr.setPsram(false);                       // RAM interna: DMA mais rápido
    if (!s_spr.createSprite(240, 240)) {          // sem 115 KB livres (C3): 8 bit, 57 KB
        s_spr.setColorDepth(8);
        if (!s_spr.createSprite(240, 240)) s_ok = false;
    }
    Serial.printf("[face] sprite %d bit, heap livre %u\n", s_spr.getColorDepth(),
                  (unsigned)ESP.getFreeHeap());
    s_mood_since = millis();
}

void face_set_mood(Mood m) {
    if (m != s_mood) { s_mood = m; s_mood_since = millis(); }
}
Mood face_mood(void) { return s_mood; }
void face_set_gaze(float x, float y) { s_gaze_in_x = x; s_gaze_in_y = y; }
void face_set_mouth(float level) { s_mouth_in = constrain(level, 0.0f, 1.0f); }
static uint8_t s_bl = 160;
static bool    s_power = true;
void face_set_brightness(uint8_t v) { s_bl = v; if (s_power) s_lcd.setBrightness(v); }
void face_set_power(bool on) {
    if (on == s_power) return;
    s_power = on;
    s_lcd.setBrightness(on ? s_bl : 0);
}
bool face_power(void) { return s_power; }
void face_set_net(bool ok) { s_net = ok; }
void face_set_bored(bool b) { s_bored = b; }
void face_toast(const char *msg) {
    strncpy(s_toast, msg, sizeof(s_toast) - 1);
    s_toast_until = millis() + 2000;
}

static uint16_t mood_color(void) {
    switch (s_mood) {
        case MOOD_ALARM:  return (millis() / 250) % 2 ? s_spr.color565(255, 40, 30) : s_spr.color565(120, 0, 0);
        case MOOD_TALK:   return s_spr.color565(90, 255, 140);
        case MOOD_LISTEN: return s_spr.color565(120, 200, 255);
        case MOOD_COLD:   return s_spr.color565(110, 170, 255);
        case MOOD_HOT:    return s_spr.color565(255, 160, 60);
        case MOOD_SLEEPY: return s_spr.color565(120, 140, 160);
        default:          return s_spr.color565(190, 245, 255);
    }
}

// Um olho: retângulo arredondado com pálpebra (corta de cima), modo ^ (feliz) e
// sobrancelha brava (triângulo preto no canto interno).
static void draw_eye(int cx, int cy, int side, uint16_t col, float sc = 1) {
    const int W = 58, H = (int)(78 * sc);
    int h = (int)(H * (1.0f - lid));
    if (h < 6) h = 6;
    int top = cy - h / 2 + (H - h) / 4;          // fecha mais de cima que de baixo
    s_spr.fillRoundRect(cx - W / 2, top, W, h, h < 30 ? h / 2 : 22, col);

    if (happy > 0.05f) {                         // corta a metade de baixo: ^
        int oy = (int)(cy + H * (1.05f - 0.5f * happy));
        s_spr.fillEllipse(cx, oy, W * 0.75f, H * 0.62f, TFT_BLACK);
    }
    if (s_mood == MOOD_ALARM) {                  // sobrancelha brava
        int ix = cx - side * W / 2;              // canto interno
        s_spr.fillTriangle(ix - side * 4, top - 2, cx + side * W / 2 + side * 4, top - 2,
                           ix - side * 4, top + 30, TFT_BLACK);
    }
}

static void draw_dizzy(int cx, int cy, uint16_t col) {
    float a = millis() * 0.4f;
    for (int i = 0; i < 3; i++) {
        int r = 12 + i * 11;
        float s = fmodf(a + i * 120, 360.0f);
        s_spr.fillArc(cx, cy, r, r + 5, s, s + 250, col);
    }
}

static void draw_face(void) {
    uint32_t now = millis();
    uint16_t col = mood_color();
    Quirks q = quirks_tick(s_mood, now);

    // Olhar: entrada da IMU/som, senão trejeito, senão sacadas aleatórias (mais lentas no tédio).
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
    float gk = s_bored ? 0.12f : 0.35f;
    gx = approach(gx, tgx, gk);
    gy = approach(gy, tgy, gk);

    // Piscar (não pisca bravo nem tonto); pálpebra pesada no tédio.
    float lid_t = q.lid;
    if (s_mood == MOOD_SLEEPY) lid_t = 0.62f + 0.08f * sinf(now / 900.0f);
    if (quirk_blink(now) && s_mood != MOOD_ALARM && s_mood != MOOD_DIZZY) lid_t = 1.0f;
    lid = approach(lid, lid_t, 0.55f);
    happy = approach(happy, s_mood == MOOD_HAPPY ? 1.0f : 0.0f, 0.3f);
    mouth = approach(mouth, s_mouth_in, 0.5f);

    int shiver = s_mood == MOOD_COLD ? (int)random(-2, 3) : 0;
    int ex = (int)(gx * 18) + shiver, ey = (int)(gy * 14);
    const int CY = 100;

    s_spr.fillScreen(TFT_BLACK);
    if (s_mood == MOOD_DIZZY) {
        draw_dizzy(68 + ex, CY + ey, col);
        draw_dizzy(172 + ex, CY + ey, col);
    } else {
        draw_eye(68 + ex, CY + ey, -1, col, q.eye_l);
        draw_eye(172 + ex, CY + ey, 1, col, q.eye_r);
    }

    // Boca: sorriso no feliz, abre com a voz no TALK/LISTEN, pequena no resto.
    int mx = 120 + ex / 2;
    if (s_mood == MOOD_HAPPY) {
        s_spr.fillArc(mx, 160, 22, 28, 20, 160, col);
    } else if (s_mood == MOOD_TALK || s_mood == MOOD_LISTEN) {
        int h = 6 + (int)(mouth * 30);
        s_spr.fillRoundRect(mx - 16, 182 - h / 2, 32, h, h / 2 < 8 ? h / 2 : 8, col);
    } else if (s_mood == MOOD_ALARM) {
        s_spr.fillRoundRect(mx - 22, 178, 44, 10, 5, col);
    } else if (q.yawn > 0.05f) {                 // bocejo: boca oval que abre e fecha
        s_spr.fillEllipse(mx, 182, 10 + (int)(q.yawn * 6), 3 + (int)(q.yawn * 20), col);
    } else {
        s_spr.fillRoundRect(mx - 10, 180, 20, 6, 3, col);
    }

    // Extras por humor.
    if (s_mood == MOOD_SLEEPY) {
        s_spr.setTextColor(col);
        s_spr.setFont(&fonts::Font4);
        int k = (now / 600) % 3;
        for (int i = 0; i <= k; i++) s_spr.drawString("z", 196 + i * 12, 40 - i * 14);
    } else if (s_mood == MOOD_HOT) {
        int dy = (now / 40) % 60;
        s_spr.fillCircle(214, 52 + dy, 7, s_spr.color565(120, 200, 255));
        s_spr.fillTriangle(207, 50 + dy, 221, 50 + dy, 214, 36 + dy, s_spr.color565(120, 200, 255));
    } else if (s_mood == MOOD_LISTEN) {
        int r = 8 + (int)(mouth * 14);
        s_spr.fillArc(14, 120, r, r + 3, -50, 50, col);
        s_spr.fillArc(226, 120, r, r + 3, 130, 230, col);
    }
}

// ── Telas dos sensores: título em cima, conteúdo em 40..205, pontos das telas embaixo ──
static const uint16_t C_TXT = 0xBFFF;   // ~ (190, 245, 255)
static const uint16_t C_DIM = 0x7474;   // ~ (120, 140, 160)

static void deg_mark(int x, int y, int r, uint16_t c) {             // ° desenhado
    s_spr.drawCircle(x, y, r, c);
    s_spr.drawCircle(x, y, r - 1, c);
}

static void page_clima(const YetiSensors &v) {
    char buf[24];
    uint16_t col = C_TXT;
    float f = isnan(v.temp_c) ? NAN : feels_like(v.temp_c, v.rh);
    if (!isnan(f) && f >= YETI_HOT_C)           col = s_spr.color565(255, 160, 60);
    if (!isnan(v.temp_c) && v.temp_c <= YETI_COLD_C) col = s_spr.color565(110, 170, 255);
    s_spr.setTextColor(col);
    s_spr.setFont(&fonts::FreeSansBold24pt7b);
    if (isnan(v.temp_c)) snprintf(buf, sizeof(buf), "--.-");
    else                 snprintf(buf, sizeof(buf), "%.1f", v.temp_c);
    s_spr.drawString(buf, 112, 82);
    deg_mark(112 + s_spr.textWidth(buf) / 2 + 10, 62, 6, col);
    s_spr.setTextColor(C_TXT);
    s_spr.setFont(&fonts::FreeSans18pt7b);
    if (isnan(v.rh)) snprintf(buf, sizeof(buf), "-- %%");
    else             snprintf(buf, sizeof(buf), "%.0f %%", v.rh);
    s_spr.drawString(buf, 120, 140);
    if (!isnan(f)) {
        s_spr.setFont(&fonts::FreeSans12pt7b);
        s_spr.setTextColor(C_DIM);
        snprintf(buf, sizeof(buf), "sensacao %.0f C", f);
        s_spr.drawString(buf, 120, 190);
    }
}

static void page_luz(const YetiSensors &v) {
    char buf[16];
    s_spr.setTextColor(C_TXT);
    s_spr.setFont(&fonts::FreeSansBold24pt7b);
    if (isnan(v.lux_v)) snprintf(buf, sizeof(buf), "--");
    else                snprintf(buf, sizeof(buf), "%.0f", v.lux_v);
    s_spr.drawString(buf, 120, 80);
    s_spr.setFont(&fonts::FreeSans12pt7b);
    s_spr.drawString("lux", 120, 115);
    s_spr.drawRoundRect(30, 140, 180, 20, 10, C_DIM);                  // escala log 0..10k lx
    int w = isnan(v.lux_v) ? 0 : (int)(174 * lux_frac(v.lux_v));
    if (w > 6) s_spr.fillRoundRect(33, 143, w, 14, 7, s_spr.color565(255, 220, 90));
    if (!isnan(v.lux_v)) { s_spr.setTextColor(C_DIM); s_spr.drawString(lux_label(v.lux_v), 120, 190); }
}

static void page_presenca(const YetiSensors &v) {
    char buf[16];
    bool here = v.motion || (v.motion_ms && millis() - v.motion_ms < 10000);
    uint16_t col = here ? s_spr.color565(90, 255, 140) : C_DIM;
    if (here) {                                                        // bonequinho
        s_spr.fillCircle(120, 72, 22, col);
        s_spr.fillRoundRect(84, 100, 72, 50, 24, col);
    } else {
        s_spr.drawCircle(120, 72, 22, col);
        s_spr.drawRoundRect(84, 100, 72, 50, 24, col);
    }
    if (v.motion) {                                                    // ondas enquanto há movimento
        int r = 70 + (millis() / 25) % 30;
        s_spr.drawArc(120, 100, r, r - 2, 200, 340, col);
    }
    s_spr.setTextColor(C_TXT);
    s_spr.setFont(&fonts::FreeSans18pt7b);
    s_spr.drawString(here ? "alguem aqui" : "ninguem", 120, 176);
    s_spr.setFont(&fonts::FreeSans12pt7b);
    s_spr.setTextColor(C_DIM);
    ago(buf, sizeof(buf), v.motion_ms);
    s_spr.drawString(buf, 120, 206);
}

static void page_movimento(const YetiSensors &v) {
    char buf[16];
    const int cx = 120, cy = 108, R = 70;                              // nível de bolha
    s_spr.drawCircle(cx, cy, R, C_DIM);
    s_spr.drawCircle(cx, cy, R - 1, C_DIM);
    s_spr.drawCircle(cx, cy, 20, C_DIM);
    s_spr.drawFastHLine(cx - R, cy, 18, C_DIM);
    s_spr.drawFastHLine(cx + R - 18, cy, 18, C_DIM);
    s_spr.drawFastVLine(cx, cy - R, 18, C_DIM);
    s_spr.drawFastVLine(cx, cy + R - 18, 18, C_DIM);
    float bx, by;
    tilt_xy(v, &bx, &by);
    float m = sqrtf(bx * bx + by * by);
    if (m > 1) { bx /= m; by /= m; }
    float deg = tilt_deg(v);
    uint16_t col = deg < 5 ? s_spr.color565(90, 255, 140) : s_spr.color565(255, 220, 90);
    s_spr.fillCircle(cx + (int)(bx * (R - 16)), cy + (int)(by * (R - 16)), 14, col);
    s_spr.setTextColor(C_TXT);
    s_spr.setFont(&fonts::FreeSans12pt7b);
    bool dizzy = v.shake_ms && millis() - v.shake_ms < 3000;
    snprintf(buf, sizeof(buf), dizzy ? "tonto!" : deg < 5 ? "nivelado" : "%.0f graus", deg);
    s_spr.drawString(buf, 120, 204);
}

static void page_bateria(void) {
    char buf[16];
    float vb = body_vbat();
    int pct = body_vbat_pct();
    bool usb = vb > 4.35f;                                             // acima de LiPo cheia = USB
    uint16_t col = usb || pct >= 50 ? s_spr.color565(90, 255, 140)
                 : pct >= 20 ? s_spr.color565(255, 220, 90) : s_spr.color565(255, 70, 50);
    s_spr.drawRoundRect(40, 66, 150, 76, 12, C_TXT);
    s_spr.drawRoundRect(41, 67, 148, 74, 11, C_TXT);
    s_spr.fillRoundRect(190, 88, 12, 32, 4, C_TXT);
    int w = pct * 138 / 100;
    if (pct < 15 && !usb && (millis() / 400) % 2) w = 0;               // fraca: pisca
    if (w > 8) s_spr.fillRoundRect(46, 72, w, 64, 8, col);
    if (usb) {                                                         // raio
        s_spr.fillTriangle(124, 76, 100, 108, 118, 108, TFT_BLACK);
        s_spr.fillTriangle(112, 102, 132, 102, 106, 134, TFT_BLACK);
    }
    s_spr.setTextColor(C_TXT);
    s_spr.setFont(&fonts::FreeSansBold18pt7b);
    if (usb) snprintf(buf, sizeof(buf), "USB");
    else     snprintf(buf, sizeof(buf), "%d%%", pct);
    s_spr.drawString(buf, 120, 174);
    s_spr.setFont(&fonts::FreeSans12pt7b);
    s_spr.setTextColor(C_DIM);
    snprintf(buf, sizeof(buf), "%.2f V", vb);
    s_spr.drawString(buf, 120, 206);
}

static void page_rede(void) {
    char buf[32];
    bool ok = WiFi.isConnected();
    int rssi = ok ? WiFi.RSSI() : -100;
    int bars = rssi > -55 ? 4 : rssi > -65 ? 3 : rssi > -75 ? 2 : rssi > -85 ? 1 : 0;
    for (int i = 0; i < 4; i++) {                                      // barras de sinal
        int h = 14 + i * 14;
        uint16_t c = i < bars ? s_spr.color565(90, 255, 140) : s_spr.color565(50, 60, 70);
        s_spr.fillRoundRect(84 + i * 20, 104 - h, 14, h, 3, c);
    }
    s_spr.setTextColor(C_TXT);
    s_spr.setFont(&fonts::FreeSans18pt7b);
    s_spr.drawString(ok ? "WiFi ok" : "sem WiFi", 120, 128);
    s_spr.setFont(&fonts::FreeSans12pt7b);
    snprintf(buf, sizeof(buf), "%.18s", wifi_name().c_str());     // nome da rede
    s_spr.drawString(buf, 120, 160);
    s_spr.setTextColor(C_DIM);
    if (ok) {
        s_spr.drawString(WiFi.localIP().toString().c_str(), 120, 186);
        snprintf(buf, sizeof(buf), "%d dBm  canal %d", rssi, (int)WiFi.channel());
        s_spr.drawString(buf, 120, 210);
    }
}

static void draw_page(int p) {
    const YetiSensors &v = sensors();
    s_spr.fillScreen(TFT_BLACK);
    s_spr.setTextDatum(middle_center);
    switch (p) {
        case PG_CLIMA:     page_clima(v); break;
        case PG_LUZ:       page_luz(v); break;
        case PG_PRESENCA:  page_presenca(v); break;
        case PG_MOVIMENTO: page_movimento(v); break;
        case PG_BATERIA:   page_bateria(); break;
        default:           page_rede(); break;
    }
    // Título e pontos (um por tela disponível; o atual aceso).
    s_spr.setFont(&fonts::FreeSansBold9pt7b);
    s_spr.setTextColor(C_DIM);
    s_spr.drawString(PAGE_TITLE[p], 120, 16);
    int n = page_count(), k = page_index(), x0 = 120 - (n - 1) * 7;
    for (int i = 0; i < n; i++) {
        if (i == k) s_spr.fillCircle(x0 + i * 14, 232, 4, C_TXT);
        else        s_spr.drawCircle(x0 + i * 14, 232, 3, C_DIM);
    }
    s_spr.setTextDatum(top_left);
}

void face_draw(void) {
    if (!s_ok || !s_power) return;
    int pg = page_tick();
    if (pg >= 0) draw_page(pg);
    else         draw_face();

    // Rodapé e status.
    if (millis() < s_toast_until) {
        s_spr.setFont(&fonts::FreeSans9pt7b);
        s_spr.setTextDatum(bottom_center);
        s_spr.setTextColor(TFT_WHITE);
        s_spr.fillRoundRect(30, 212, 180, 26, 8, s_spr.color565(40, 40, 60));
        s_spr.drawString(s_toast, 120, 233);
        s_spr.setTextDatum(top_left);
    }
    s_spr.fillCircle(232, 8, 3, s_net ? s_spr.color565(40, 200, 90) : s_spr.color565(70, 70, 70));
    s_spr.pushSprite(0, 0);
}
