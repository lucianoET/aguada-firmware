# Gera o diagrama de ligações do nó reservatório 2U com célula Li-ion:
#   python3 node_reservatorio_liion.py ../node_reservatorio_2U_liion_ligacoes.svg
# Mesmo estilo de node_reservatorio.py (1U/2U a 5 V).
import sys

W, H = 1240, 1240
C = dict(vbat="#b5338a", v5="#d6332a", gnd="#1c1f23", v33="#e0661a", trig="#1f6fd1",
         echo="#1a9a52", mon="#9a5b2e", ctl="#7a4fc9", i2c="#0d8c8c", off="#a3ada8",
         ink="#14201b", muted="#5a6b64", board="#1d3b5c", panel="#f3f6f4", warn="#b42318")
o = []


def t(x, y, s, size=13, fill=C["ink"], anchor="start", weight=400, mono=False):
    fam = "DejaVu Sans Mono,Consolas,monospace" if mono else "Arial,Helvetica,sans-serif"
    o.append(f'<text x="{x}" y="{y}" font-family="{fam}" font-size="{size}" '
             f'font-weight="{weight}" fill="{fill}" text-anchor="{anchor}">{s}</text>')


def line(pts, col, w=3):
    d = "M" + " L".join(f"{x},{y}" for x, y in pts)
    o.append(f'<path d="{d}" fill="none" stroke="{col}" stroke-width="{w}" '
             'stroke-linecap="round" stroke-linejoin="round"/>')


def dot(x, y, col=C["ink"]):
    o.append(f'<circle cx="{x}" cy="{y}" r="4.5" fill="{col}"/>')


def rect(x, y, w, h, fill, stroke="none", rx=6, sw=1.5):
    o.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{rx}" fill="{fill}" '
             f'stroke="{stroke}" stroke-width="{sw}"/>')


def res_v(x, y1, y2, label, col, side=1):        # resistor vertical
    m = (y1 + y2) / 2
    line([(x, y1), (x, m - 16)], col); line([(x, m + 16), (x, y2)], col)
    rect(x - 7, m - 16, 14, 32, "#fff", C["ink"], rx=2)
    t(x + 13 * side, m + 5, label, 12, weight=700, anchor="start" if side > 0 else "end")


def res_h(x1, x2, y, label, col):                # resistor horizontal
    m = (x1 + x2) / 2
    line([(x1, y), (m - 16, y)], col); line([(m + 16, y), (x2, y)], col)
    rect(m - 16, y - 7, 32, 14, "#fff", C["ink"], rx=2)
    t(m, y - 12, label, 12, weight=700, anchor="middle")


def cap_v(x, y1, y2, label, col, polar=False, left=False):   # capacitor vertical até o GND
    m = (y1 + y2) / 2
    line([(x, y1), (x, m - 4)], col, 2)
    line([(x - 11, m - 4), (x + 11, m - 4)], C["ink"], 2.5)
    line([(x - 11, m + 4), (x + 11, m + 4)], C["ink"], 2.5)
    line([(x, m + 4), (x, y2)], C["gnd"], 2)
    if polar:
        t(x + 14 if left else x - 16, m - 6, "+", 11, C["ink"], weight=700)
    t(x - 15 if left else x + 15, m + 4, label, 11, C["muted"], "end" if left else "start")


def gnd(x, y):
    line([(x - 12, y), (x + 12, y)], C["gnd"], 2.5)
    line([(x - 7, y + 5), (x + 7, y + 5)], C["gnd"], 2.5)
    line([(x - 3, y + 10), (x + 3, y + 10)], C["gnd"], 2.5)


def tag(x, y, w, col, title, sub):
    rect(x, y - 20, w, 40, "#fff", col, rx=6, sw=2)
    t(x + 10, y - 3, title, 13, weight=700)
    t(x + 10, y + 13, sub, 11, C["muted"])


def box(x, y, w, h, title, sub=None, fill="#2a2f33"):
    rect(x, y, w, h, fill, rx=6)
    t(x + w / 2, y + h / 2 + (-2 if sub else 5), title, 13, "#fff", "middle", 700)
    if sub:
        t(x + w / 2, y + h / 2 + 14, sub, 10, "#d7dde0", "middle")


def pin(x, y, label, anchor="start", dx=6, dy=-6):
    o.append(f'<circle cx="{x}" cy="{y}" r="3.5" fill="#fff" stroke="{C["ink"]}" stroke-width="1.5"/>')
    t(x + (dx if anchor == "start" else -dx), y + dy, label, 10, C["ink"], anchor, 700, True)


def panel(x, y, w, h, title):
    rect(x, y, w, h, C["panel"], "#d5ddd8", rx=10)
    t(x + 14, y + 24, title, 14, weight=700)


o.append(f'<rect width="{W}" height="{H}" fill="#fbfcfb"/>')
t(24, 34, "Nó reservatório 2U Aguada — célula Li-ion (env node_reservatorio_2U_liion)", 21, weight=700)
t(24, 56, "ESP32-C3 SuperMini visto por cima (componentes para cima, USB-C no topo). "
          "Confira a serigrafia da sua placa.", 12, C["muted"])

# ── 1. placa e pinagem ────────────────────────────────────────────────────────
bx, by, bw, bh = 535, 100, 170, 404
rect(bx + 55, by - 22, 60, 30, "#9aa3a8", rx=5)
t(bx + 85, by - 2, "USB-C", 11, "#fff", "middle", 700)
rect(bx, by, bw, bh, C["board"], rx=10)
t(bx + bw / 2, by + 214, "ESP32-C3", 15, "#fff", "middle", 700)
t(bx + bw / 2, by + 234, "SuperMini", 13, "#cfe0ee", "middle")
t(bx + bw / 2, by + 262, "LED vermelho", 11, "#ffb4a8", "middle", 700)
t(bx + bw / 2, by + 277, "REMOVIDO", 11, "#ffb4a8", "middle", 700)
rect(bx + 50, by + 336, 70, 46, "#2c557f", rx=4)
t(bx + 85, by + 364, "antena", 11, "#cfe0ee", "middle")
left = ["5V", "GND", "3V3", "G4", "G3", "G2", "G1", "G0"]
right = ["G5", "G6", "G7", "G8", "G9", "G10", "G20", "G21"]
ys = [by + 40 + i * 46 for i in range(8)]
for name, y in zip(left, ys):
    o.append(f'<circle cx="{bx}" cy="{y}" r="7" fill="#e8c46a" stroke="#8a6d1f" stroke-width="1.5"/>')
    t(bx + 14, y + 5, name, 13, "#fff", weight=700, mono=True)
for name, y in zip(right, ys):
    o.append(f'<circle cx="{bx+bw}" cy="{y}" r="7" fill="#e8c46a" stroke="#8a6d1f" stroke-width="1.5"/>')
    t(bx + bw - 14, y + 5, name, 13, "#fff", "end", 700, True)

tags_l = {
    "GND": ("gnd", "GND ← OUT− do TP4056 (GND comum)", "U2, U3, Q2, sensores, R2 R4 R6 R9, C1–C5"),
    "3V3": ("v33", "3V3 ← saída do LDO U2 (RT9080-33)", "entrada de alimentação · C1 470µF + C2 100nF"),
    "G4":  ("echo", "ECHO1 ← nó do divisor R1/R2", "NUNCA ligar o ECHO de 5 V direto"),
    "G3":  ("trig", "TRIG → TRIG dos 2 sensores", "um fio para os dois (disparam juntos)"),
    "G1":  ("mon", "VBAT ← nó do divisor R5/R6 (÷2)", "leitura da célula · C3 100nF ao GND"),
}
for name, y in zip(left, ys):
    if name in tags_l:
        key, a, b = tags_l[name]
        line([(bx - 7, y), (440, y)], C[key])
        tag(24, y, 416, C[key], a, b)
    elif name == "5V":
        rect(24, y - 20, 416, 40, "#fff3f1", C["warn"], rx=6, sw=2)
        t(34, y - 3, "5V — NÃO LIGAR NADA", 13, C["warn"], weight=700)
        t(34, y + 13, "o LDO da placa e o LED gastariam mais que o nó em deep sleep", 11, C["warn"])
    else:
        t(bx - 14, y + 5, "livre (strapping)" if name == "G2" else "livre", 11, C["off"], "end")

tags_r = {
    "G5":  ("ctl", "G5 → liga sensores (R8 1k → gate Q2)", "HIGH só durante a medição (~0,5 s)"),
    "G6":  ("i2c", "G6 ↔ SDA HTU21D/SHT3x (opcional)", "compensação de temperatura do som"),
    "G7":  ("i2c", "G7 → SCL HTU21D/SHT3x (opcional)", "sensor no 3V3; pull-ups no módulo"),
    "G20": ("echo", "ECHO2 ← nó do divisor R3/R4", "2º sensor · NUNCA o ECHO de 5 V direto"),
}
notes_r = {"G8": "LED azul — só pisca no 1º boot", "G9": "BOOT — segurar + reset para gravar",
           "G10": "livre (DS18B20 não usada a pilha)", "G21": "livre"}
for name, y in zip(right, ys):
    if name in tags_r:
        key, a, b = tags_r[name]
        line([(bx + bw + 7, y), (800, y)], C[key])
        tag(800, y, 416, C[key], a, b)
    else:
        t(bx + bw + 14, y + 5, notes_r[name], 11, C["off"])

# ── 2. alimentação ────────────────────────────────────────────────────────────
py = 540
panel(24, py, 1192, 360, "Alimentação — célula → TP4056 → LDO (C3) e boost 5 V chaveado (sensores)")
yr = py + 80            # trilho VBAT
yg = py + 320           # trilho GND
# célula
rect(50, yr + 20, 90, 150, "#3a4a42", rx=8)
rect(80, yr + 12, 30, 10, "#3a4a42", rx=2)
t(95, yr + 70, "18650", 14, "#fff", "middle", 700)
t(95, yr + 88, "Li-ion", 11, "#d7dde0", "middle")
t(95, yr + 104, "sucata", 11, "#d7dde0", "middle")
t(95, yr + 120, "testada", 11, "#d7dde0", "middle")
t(95, yr + 160, "BT1", 11, "#fff", "middle", 700)
# TP4056
ux, uy, uw, uh = 200, yr + 20, 170, 150
box(ux, uy, uw, uh, "U1  TP4056", "com proteção DW01 + 8205", "#24425f")
rect(ux + 45, uy - 26, 80, 26, "#9aa3a8", rx=4)
t(ux + 85, uy - 8, "USB recarga", 10, "#fff", "middle", 700)
pin(ux, uy + 30, "B+", "start", 8, 4); pin(ux, uy + 120, "B−", "start", 8, 4)
pin(ux + uw, uy + 30, "OUT+", "end", 8, 4); pin(ux + uw, uy + 120, "OUT−", "end", 8, 4)
line([(95, yr + 12), (95, yr), (160, yr), (160, uy + 30), (ux, uy + 30)], C["vbat"])
t(120, yr - 8, "+", 13, C["vbat"], weight=700)
line([(95, yr + 170), (95, yr + 190), (160, yr + 190), (160, uy + 120), (ux, uy + 120)], C["gnd"])
t(170, yr + 205, "−", 13, C["gnd"], weight=700)
# trilhos
line([(ux + uw, uy + 30), (400, uy + 30), (400, yr), (1190, yr)], C["vbat"])
t(410, yr - 10, "VBAT  3,3–4,2 V", 12, C["vbat"], weight=700)
line([(ux + uw, uy + 120), (400, uy + 120), (400, yg), (1190, yg)], C["gnd"])
t(410, yg - 8, "GND", 12, C["gnd"], weight=700)
# LDO
lx = 520
dot(lx, yr, C["vbat"])
line([(lx, yr), (lx, yr + 70)], C["vbat"])
box(lx - 35, yr + 70, 110, 60, "U2  RT9080-33", "LDO, Iq ~2 µA")
pin(lx, yr + 70, "IN", "start", 6, -4)
line([(lx + 15, yr + 130), (lx + 15, yg)], C["gnd"]); dot(lx + 15, yg, C["gnd"])
line([(lx + 75, yr + 100), (680, yr + 100)], C["v33"])
t(600, yr + 92, "OUT 3,3 V", 11, C["v33"], weight=700)
dot(620, yr + 100, C["v33"]); cap_v(620, yr + 100, yg, "C1 470µF", C["v33"], True, left=True)
t(688, yr + 105, "→ 3V3 do C3", 12, C["v33"], weight=700)
dot(420, yr, C["vbat"]); cap_v(420, yr, yg, "C7 1µF", C["vbat"])
# chave dos sensores: Q1 (P) + Q2 (N)
qx = 860
dot(qx, yr, C["vbat"])
line([(qx, yr), (qx, yr + 40)], C["vbat"])
box(qx - 30, yr + 40, 60, 60, "Q1", "AO3401 P")
pin(qx, yr + 40, "S", "start", 6, -4)
pin(qx - 30, yr + 70, "G", "end", 6, -6)
pin(qx, yr + 100, "D", "start", 6, 14)
gx = 790
dot(gx, yr, C["vbat"])
res_v(gx, yr, yr + 70, "R7 100k", C["vbat"], -1)
dot(gx, yr + 70, C["ctl"]); line([(gx, yr + 70), (qx - 30, yr + 70)], C["ctl"])
line([(gx, yr + 70), (gx, yr + 150)], C["ctl"])
box(gx - 30, yr + 150, 60, 60, "Q2", "2N7002 N")
pin(gx, yr + 150, "D", "start", 6, -4)
pin(gx - 30, yr + 180, "G", "end", 6, -6)
pin(gx, yr + 210, "S", "start", 6, 14)
line([(gx, yr + 210), (gx, yg)], C["gnd"]); dot(gx, yg, C["gnd"])
res_h(670, gx - 30, yr + 180, "R8 1k", C["ctl"])
t(662, yr + 185, "G5", 13, weight=700, mono=True, anchor="end")
dot(730, yr + 180, C["ctl"]); res_v(730, yr + 180, yg, "R9 100k", C["ctl"], -1)
dot(730, yg, C["gnd"])
# boost
line([(qx, yr + 100), (qx, yr + 130), (940, yr + 130)], C["vbat"])
t(932, yr + 148, "VBAT chaveada", 10, C["vbat"], "end", 700)
box(940, yr + 100, 120, 80, "U3  MT3608", "boost → 5,0 V", "#5b2a2a")
pin(940, yr + 130, "IN+", "start", 6, -6)
pin(1060, yr + 130, "OUT+", "end", 6, -6)
line([(955, yr + 180), (955, yg)], C["gnd"]); dot(955, yg, C["gnd"])
line([(1060, yr + 130), (1190, yr + 130)], C["v5"])
t(1068, yr + 118, "5V SENS → VCC S1 e S2", 11, C["v5"], weight=700)
dot(1105, yr + 130, C["v5"]); cap_v(1105, yr + 130, yg, "C4", C["v5"], True)
dot(1160, yr + 130, C["v5"]); cap_v(1160, yr + 130, yg, "C5", C["v5"], True)
t(1132, yg - 18, "100µF cada", 10, C["muted"], "middle")
t(965, yr + 205, "trimpot em 5,0 V", 11, C["warn"], weight=700)
t(965, yr + 220, "antes dos sensores", 11, C["warn"], weight=700)
t(qx + 40, yr + 62, "G5 alto → Q2 conduz →", 10, C["muted"])
t(qx + 40, yr + 76, "gate de Q1 vai a GND → liga", 10, C["muted"])

# ── 3. detalhes ───────────────────────────────────────────────────────────────
top = 920
ph = 300
# ECHO
panel(24, top, 290, ph, "Divisor do ECHO (×2)")
x = 100
t(x, top + 52, "ECHO do sensor (5 V)", 12, C["echo"], "middle", 700)
line([(x, top + 60), (x, top + 75)], C["echo"])
res_v(x, top + 75, top + 145, "R1 1k", C["echo"])
dot(x, top + 145, C["echo"]); line([(x, top + 145), (240, top + 145)], C["echo"])
t(248, top + 150, "G4", 13, weight=700, mono=True)
res_v(x, top + 145, top + 215, "R2 2k", C["gnd"])
gnd(x, top + 215)
t(160, top + 182, "5 V × 2/3 = 3,3 V", 11, C["muted"])
t(160, top + 197, "2k = 2× 1k em série", 11, C["muted"])
t(40, top + 255, "2º sensor: R3 1k + R4 2k → G20", 12, C["echo"], weight=700)
t(40, top + 275, "5 V regulado pelo boost: 1k/2k serve", 11, C["muted"])
# VBAT
panel(330, top, 290, ph, "Leitura da célula (G1)")
x = 410
t(x, top + 52, "VBAT", 12, C["vbat"], "middle", 700)
line([(x, top + 60), (x, top + 75)], C["vbat"])
res_v(x, top + 75, top + 145, "R5 1M", C["vbat"])
dot(x, top + 145, C["mon"]); line([(x, top + 145), (560, top + 145)], C["mon"])
t(568, top + 150, "G1", 13, weight=700, mono=True)
res_v(x, top + 145, top + 215, "R6 1M", C["gnd"])
gnd(x, top + 215)
dot(510, top + 145, C["mon"]); cap_v(510, top + 145, top + 215, "C3 100nF", C["mon"])
gnd(510, top + 215)
t(346, top + 255, "4,2 V ÷ 2 = 2,1 V no ADC · ~2 µA", 11, C["muted"])
t(346, top + 272, "alerta 3,5 V · corte 3,3 V (firmware)", 11, C["mon"], weight=700)
# sensor
panel(636, top, 280, ph, "Cada sensor (S1 e S2)")
sx, sy = 660, top + 50
rect(sx, sy, 110, 150, "#1d4f8a", rx=6)
for i, c in enumerate([(sx + 30, sy + 22), (sx + 80, sy + 22)]):
    o.append(f'<circle cx="{c[0]}" cy="{c[1] + 10}" r="16" fill="#c9d3da" stroke="#7d8a93" stroke-width="2"/>')
t(sx + 55, sy + 75, "HC-SR04", 12, "#fff", "middle", 700)
t(sx + 55, sy + 90, "JSN / AJ-SR04M", 10, "#cfe0ee", "middle")
rows = [("VCC", "← 5V SENS (U3)", C["v5"]), ("TRIG", "← G3 (comum)", C["trig"]),
        ("ECHO", "→ R1/R2 → G4", C["echo"]), ("GND", "← GND", C["gnd"])]
for i, (p, d, col) in enumerate(rows):
    o.append(f'<circle cx="{sx + 20 + i * 24}" cy="{sy + 142}" r="3" fill="#e8c46a"/>')
for i, (p, d, col) in enumerate(rows):
    yy = sy + 30 + i * 26
    t(sx + 125, yy, p, 12, col, weight=700, mono=True)
    t(sx + 125, yy + 13, d, 11, C["muted"])
t(652, top + 235, "S2: ECHO → R3/R4 → G20", 11, C["echo"], weight=700)
t(652, top + 252, "C4/C5 100µF junto a cada sensor", 11, C["muted"])
t(652, top + 269, "TRIG direto (3,3 V dispara o sensor)", 11, C["muted"])
# avisos
panel(932, top, 284, ph, "Atenção")
av = [("Célula: TP4056 de 6 terminais", True), ("(B+ B− OUT+ OUT−). O de 4", False),
      ("terminais não protege a célula.", False),
      ("Gravar pela USB: tirar a célula", True), ("(U2 e o LDO da placa ficariam", False),
      ("em paralelo no 3V3).", False),
      ("Deep sleep: segurar BOOT (G9)", True), ("e dar reset para gravar.", False),
      ("Q1 sem Q2 não desliga: com", True), ("4,2 V o gate em 3,3 V deixa", False),
      ("o AO3401 conduzindo.", False),
      ("Recarga: USB do TP4056, o nó", True), ("volta sozinho acima de 3,5 V.", False)]
for i, (s, b) in enumerate(av):
    t(948, top + 52 + i * 17, s, 11, C["warn"] if b else C["ink"], weight=700 if b else 400)

o.insert(0, f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}">'
            '<title>Nó reservatório 2U Li-ion — ligações</title>')
o.append("</svg>")
open(sys.argv[1], "w").write("\n".join(o))
