# Manual de montagem — Yeti Aguada (ESP32-C3)

Variante do Yeti no **ESP32-C3 SuperMini**, env **`yeti_c3`**. Mesmo firmware, mesmas peças
impressas e mesmo uso do [Yeti S3](MONTAGEM_YETI_S3.md) — este documento traz só **o que
muda**. Uso no dia a dia: [MANUAL_USUARIO_YETI.md](MANUAL_USUARIO_YETI.md).

![Ligações](yeti_c3_ligacoes.svg)

> Diagrama gerado por `wiring_src/yeti.py` (argumento `c3`). Placa vista por cima,
> USB-C no topo. **Confira a serigrafia** da sua SuperMini antes de soldar.

## O que muda em relação ao S3

| | S3 | C3 |
|---|---|---|
| Toque da cabeça | TTP223 em G44 | **MPR121** eletrodo **E0** (fita de cobre) |
| Toque dos braços | touch nativo G3 / G13 | **MPR121** eletrodos **E1** (esq.) / **E2** (dir.) |
| Rosto | 25 fps, sprite 16 bit | **15 fps**; sprite 8 bit se faltar RAM (cores um pouco mais chapadas) |
| GPIO | 15 de 15 | 13 de 13 (G9 = botão BOOT, livre) |
| Partição | `default.csv` | `huge_app.csv` (3 MB de app, sem OTA) |

O **MPR121** (módulo I2C, 0x5A) entra no mesmo barramento dos sensores e lê as três fitas
de cobre. Assim o toque não gasta GPIO e o C3, que não tem touch nativo, fecha a conta.

---

## Versão básica — env `yeti_c3_lite`

Só **display + 1 mic + falante + TTP223 na cabeça**. Sem braços, bochechas, bateria nem
MPR121. Display, I2S e I2C nos mesmos pinos do `yeti_c3`; o TTP223 vai no **G1**.

| C3 | Liga em |
|----|---------|
| **5V / GND** | fonte USB · VIN e GND do MAX98357A |
| **3V3** | VCC do display, VDD do mic, VCC do TTP223, RC do RES do display |
| **G4** | BCLK do MAX98357A **e** SCK do mic |
| **G5** | LRC do MAX98357A **e** WS do mic |
| **G3** | DIN do MAX98357A |
| **G10** | SD do mic (**L/R do mic → GND**) |
| **G21 / G20** | display SCL / SDA |
| **G0** | display DC |
| **G8** | display BLK |
| **G1** | TTP223 I/O (jumper A aberto: saída alta no toque) |
| G6 / G7 | livres — I2C para HTU21D, MPU6050 e BH1750 se um dia entrarem (detectados no boot) |
| G2, G9 | livres (pinos de boot: não ligar nada que puxe para baixo) |
| — | RES do display → 10 kΩ ao 3V3 + 100 nF ao GND |

Gestos: os da cabeça (1 toque carinho, 2 toques telas dos sensores, 3 toques volume, segurar = PTT). Sem
sensores, a tela de clima mostra `--`.

```bash
~/.platformio/penv/bin/pio run -e yeti_c3_lite -t upload
```

No serial: `braços: desligados`, `leds --, bateria nan V` (normal: não existem) e
`[i2c] scan:` vazio se não houver sensores.

**Teste só do display:** `yeti_c3_tft_test` mostra vermelho → verde → azul → branco e depois
"YETI" com contador, backlight no máximo, sem WiFi nem áudio.

---

## Versão OLED — env `yeti_c3_oled`

**OLED SSD1306 128×64 I2C (0,96")** no lugar do ST7789 (o display original do Yeti, que
encaixa no `frame.stl`), **1 mic, falante, botão capacitivo TTP223** na cabeça, **BMI160**
(movimento), **AHT10** (temperatura/umidade), **LDR** (luz), **PIR** (presença) e **bateria
LiPo com chave liga/desliga**. Sem braços nem bochechas. Rosto em 1 bit: olhos, pálpebras e
boca; no alarme a tela pisca invertida; o brilho vira contraste.

![Ligações yeti_c3_oled](yeti_c3_oled_ligacoes.svg)

> Diagrama gerado por `wiring_src/yeti.py` (argumento `c3_oled`).

> **Mudou em 2026-11-08:** o DIN do MAX98357A saiu do **G3** para o **G21** (o G3 virou
> ADC da bateria). Quem montou antes precisa mover esse fio.

| C3 | Liga em |
|----|---------|
| **5V** | OUT+ do TP4056 **pela chave** · VIN do MAX98357A · (VCC do HC-SR501, se for ele) |
| **GND** | bateria − / OUT− do TP4056 · GND de todos os módulos · L/R do mic · SA0 do BMI160 |
| **3V3** | OLED · mic · BMI160 (VIN e CS) · AHT10 · TTP223 · AM312 · LDR |
| **G4** | BCLK do MAX98357A **e** SCK do mic |
| **G5** | LRC do MAX98357A **e** WS do mic |
| **G21** | DIN do MAX98357A |
| **G10** | SD do mic |
| **G6** | **SDA** do OLED, BMI160 e AHT10 (em paralelo) |
| **G7** | **SCL** do OLED, BMI160 e AHT10 (em paralelo) |
| **G1** | I/O do TTP223 |
| **G0** | LDR (meio do divisor LDR/10 kΩ) |
| **G3** | VBAT (meio do divisor 100k/100k + 100 nF) |
| **G20** | OUT do PIR |
| G2, G8, G9 | livres (pinos de boot: não ligar nada que puxe para baixo) |

**Por módulo:**

| Módulo | Pinos | Observação |
|--------|-------|------------|
| OLED SSD1306 | VCC 3V3 · GND · SDA G6 · SCL G7 | 0x3C |
| INMP441 | VDD 3V3 · GND · SCK G4 · WS G5 · SD G10 · **L/R GND** | canal L |
| MAX98357A | VIN 5V · GND · BCLK G4 · LRC G5 · **DIN G21** · SD 3V3 ou solto · GAIN solto | falante 4–8 Ω |
| BMI160 (GY-BMI160) | VIN 3V3 · GND · SCL G7 · SDA G6 · **SA0 GND** · **CS 3V3** | 0x68; pino 3V3 do módulo solto |
| AHT10 | VIN 3V3 · GND · SCL G7 · SDA G6 | 0x38; AHT20/21 também servem |
| TTP223 | VCC 3V3 · GND · I/O G1 | jumper A aberto (saída alta no toque) |
| LDR (GL5528) | LDR: 3V3 ↔ G0 · 10 kΩ: G0 ↔ GND | mais luz → mais tensão |
| PIR AM312 | VCC 3V3 · GND · OUT G20 | mini, 3,3 V; preferido |
| PIR HC-SR501 | VCC 5V · GND · OUT G20 | precisa de ≥ 4,5 V: na bateria (3,7 V) falha |
| Bateria | LiPo 1S → TP4056 (com proteção) → chave → 5V | |
| Divisor VBAT | 100 kΩ: saída da chave ↔ G3 · 100 kΩ: G3 ↔ GND · 100 nF: G3 ↔ GND | tensão = 2× a do G3 |

**Cuidados:**
- **CS do BMI160 no 3V3** é obrigatório: solto, o chip pode subir em modo SPI e sumir do I2C.
- **AHT10** longe do ESP e do amplificador, que esquentam. Ele tem fama de atrapalhar outros
  chips no I2C: se o OLED ou o BMI160 falharem só com ele ligado, ele é o suspeito.
- **LDR** atrás de um furo ou janela na peça; sem luz direta do OLED.
- **PIR** com a lente para fora (a frente do Yeti); o HC-SR501 tem trimpots de tempo e
  sensibilidade, o AM312 não.
- **Chave:** o divisor do VBAT fica **depois** da chave, para não drenar a bateria desligado.
- **Para gravar** pelo USB-C da placa, **chave desligada** (não ligar USB e bateria juntos no
  5V). A bateria carrega pelo USB do TP4056, com a chave em qualquer posição.

**Comportamento:**

| Entrada | O que faz |
|---------|-----------|
| TTP223 | 1 toque carinho · 2 toques abrem/fecham as telas dos sensores (clima, luz, presença, movimento, bateria, rede; 1 toque avança; fecham após 5 min sem toque) · 3 toques volume · segurar = fala (PTT); ao soltar o Yeti repete com voz fina (papagaio, até 3 s, `YETI_PARROT`) |
| LDR | escuro por 30 s → dorme; ajusta o contraste do OLED; "luz" na tela de clima (lux aproximado) |
| PIR | movimento acorda por 10 s; chegar depois de 2 min sem ninguém → cara feliz (com som só após 15 min). Serial: `YETI_EVT pir=1` |
| Bateria | abaixo de 3,45 V → "bateria fraca" (de novo a cada 5 min) |
| BMI160 | chacoalhar = tonto; batida acorda; inclinar puxa o olhar |

Flags: `YETI_LDR_R` (resistor do divisor, padrão 10000), `YETI_PIR_GREET_S` (padrão 120).
Sem algum módulo, basta não ligar: LDR/VBAT soltos dão leitura sem sentido → nesse caso
`-DYETI_PIN_LDR=-1` / `-DYETI_PIN_VBAT=-1`.

**OLED bicolor** (faixa amarela nas 16 linhas de cima, padrão): o rosto fica na parte azul
e a faixa amarela só acende com mensagens e na tela de clima. OLED de uma cor só →
`-DYETI_OLED_BICOLOR=0`. Endereço 0x3D → `-DYETI_OLED_ADDR=0x3D`; de cabeça para baixo →
`-DYETI_OLED_FLIP=1`.

```bash
~/.platformio/penv/bin/pio run -e yeti_c3_oled -t upload
```

No serial, esperado:

```
[face] OLED 0x3C ok
[i2c] scan: 0x38 0x3C 0x68
[sens] AHT 0x38 calibrado
[sens] IMU 0x68 BMI160
[sens] HTU21D --, AHT ok, IMU BMI160, BH1750 --, MPR121 --, LDR ok, PIR ok
[body] leds --, bateria 3.95 V
[audio] I2S 16000 Hz bclk=4 ws=5 dout=21 din=10 — mic OK
YETI t=31.7C rh=64% lux=120 a=(0.58 -0.83 0.34) pir=0
```

| Sintoma | Ação |
|---------|------|
| `OLED 0x3C AUSENTE` | SDA/SCL trocados (erro mais comum) ou sem 3V3 no OLED |
| `0x68` falta no scan | CS do BMI160 no 3V3; SA0 no GND (SA0 no 3V3 → 0x69, também aceito) |
| `AHT 0x38 SEM CALIBRAÇÃO` | módulo com defeito ou alimentação ruim; t/rh ficam `nan` |
| Falante mudo | DIN do amp ainda no G3 → mover para o G21 |
| `bateria nan V` com bateria | divisor solto ou antes da chave desligada; medir G3 (≈ metade da bateria) |
| `lux` sempre 0 ou enorme | LDR e resistor invertidos (LDR vai ao 3V3) |
| `pir=1` direto | HC-SR501 nos primeiros ~60 s (aquecendo) ou trimpot de tempo no máximo |
| Toque não responde | TTP223 com jumper A fechado (saída invertida) → abrir, ou `-DYETI_TOUCH_ACTIVE=LOW` |

---

## 1. Material (além da lista do S3)

| Qtd | Item | Observação |
|----:|------|------------|
| 1 | ESP32-C3 SuperMini | no lugar do S3 |
| 1 | **MPR121** (módulo de 12 eletrodos, I2C) | ADDR no GND = 0x5A (padrão dos módulos) |
| 3 | Fita de cobre adesiva ~12 × 15 mm | cabeça (maior, ~20 × 20 mm) e dois braços |
| 1 | Resistor 10 kΩ | pull-up do G2 (pino de boot) |
| — | **Sem** TTP223 | |

---

## 2. Pinagem

| C3 | Sinal | Vai para |
|----|-------|----------|
| **5V** | entrada | OUT+ do TP4056 (pela chave), VIN do MAX98357A, 5V dos LEDs |
| **GND** | terra | todos os módulos |
| **3V3** | saída 3,3 V | display, mics, sensores, MPR121, RC do RES, pull-up do G2 |
| **G4** | I2S BCLK | BCLK do amp **e** SCK dos 2 mics |
| **G5** | I2S WS | LRC do amp **e** WS dos 2 mics |
| **G3** | I2S DOUT | DIN do amp |
| **G10** | I2S DIN | SD dos 2 mics (mesmo fio) |
| **G6 / G7** | I2C SDA / SCL | HTU21D, MPU6050, BH1750, **MPR121** |
| **G21** | SPI SCK | display **SCL** |
| **G20** | SPI MOSI | display **SDA** |
| **G0** | DC | display **DC** |
| **G8** | backlight | display **BLK** |
| **G1** | ADC bateria | meio do divisor 100k/100k (+ 100 nF) |
| **G2** | LEDs | 330 Ω → DIN do 1º WS2812, **10 kΩ ao 3V3** |
| G9 | botão BOOT | livre — não ligar nada |
| — | reset do display | RES → 10 kΩ ao 3V3 + 100 nF ao GND (igual ao S3) |

I2S igual ao `communicator_c3` (G4/G5/G3/G10).

**MPR121:**

| Pino | Ligar em |
|------|----------|
| VCC / GND | 3V3 / GND |
| SDA / SCL | G6 / G7 |
| **E0** | fita do topo da cabeça |
| **E1** | fita do braço **esquerdo** (de quem olha de frente) |
| **E2** | fita do braço **direito** |
| ADDR | GND (0x5A) — na maioria dos módulos já vem assim |
| IRQ | solto (o firmware lê por polling a 50 Hz) |

**Pinos com cuidado:**
- **G2, G8, G9** são strapping e precisam estar **altos no boot**. G2 tem o pull-up de
  10 kΩ; G8 (BLK do display) já tem pull-up no módulo e no LED da placa; G9 fica livre.
- **G8** também é o LED azul da placa: ele acompanha o brilho do backlight. Só visual.
- **G21** é o TX da UART0: o ROM solta o log de boot ali, então o display pode receber lixo
  por ~1 s antes do firmware assumir. Normal.

---

## 3. Montagem

Siga a [montagem do S3](MONTAGEM_YETI_S3.md#3-montagem), trocando:

- **Passo 5 (cabeça):** em vez do TTP223, uma fita de cobre de ~20 × 20 mm por dentro do
  topo da cabeça, com fio até o **E0** do MPR121.
- **Passo 6 (braços):** as fitas dos braços vão ao **E1** (esquerdo) e **E2** (direito), não
  ao ESP.
- **MPR121:** fixe-o no meio do corpo, para os três fios das fitas ficarem curtos (< 10 cm)
  e longe do flex do display e do falante.
- **Passo 7 (bochechas):** dado no **G2** com 330 Ω em série e **10 kΩ do G2 ao 3V3**.
- Demais ligações pela tabela acima.

---

## 4. Gravação

```bash
cd ~/Dev/aguada-firmware/firmware/communicator
~/.platformio/penv/bin/pio run -e yeti_c3 -t upload
~/.platformio/penv/bin/pio device monitor -b 115200
```

| Flag extra | Padrão | Efeito |
|------------|--------|--------|
| `YETI_MPR_TOUCH` | 8 | limiar de toque do MPR121 (menor = mais sensível) |
| `YETI_MPR_RELEASE` | 4 | limiar de soltura (sempre menor que o de toque) |
| `YETI_FPS` | 15 | quadros por segundo do rosto |

As outras flags (`COMM_*`, `YETI_TFT_ROTATION`, `YETI_LED_MAX`…) são as mesmas do S3.

---

## 5. Teste de bancada

Igual ao [checklist do S3](MONTAGEM_YETI_S3.md#5-teste-de-bancada), com estas linhas no serial:

| Linha | Significa |
|-------|-----------|
| `[i2c] scan: 0x23 0x40 0x5A 0x68` | sensores **e o MPR121** responderam |
| `HTU21D ok, IMU ok, BH1750 ok, MPR121 ok` | `MPR121 --` = toque desligado |
| `braços: MPR121 E1/E2 ok` | braços pelo MPR121 |
| `[face] sprite 16 bit, heap livre …` | sobrou RAM para o sprite cheio (8 bit = modo econômico) |

## 6. Diagnóstico (só o que é do C3)

| Sintoma | Causa provável | Ação |
|---------|----------------|------|
| Não entra no programa (fica em modo download) | G9 ou G2 baixo no boot | nada no G9; 10 kΩ do G2 ao 3V3 |
| `MPR121 --` | SDA/SCL, ADDR fora do GND | conferir G6/G7; ADDR → GND |
| Toque não pega | parede grossa, fita pequena | baixar `YETI_MPR_TOUCH` (ex. 5) |
| Toque dispara sozinho | fio da fita longo ou perto do display | encurtar; subir `YETI_MPR_TOUCH` (ex. 12) |
| Rosto travando com voz | CPU única dividida | baixar `YETI_FPS` (ex. 12) |
| `sprite 8 bit` | heap curto depois do WiFi | normal no C3; cores levemente chapadas |
