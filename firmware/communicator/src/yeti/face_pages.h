#pragma once
// Telas dos sensores, comuns aos dois rostos (TFT e OLED). Dois toques abrem; um toque
// avança (da última volta à primeira); dois toques fecham; sem toque por YETI_INFO_MS,
// fecham sozinhas. Só entram as telas cujo sensor existe (rede sempre).
#include <Arduino.h>
#include <math.h>
#include "face.h"
#include "sensors.h"
#include "body.h"
#include <WiFi.h>

enum Page : uint8_t { PG_CLIMA, PG_LUZ, PG_PRESENCA, PG_MOVIMENTO, PG_BATERIA, PG_REDE, PG_N };
static const char *const PAGE_TITLE[PG_N] = { "CLIMA", "LUZ", "PRESENCA", "MOVIMENTO", "BATERIA", "REDE" };

static int8_t   s_page = -1;                     // -1 = fora das telas
static uint32_t s_page_until = 0, s_page_ms = 300000;

static bool page_ok(int p) {
    const YetiSensors &v = sensors();
    switch (p) {
        case PG_CLIMA:     return v.htu || v.aht;
        case PG_LUZ:       return v.lux || v.ldr;
        case PG_PRESENCA:  return v.pir;
        case PG_MOVIMENTO: return v.imu;
        case PG_BATERIA:   return !isnan(body_vbat());
        default:           return true;
    }
}

// Vai para a próxima tela disponível depois de `from` (da última volta à primeira) e
// renova o prazo de fechar.
static void page_goto(int from) {
    for (int i = 1; i <= PG_N; i++) {
        int p = (from + i + PG_N) % PG_N;
        if (page_ok(p)) { s_page = p; s_page_until = millis() + s_page_ms; return; }
    }
    s_page = -1;
}

static int page_count(void) { int n = 0; for (int p = 0; p < PG_N; p++) n += page_ok(p); return n; }
static int page_index(void) { int n = 0; for (int p = 0; p < s_page; p++) n += page_ok(p); return n; }

// Chamar no começo de cada quadro; devolve a tela atual ou -1.
static int page_tick(void) {
    if (s_page >= 0 && (int32_t)(millis() - s_page_until) >= 0) s_page = -1;   // sem toque: fecha
    return s_page;
}

void face_show_info(uint32_t ms) { s_page_ms = ms; page_goto(PG_N - 1); }
bool face_info_active(void) { return s_page >= 0; }
void face_info_close(void) { s_page = -1; }
const char *face_info_title(void) { return s_page >= 0 ? PAGE_TITLE[s_page] : nullptr; }
bool face_info_next(void) {
    if (s_page < 0) return false;
    page_goto(s_page);
    return true;
}

// Nome da rede: a conectada ou, sem conexão, a configurada.
static String wifi_name(void) {
    if (WiFi.isConnected()) return WiFi.SSID();
#ifdef WIFI_SSID
    return WIFI_SSID;
#else
    return "";
#endif
}

// Textos comuns.
static const char *lux_label(float lx) {
    return lx < 3 ? "escuro" : lx < 50 ? "penumbra" : lx < 1000 ? "claro" : "sol";
}
static float lux_frac(float lx) { return constrain(log10f(lx + 1) / 4.0f, 0.0f, 1.0f); }   // 0..10k lx
// "agora", "ha 40 s", "ha 3 min", "ha 2 h"
static void ago(char *buf, size_t n, uint32_t ms) {
    if (!ms) { snprintf(buf, n, "nunca"); return; }
    uint32_t s = (millis() - ms) / 1000;
    if (s < 5)         snprintf(buf, n, "agora");
    else if (s < 60)   snprintf(buf, n, "ha %lu s", (unsigned long)s);
    else if (s < 3600) snprintf(buf, n, "ha %lu min", (unsigned long)(s / 60));
    else               snprintf(buf, n, "ha %lu h", (unsigned long)(s / 3600));
}
