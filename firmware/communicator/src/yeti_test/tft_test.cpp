// Teste do display do Yeti (env yeti_c3_tft_test): backlight no máximo, tela cheia
// vermelho → verde → azul → branco e depois texto com contador. Sem WiFi, áudio nem
// sensores: só o ST7789. Pinos do yeti_c3 / yeti_c3_lite (yeti_config.h + -D do env).
#include <Arduino.h>
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "yeti_config.h"

class TestLcd : public lgfx::LGFX_Device {
    lgfx::Panel_ST7789 _panel;
    lgfx::Bus_SPI      _bus;
    lgfx::Light_PWM    _light;

public:
    TestLcd() {
        auto b = _bus.config();
        b.spi_host   = SPI2_HOST;
        b.spi_mode   = 3;
        b.freq_write = 20000000;        // metade do normal: tolera fio longo
        b.spi_3wire  = true;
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
        p.memory_width  = 240;
        p.memory_height = 320;
        p.panel_width   = 240;
        p.panel_height  = 240;
        p.readable  = false;
        p.invert    = true;
        _panel.config(p);

        auto l = _light.config();
        l.pin_bl = YETI_PIN_TFT_BL;
        l.freq   = 12000;
        l.pwm_channel = YETI_TFT_BL_CH;
        _light.config(l);
        _panel.setLight(&_light);
        setPanel(&_panel);
    }
};

static TestLcd lcd;

void setup() {
    Serial.begin(115200);
    delay(500);
    Serial.printf("[tft] SCK=%d MOSI=%d DC=%d RST=%d BL=%d rot=%d\n", YETI_PIN_TFT_SCK,
                  YETI_PIN_TFT_MOSI, YETI_PIN_TFT_DC, YETI_PIN_TFT_RST, YETI_PIN_TFT_BL,
                  YETI_TFT_ROTATION);
    lcd.init();
    lcd.setRotation(YETI_TFT_ROTATION);
    lcd.setBrightness(255);
    static const struct { uint32_t c; const char *n; } cores[] = {
        { TFT_RED, "vermelho" }, { TFT_GREEN, "verde" }, { TFT_BLUE, "azul" }, { TFT_WHITE, "branco" },
    };
    for (auto &k : cores) {
        Serial.printf("[tft] tela %s\n", k.n);
        lcd.fillScreen(k.c);
        delay(1000);
    }
}

void loop() {
    static uint32_t n = 0;
    lcd.fillScreen(TFT_BLACK);
    lcd.drawRect(0, 0, 240, 240, TFT_YELLOW);                 // borda: confere offset/rotação
    lcd.setTextDatum(middle_center);
    lcd.setTextColor(TFT_WHITE);
    lcd.setFont(&fonts::FreeSansBold24pt7b);
    lcd.drawString("YETI", 120, 70);
    lcd.setFont(&fonts::FreeSans12pt7b);
    lcd.setTextColor(TFT_CYAN);
    lcd.drawString("teste do display", 120, 120);
    lcd.setFont(&fonts::FreeSansBold18pt7b);
    lcd.setTextColor(TFT_GREEN);
    lcd.drawNumber(n, 120, 175);
    Serial.printf("[tft] quadro %lu\n", (unsigned long)n++);
    delay(1000);
}
