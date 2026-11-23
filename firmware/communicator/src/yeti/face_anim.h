#pragma once
// Trejeitos do ocioso, comuns aos dois rostos (face.cpp no TFT, face_oled.cpp no OLED;
// só um entra em cada build). Piscada às vezes dupla; de vez em quando curioso (um olho
// maior, cabeça "inclinada"); entediado (face_set_bored): pálpebra pesada, olha devagar
// para um lado e para o outro e boceja.
#include <Arduino.h>
#include <math.h>
#include "face.h"

struct Quirks {
    float lid = 0;               // pálpebra extra 0..1
    float eye_l = 1, eye_r = 1;  // escala da altura de cada olho
    float yawn = 0;              // 0..1 abertura do bocejo
    bool  look = false;          // olhar comandado em (gx, gy)
    float gx = 0, gy = 0;
};

static bool s_bored = false;

// Piscar: 140 ms a cada 2,5–6 s; 1 em 4 repete logo em seguida (piscada dupla).
static bool quirk_blink(uint32_t now) {
    static uint32_t next = 0, t0 = 0;
    static bool second = false;
    if (now >= next) {
        t0 = now;
        if (!second && random(4) == 0) { second = true; next = now + 280; }
        else { second = false; next = now + random(2500, 6000); }
    }
    return now - t0 < 140;
}

static Quirks quirks_tick(Mood m, uint32_t now) {
    static uint32_t next_curious = 0, curious_t0 = 0;
    static uint32_t next_look = 0, look_t0 = 0, next_yawn = 0, yawn_t0 = 0;
    static int8_t curious_side = 1, look_dir = 1;
    static bool was_bored = false;
    Quirks q;
    if (m != MOOD_IDLE) {                         // outro humor cancela e adia os trejeitos
        curious_t0 = look_t0 = yawn_t0 = 0;
        next_curious = now + random(8000, 20000);
        was_bored = false;
        return q;
    }

    if (s_bored) {
        if (!was_bored) { next_look = now + 1000; next_yawn = now + 4000; }
        q.lid = 0.3f;
        if (now >= next_look) {
            look_t0 = now;
            look_dir = random(2) ? 1 : -1;
            next_look = now + random(8000, 15000);
        }
        uint32_t lt = now - look_t0;
        if (look_t0 && lt < 3600) {               // um lado, o outro, volta ao meio
            q.look = true;
            q.gx = lt < 1500 ? look_dir : lt < 3000 ? -look_dir : 0;
            q.gy = 0.3f;
        }
        if (now >= next_yawn) { yawn_t0 = now; next_yawn = now + random(25000, 45000); }
        uint32_t yt = now - yawn_t0;
        if (yawn_t0 && yt < 2200) {
            q.yawn = sinf(PI * yt / 2200.0f);
            q.lid = 0.3f + 0.55f * q.yawn;
            q.look = true; q.gx = 0; q.gy = -0.4f * q.yawn;
        }
    } else {
        if (!next_curious) next_curious = now + random(15000, 40000);
        if (now >= next_curious) {
            curious_t0 = now;
            curious_side = random(2) ? 1 : -1;
            next_curious = now + random(15000, 40000);
        }
        uint32_t ct = now - curious_t0;
        if (curious_t0 && ct < 1800) {            // entra e sai em 200 ms
            float k = min(1.0f, ct / 200.0f) * min(1.0f, (1800 - ct) / 200.0f);
            float big = 1 + 0.2f * k, small = 1 - 0.15f * k;
            q.eye_l = curious_side < 0 ? big : small;
            q.eye_r = curious_side < 0 ? small : big;
            q.look = true; q.gx = 0.4f * curious_side * k; q.gy = -0.3f * k;
        }
    }
    was_bored = s_bored;
    return q;
}
