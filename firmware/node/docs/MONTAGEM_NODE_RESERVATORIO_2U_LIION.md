# Manual de montagem — Nó reservatório Aguada 2U com célula Li-ion

Variante do [2U a pilha](MONTAGEM_NODE_RESERVATORIO_2U_BAT.md) com **1 célula 18650**
(reaproveitada de bateria de notebook) e carregador **TP4056**.
Firmware: env **`node_reservatorio_2U_liion`** (ESP-NOW canal 11, deep sleep de 10 min).

## 1. Material

| Qtd | Item | Observação |
|----:|------|------------|
| 1 | ESP32-C3 SuperMini | retirar o LED vermelho de alimentação |
| 2 | HC-SR04 (bancada) ou JSN-SR04T/AJ-SR04M (campo) | |
| 1 | Célula 18650 reaproveitada | **testada** (seção 4) |
| 1 | Módulo TP4056 **com proteção** (DW01 + 8205, 6 terminais: B+ B− OUT+ OUT− IN+ IN−) | o de 4 terminais não protege a célula |
| 1 | LDO 3,3 V RT9080-33 (ou HT7333 + 1000 µF) | entrada na célula, saída no 3V3 |
| 1 | Boost 5 V pequeno (MT3608 ajustado em 5,0 V, ou FP6291) | alimenta só os sensores |
| 1 | AO3401 (P-MOSFET) + 2N7002 (N-MOSFET) | liga a entrada do boost pelo G5 |
| 2 | 100 kΩ | pull-up do gate do AO3401, pull-down do gate do 2N7002 |
| 1 | 1 kΩ | G5 → gate do 2N7002 |
| 2+2 | 1 kΩ + 2 kΩ | divisores dos ECHO (5 V regulado → ~3,3 V) |
| 2 | 1 MΩ | divisor da célula (÷2) |
| 1 | 100 nF | G1–GND |
| 1 | 470 µF low-ESR + 100 nF | no 3V3, junto ao C3 |
| 2 | 100 µF | VCC–GND junto a cada sensor |

## 2. Ligações

```
18650 ── B+/B− do TP4056
TP4056 OUT+ ─┬─ RT9080 IN → OUT ── 3V3 do C3        (nada no pino 5V da placa)
             ├─ AO3401 S ; D ── IN do boost 5 V ── OUT 5 V ── VCC dos 2 sensores
             │     gate: 100 kΩ ao S (desligado por padrão) e ao dreno do 2N7002
             │     2N7002: S no GND, gate ← 1 kΩ ← G5, 100 kΩ gate→GND
             └─ 1 MΩ ──┬── G1 ── 1 MΩ ── GND   (+100 nF G1–GND)
TP4056 OUT− ── GND comum (C3, boost, sensores)
```

| C3 | Sinal |
|----|-------|
| G3 | TRIG compartilhado (direto) |
| G4 | ECHO1 (1k série / 2k ao GND) |
| G20 | ECHO2 (1k / 2k) |
| G5 | liga o boost dos sensores (HIGH) |
| G1 | tensão da célula (÷2) |
| G6/G7 | HTU21D ou SHT3x (opcional) |

**Por que um boost:** a célula vai de 4,2 V a ~3,3 V e o HC-SR04 precisa de ~4,5–5 V.
Com o boost os sensores recebem 5 V estáveis a carga inteira. O boost fica com a entrada
cortada pelo AO3401 fora da medição, porque sozinho ele consome 0,1–1 mA parado.

**Por que o 2N7002:** com a célula a 4,2 V, o G5 em 3,3 V não desliga o AO3401 por
completo. O 2N7002 leva o gate até a tensão da célula.

## 3. Firmware

```
pio run -e node_reservatorio_2U_liion -t erase     # 1ª vez
pio run -e node_reservatorio_2U_liion -t upload
```

| Tensão da célula (em repouso) | Comportamento |
|---|---|
| > 3,5 V | normal: mede a cada 10 min, envia por mudança ou a cada 30 min |
| 3,3–3,5 V | normal, com `FLAG_LOW_BATTERY` (alerta no HA/web) |
| < 3,3 V | envia um último pacote e entra em espera: só confere a célula a cada 6 h |
| volta > 3,5 V (recarregou) | retoma sozinho |

O DW01 do TP4056 corta em ~2,4 V; o corte de 3,3 V do firmware protege a célula bem antes.

## 4. Teste da célula de sucata (antes de montar)

1. Descarte célula com tensão abaixo de 2,0 V, inchada, com vazamento ou amassada.
2. Carregue até 4,2 V no TP4056.
3. Deixe descansar **7 dias**. Se cair mais de ~0,05 V, a autodescarga é alta: descarte.
4. Meça a capacidade (testador ou descarga a ~0,5 A até 3,0 V). Use só acima de ~1500 mAh.

## 5. Recarga

O TP4056 recarrega pela USB do próprio módulo, sem tirar a célula. O nó continua rodando
durante a recarga. Ele não reinicia: quando a célula passa de 3,5 V, volta sozinho no
próximo despertar (até 6 h).

## 6. Autonomia estimada

| Parcela | mAh/dia |
|---|---|
| 144 medições (~0,5 s, CPU + boost + 2 sensores) | ~1,2 |
| Transmissões | ~0,3–0,6 |
| Deep sleep do C3 + LDO + DW01 | ~0,6 |
| Autodescarga de célula usada (~2–3%/mês) | ~1,0–1,5 |
| **Total** | **~3–4** |

Com ~1800 mAh úteis entre 4,2 V e 3,3 V: **~15–18 meses por carga**.
Meça o consumo real antes de instalar.

## 7. Servidor

Igual ao 2U a pilha: o nó fica até 30 min calado com o nível parado. Ajuste os limites de
offline do bridge do HA (padrão 300 s) e do aguada-web (600 s) para esses nós.
