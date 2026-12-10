# Manual de montagem — Nó reservatório Aguada 2U com célula Li-ion

Variante do [2U a pilha](MONTAGEM_NODE_RESERVATORIO_2U_BAT.md) com **1 célula 18650**
(reaproveitada de bateria de notebook) e carregador **TP4056**.
Firmware: env **`node_reservatorio_2U_liion`** (ESP-NOW canal 11, deep sleep de 10 min).

![Ligações](node_reservatorio_2U_liion_ligacoes.svg)

> Diagrama gerado por `wiring_src/node_reservatorio_liion.py ../node_reservatorio_2U_liion_ligacoes.svg`.
> Placa vista por cima (componentes para cima, USB-C no topo). **Confira a serigrafia** da sua SuperMini.

## 1. Material

| Ref | Qtd | Item | Observação |
|-----|----:|------|------------|
| — | 1 | ESP32-C3 SuperMini | retirar o LED vermelho de alimentação |
| S1, S2 | 2 | HC-SR04 (bancada) ou JSN-SR04T/AJ-SR04M (campo) | |
| BT1 | 1 | Célula 18650 reaproveitada | **testada** (seção 4) |
| U1 | 1 | Módulo TP4056 **com proteção** (DW01 + 8205, terminais B+ B− OUT+ OUT−) | o de 4 terminais não protege a célula |
| U2 | 1 | LDO 3,3 V RT9080-33 (ou HT7333 + 1000 µF em C1) | entrada na célula, saída no 3V3 |
| U3 | 1 | Boost MT3608 (ou FP6291) | **ajustar em 5,0 V antes de ligar os sensores** |
| Q1 | 1 | BC548 (NPN, TO-92) | chave no GND do boost e dos sensores (GND_SW) |
| R1, R3 | 2 | 1 kΩ | série dos ECHO |
| R2, R4 | 2 | 1,8 kΩ | ECHO ao **GND_SW** |
| R5 | 1 | 2 MΩ | divisor da célula: VBAT → G0 (÷3 com o R6) |
| R6 | 1 | 1 MΩ | divisor da célula: G0 → GND do sistema |
| R8 | 1 | 680 Ω (1 kΩ serve) | G5 → base de Q1 |
| R9 | 1 | 100 kΩ | base de Q1 ao GND (desligado no deep sleep) |
| C1 | 1 | 470 µF low-ESR | 3V3–GND junto ao C3 |
| C2 | 1 | 100 nF | 3V3–GND junto ao C3 |
| C3 | 1 | 100 nF | G0–GND |
| C4, C5 | 2 | 100 µF | 5V SENS–GND_SW junto a cada sensor |
| C7 | 1 | 1 µF | entrada do U2 |

## 2. Ligações

```
18650 ── B+/B− do TP4056
TP4056 OUT+ ─┬─ RT9080 IN → OUT ── 3V3 do C3        (nada no pino 5V da placa)
             ├─ IN+ do boost ── OUT+ 5 V ── VCC dos 2 sensores
             └─ 2 MΩ ──┬── G0 ── 1 MΩ ── GND   (+100 nF G0–GND)
TP4056 OUT− ── GND do sistema (C3, LDO, emissor de Q1)

GND_SW = IN−/OUT− do boost + GND dos 2 sensores + base de R2/R4 + C4/C5
GND_SW ── coletor do BC548 ;  emissor ── GND ;  base ← 680 Ω ← G5 ;  100 kΩ base→GND
```

| C3 | Sinal |
|----|-------|
| G0 | tensão da célula (R5 2M / R6 1M, ÷3, + C3 100 nF) |
| G1 | TRIG compartilhado (direto) |
| G3 | ECHO1 (R1 1k série / R2 1k8 ao GND_SW) |
| G4 | ECHO2 (R3 1k / R4 1k8 ao GND_SW) |
| G5 | liga boost e sensores (HIGH, via R8 → base de Q1) |
| G6/G7 | HTU21D ou SHT3x (opcional) |
| G2 | **não ligar** (strapping: precisa ficar livre no boot) |

Os sinais dos sensores ficam todos no mesmo lado da placa (G0–G4). A pinagem difere do
2U a 5 V (TRIG G3, ECHO G4/G20, monitor G1): o firmware desta variante já está ajustado.

**Por que um boost:** a célula vai de 4,2 V a ~3,3 V e o HC-SR04 precisa de ~4,5–5 V.
Com o boost os sensores recebem 5 V estáveis a carga inteira.

**Por que a chave fica no GND:** o BC548 é NPN e só chaveia o lado do GND. Ele corta o
GND do boost **e** dos sensores juntos (GND_SW). Se cortasse só o do boost, a célula
continuaria alimentando os sensores pelo indutor e o diodo do MT3608 (~3,5 V).

**Regras do GND_SW:**
- GND dos sensores, base de R2/R4 e C4/C5 vão no GND_SW, **nunca** no GND do sistema.
- O firmware deixa TRIG e ECHO em alta impedância antes de abrir a chave; sem isso o
  sensor desligado acha um terra pelo pino TRIG e continua consumindo.
- Com a chave fechada o GND_SW fica ~0,2 V acima do GND; por isso o divisor do ECHO é
  1k/1k8 (5 V → 3,2 V + 0,2 V = 3,4 V no GPIO, dentro do limite do C3).
- Corrente na chave ~50 mA (boost + 2 sensores), dentro dos 100 mA do BC548.

### Variante sem LDO externo

![Ligações sem LDO](node_reservatorio_2U_liion_semldo_ligacoes.svg)

Sem o U2 (RT9080), a célula vai no **pino 5V** da SuperMini e o LDO da própria placa gera o
3V3. O firmware é o mesmo. Diferenças:

- **Consumo:** o LDO da placa consome ~50 µA parado, contra ~2 µA do RT9080. A autonomia cai
  de ~15–18 para ~11–13 meses por carga.
- **Faixa de tensão:** com a célula em 3,3 V (corte do firmware), o C3 recebe ~3,1 V, ainda
  dentro do mínimo de 3,0 V.
- **USB e célula nunca juntos:** o pino 5V é ligado direto ao VBUS da USB. Com as duas
  conectadas, os 5 V da USB entram na saída do TP4056 e chegam à célula. Tire a célula (ou
  o fio do pino 5V) antes de plugar a USB.
- C1 470 µF + C2 100 nF passam para o pino 3V3 (saída do LDO da placa).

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
