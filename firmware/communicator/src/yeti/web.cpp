#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <math.h>
#include "comm_config.h"
#include "yeti_config.h"
#include "audio_io.h"
#include "face.h"
#include "sensors.h"
#include "body.h"
#include "web.h"
#include "web_page.h"

static WebServer s_srv(80);
static uint16_t  s_node = 0;

static const char *const MOOD_NAME[] = {
    "ocioso", "feliz", "sonolento", "ouvindo", "falando", "alarme", "tonto", "com frio", "com calor",
};

// Número ou null (NAN vira null no JSON).
static void jnum(String &o, const char *key, float v, int dec) {
    o += '"'; o += key; o += "\":";
    if (isnan(v)) o += "null";
    else          o += String(v, dec);
    o += ',';
}

static void jstr(String &o, const char *key, const char *v) {
    o += '"'; o += key; o += "\":";
    if (!v) { o += "null,"; return; }
    o += '"';
    for (const char *p = v; *p; p++) {
        if (*p == '"' || *p == '\\') o += '\\';
        if ((uint8_t)*p >= 0x20) o += *p;
    }
    o += "\",";
}

static void jbool(String &o, const char *key, bool v) {
    o += '"'; o += key; o += "\":"; o += v ? "true," : "false,";
}

static void send_state(void) {
    const YetiSensors &v = sensors();
    uint32_t now = millis();
    String o;
    o.reserve(640);
    o += '{';
    jstr(o, "nome", COMM_NAME);
    char no[8]; snprintf(no, sizeof(no), "%04X", s_node);
    jstr(o, "no", no);
    jnum(o, "uptime", now / 1000, 0);
    Mood m = face_mood();
    jstr(o, "humor", m < sizeof(MOOD_NAME) / sizeof(*MOOD_NAME) ? MOOD_NAME[m] : "?");
    jnum(o, "volume", audio_volume(), 0);
    jstr(o, "tela", face_info_title());

    bool th = v.htu || v.aht;
    jnum(o, "temp", th ? v.temp_c : NAN, 1);
    jnum(o, "umid", th ? v.rh : NAN, 0);
    jnum(o, "sens", th && !isnan(v.temp_c) ? feels_like(v.temp_c, v.rh) : NAN, 0);
    jnum(o, "quente", YETI_HOT_C, 0);
    jnum(o, "frio", YETI_COLD_C, 0);
    jnum(o, "lux", (v.lux || v.ldr) ? v.lux_v : NAN, 0);

    jbool(o, "pir", v.pir);
    jbool(o, "mov", v.motion);
    jnum(o, "visto", v.motion_ms ? (now - v.motion_ms) / 1000 : NAN, 0);

    jbool(o, "imu", v.imu);
    float tx = 0, ty = 0;
    if (v.imu && v.g0_ok) tilt_xy(v, &tx, &ty);
    jnum(o, "tx", tx, 2);
    jnum(o, "ty", ty, 2);
    jnum(o, "incl", v.imu && v.g0_ok ? tilt_deg(v) : NAN, 0);
    jbool(o, "tonto", v.shake_ms && now - v.shake_ms < 3000);

    float vb = body_vbat();
    jnum(o, "vbat", vb, 2);
    jnum(o, "bat", body_vbat_pct(), 0);
    jbool(o, "usb", !isnan(vb) && vb > 4.35f);

    bool w = WiFi.isConnected();
    jbool(o, "wifi", w);
    jstr(o, "rede", WiFi.SSID().c_str());
    jnum(o, "rssi", w ? WiFi.RSSI() : NAN, 0);
    jstr(o, "ip", WiFi.localIP().toString().c_str());
    jnum(o, "canal", WiFi.channel(), 0);
    o.setCharAt(o.length() - 1, '}');

    s_srv.sendHeader("Cache-Control", "no-store");
    s_srv.send(200, "application/json", o);
}

static void on_volume(void) {
    if (!s_srv.hasArg("v")) { s_srv.send(400, "text/plain", "falta v"); return; }
    int v = constrain(s_srv.arg("v").toInt(), 0, 100);
    audio_set_volume(v);
    char m[24];
    snprintf(m, sizeof(m), "volume %d%%", v);
    face_toast(m);
    Serial.printf("YETI_EVT web volume=%d\n", v);
    send_state();
}

static void on_telas(void) {
    String a = s_srv.arg("acao");
    if (a == "abrir")        face_show_info(YETI_INFO_MS);
    else if (a == "proxima") { if (!face_info_next()) face_show_info(YETI_INFO_MS); }
    else if (a == "fechar")  face_info_close();
    else { s_srv.send(400, "text/plain", "acao: abrir|proxima|fechar"); return; }
    send_state();
}

void web_begin(uint16_t node_id) {
    s_node = node_id;
    s_srv.on("/", HTTP_GET, [] {
        s_srv.sendHeader("Cache-Control", "no-cache");
        s_srv.send_P(200, "text/html; charset=utf-8", WEB_PAGE);
    });
    s_srv.on("/api", HTTP_GET, send_state);
    s_srv.on("/api/volume", HTTP_POST, on_volume);
    s_srv.on("/api/telas", HTTP_POST, on_telas);
    s_srv.onNotFound([] {
        s_srv.sendHeader("Location", "/");
        s_srv.send(302, "text/plain", "");
    });
    s_srv.begin();
}

void web_tick(void) { s_srv.handleClient(); }
