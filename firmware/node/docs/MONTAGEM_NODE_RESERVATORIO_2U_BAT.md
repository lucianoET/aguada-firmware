# Manual de montagem — Nó reservatório Aguada 2U a pilha

Variante a pilha do [2U](MONTAGEM_NODE_RESERVATORIO_2U.md): mesma pinagem dos sensores, mas
alimentada por **3×AA de lítio** e em deep sleep entre medições.
Firmware: env **`node_reservatorio_2U_bat`** (ESP-NOW canal 11).

## 1. Como funciona

A cada 10 min o C3 acorda, liga os sensores (G5), mede os dois reservatórios com o rádio
desligado e decide:

| Situação | Transmite? |
|---|---|
| Nível mudou ≥ `filter_threshold_cm` (padrão 2 cm) | sim |
| Sensor passou a dar erro | sim (uma vez; depois só no heartbeat) |
| 3 ciclos sem transmitir (30 min) | sim (heartbeat) |
| Nada mudou | não: volta a dormir sem ligar o rádio |

O MAC do gateway, o último valor enviado e o `seq` ficam na memória RTC entre ciclos.
3 ciclos seguidos sem entrega unicast → o nó esquece o gateway e refaz o HELLO.

## 2. Pinagem

| C3 | Sinal | Observação |
|----|-------|------------|
| **3V3** | entrada 3,3 V | saída do LDO externo. **Nada no pino 5V** |
| **GND** | terra | |
| G3 | TRIG (compartilhado) | direto |
| G4 | ECHO1 | divisor **1 kΩ (série) / 1,8 kΩ (ao GND)** |
| G20 | ECHO2 | divisor **1 kΩ / 1,8 kΩ** |
| G5 | liga sensores | HIGH = ligado (driver abaixo) |
| G1 | tensão da pilha | divisor 2 MΩ / 1 MΩ (÷3) + 100 nF ao GND |
| G6 / G7 | I2C SDA / SCL | opcional: HTU21D ou SHT3x (compensação de temperatura) |
| G8 | LED | só pisca no 1º boot |
| G9 | BOOT | segurar + reset para regravar |

O divisor do ECHO muda de 1k/2k (versão 5 V) para 1k/1k8 porque a pilha de lítio nova
chega a ~5,4 V em aberto: 1k/2k daria 3,6 V no GPIO, no limite absoluto do C3.

## 3. Alimentação

```
3×AA lítio (+) ─┬─ LDO 3,3 V (RT9080-33) ── 3V3 do C3     C 470 µF low-ESR + 100 nF no 3V3
                ├─ AO3401 (S) ; (D) ── VCC dos 2 sensores  C 100 µF junto a cada sensor
                │     gate ── 100 kΩ ── (S)                 (pull-up: desligado por padrão)
                │     gate ── dreno do 2N7002
                │                2N7002: source GND, gate ← 1 kΩ ← G5, 100 kΩ gate→GND
                └─ 2 MΩ ──┬── G1 ── 1 MΩ ── GND   (+100 nF G1–GND)
```

- **LDO**: RT9080-33 (Iq ~2 µA, 600 mA). O MCP1700 (250 mA) só serve com 1000 µF no 3V3,
  porque o pico de TX do C3 passa de 300 mA.
- **Placa SuperMini**: retire o LED vermelho de alimentação (sozinho consome 1–3 mA).
- **Pilha**: lítio (L91) é obrigatório com HC-SR04, que precisa de ~4,5 V; a alcalina cai
  abaixo disso com ~30% da carga. Com JSN-SR04T v3/AJ-SR04M (3–5,5 V) a alcalina serve.
- **USB e pilha juntos**: retire as pilhas antes de ligar o USB. O LDO da placa e o
  externo ficariam em paralelo no 3V3.

## 4. Firmware

```
pio run -e node_reservatorio_2U_bat -t erase    # 1ª vez: apaga NVS antigo
pio run -e node_reservatorio_2U_bat -t upload
```

Em deep sleep a USB some. Para regravar: segure **BOOT**, toque **RESET**, solte BOOT.

| Flag | Padrão | Função |
|---|---|---|
| `BAT_SLEEP_S` | 600 | período de medição (s) |
| `BAT_HEARTBEAT_CYCLES` | 3 | ciclos sem mudança até reenviar |
| `SENSOR_PWR_PIN` | 5 | GPIO que liga os sensores |
| `NODE_VBAT_LOW` | 42 | abaixo de 4,2 V marca `FLAG_LOW_BATTERY` |

A DS18B20 não é usada nesta variante (conversão de 750 ms por ciclo).

## 5. Servidor

O nó pode ficar até 30 min calado com o nível parado. Os limites atuais marcariam o nó como
offline antes disso:

- bridge do HA: `--offline-timeout` padrão **300 s**
- aguada-web: `ONLINE_TIMEOUT_S` **600 s**

Use pelo menos **2400 s** (2 heartbeats perdidos = 1 h é mais seguro) para nós a pilha.

## 6. Autonomia estimada (3×AA lítio, ~2900 mAh)

| Parcela | mAh/dia |
|---|---|
| 144 medições (~0,5 s, CPU + 2 sensores) | ~1,0 |
| Transmissões (heartbeat 30 min + mudanças) | ~0,3–0,6 |
| Deep sleep (~20 µA com LED removido) | ~0,5 |
| **Total** | **~1,8–2,1** → **~4 anos** |

Meça o consumo real (PPK2 ou multímetro com shunt) antes de instalar em campo.
