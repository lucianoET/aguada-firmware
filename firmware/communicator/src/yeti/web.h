#pragma once
#include <stdint.h>

// Página do Yeti no navegador (porta 80, http://<ip>): sensores ao vivo, volume,
// telas do display e gravação de firmware. GET / = página · GET /api = estado em JSON ·
// POST /api/volume?v=0..100 · POST /api/telas?acao=abrir|proxima|fechar ·
// POST /update (multipart, campo "firmware" = .bin) grava e reinicia.
// Atendido na ui_task (mesma do rosto): durante a gravação o rosto congela.
// Sem mDNS (yeti.local): junto com o multicast do voice_net derruba o Wi-Fi em ~1 min.
void web_begin(uint16_t node_id);
void web_tick(void);
// Em yeti_main.cpp: o OTA precisa de heap; solta o buffer do papagaio (80 KB) enquanto grava.
void yeti_ram_release(void);
void yeti_ram_restore(void);                // gravação falhou: papagaio volta
const char *web_host(void);                 // COMM_NAME em minúsculas: nome DHCP no roteador
