#pragma once
#include <stdint.h>

// Página do Yeti no navegador (porta 80): sensores ao vivo, volume e telas do display.
// GET / = página · GET /api = estado em JSON · POST /api/volume?v=0..100 ·
// POST /api/telas?acao=abrir|proxima|fechar. Atendido na ui_task (mesma do rosto).
void web_begin(uint16_t node_id);
void web_tick(void);
