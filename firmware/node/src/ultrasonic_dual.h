/*
 * Leitura simultânea de 2 ultrassônicos com TRIG compartilhado.
 *
 * Um único disparo e os dois ECHO medidos ao mesmo tempo. Evita o problema da
 * leitura sequencial: enquanto um sensor é amostrado o outro também dispara e,
 * se ficar sem eco, o clone do HC-SR04 prende o ECHO em HIGH e falha na vez dele.
 */
#pragma once
#include <stdint.h>

struct DualEcho {
    bool     valid[2];     // mediana obtida (>= US_DUAL_MIN_VALID amostras boas)
    uint32_t echo_us[2];   // mediana do eco (ida e volta), base da compensação
    uint8_t  nvalid[2];    // amostras válidas de cada sensor
    bool     stuck[2];     // ECHO preso em HIGH antes de algum disparo
};

#ifndef US_DUAL_MIN_VALID
#define US_DUAL_MIN_VALID 2
#endif

// echo[i] < 0 = sensor ausente. max_cm limita o tempo de espera do eco.
DualEcho us_dual_echo(uint8_t trig, int8_t echo0, int8_t echo1, uint8_t samples, uint16_t max_cm);

// Conversão igual à do NewPing (US_ROUNDTRIP_CM = 57) para o caso sem compensação.
static inline uint16_t us_echo_to_cm(uint32_t echo_us) { return (uint16_t)((echo_us + 28) / 57); }
