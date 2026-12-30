#!/usr/bin/env python3
"""Tarefa 6.4: custo de um quadro refeito no rollback, pelo teste de esforço do runtime (BRAWL_ROLLBACK_*).
uso: rollback_cost.py gerar <controles.brpad> [quadros=1200] [semente=1]
     rollback_cost.py resumir <trace.csv>...   (lê também <trace.csv>.snapshots.csv)
     rollback_cost.py --self-test
Uma "atualização" é o que roda por quadro mostrado: carregar, refazer (distância - 1 quadros), mostrar e salvar
cada um. O tempo de um avanço é advance_ns - pace_ns. Só entram as atualizações que carregam um estado (a
distância 0 não carrega: entram todas menos a primeira, que grava a base inteira).
Saem também as atualizações acima do quadro (1001/60 ms) por minuto de jogo e o maior atraso acumulado (cada
atualização soma o total dela menos o quadro, sem descer de zero).
O quadro refeito sai também partido em dois: os escondidos (todos menos o último de cada atualização) e o último.
"""
import csv, math, random, statistics, struct, sys

# gfPadStatus, como o jogo o grava em 0x805BAD00 (medido em 2026-12-29 numa luta): botões em big endian em 0x00 e
# 0x04, direcional em 0x30/0x31, erro em 0x38, enchimento 0xcc em 0x39-0x3b, tipo 0 (GameCube) em 0x3c.
ESQ, DIR, CIMA, BAIXO = (-128, 0), (127, 0), (0, 127), (0, -128)
Z, R, A, B, X = 0x10, 0x20, 0x100, 0x200, 0x400

# (botões, direcionais possíveis, quadros mín., máx., peso). Nada de START: pausaria a luta.
ACOES = (
    (0, ((-60, 0), (60, 0)), 10, 30, 3),        # andar
    (0, (ESQ, DIR), 10, 40, 4),                 # correr
    (X, ((0, 0), ESQ, DIR), 4, 12, 3),          # pular
    (A, ((0, 0),), 3, 6, 3),                    # jab e ataque no ar
    (A, (ESQ, DIR, CIMA, BAIXO), 3, 8, 3),      # ataques com direção
    (B, ((0, 0), ESQ, DIR, CIMA, BAIXO), 3, 8, 3),  # especiais
    (R, ((0, 0),), 8, 20, 1),                   # escudo
    (Z, ((0, 0),), 3, 6, 1),                    # agarrão
    (0, ((0, 0),), 4, 10, 1),                   # parado
)


def registro(botoes=0, direcional=(0, 0), erro=0):
    r = bytearray(64)
    struct.pack_into(">II", r, 0, botoes, botoes)
    struct.pack_into("bb", r, 0x30, *direcional)
    r[0x38:0x3c] = bytes((erro, 0xcc, 0xcc, 0xcc))
    return bytes(r)


def controles(quadros, semente):
    """Conteúdo BRPAD001: só a porta 1 é humana (máscara 1); as outras três ficam sem controle."""
    sorte = random.Random(semente)
    porta1 = []
    while len(porta1) < quadros:
        botoes, direcionais, minimo, maximo, _ = sorte.choices(ACOES, [a[4] for a in ACOES])[0]
        porta1 += [registro(botoes, sorte.choice(direcionais))] * sorte.randint(minimo, maximo)
        porta1 += [registro()] * sorte.randint(1, 6)  # soltar, para o próximo aperto valer
    vazias = registro(erro=0xff) * 3
    return b"BRPAD001" + struct.pack("<II", quadros, 1) + b"".join(p + vazias for p in porta1[:quadros])


def atualizacoes(trace, eventos):
    """trace: linhas (resimulação, quadro, ns); eventos: (evento, quadro, ns) na ordem em que aconteceram."""
    saidas, atual, i = [], [], 0
    for resim, quadro, ns in trace:
        atual.append((resim, quadro, ns))
        if resim:
            continue
        a = {"carregar": [], "salvar": [], "refeito": [n for r, _, n in atual if r], "mostrado": ns}
        if i < len(eventos) and eventos[i][0] == "load":
            a["carregar"].append(eventos[i][2])
            i += 1
        for _, esperado, _ in atual:
            while i < len(eventos) and eventos[i][0] == "save" and eventos[i][1] != esperado:
                i += 1  # a gravação inicial, antes do primeiro avanço
            if i >= len(eventos) or eventos[i][0] != "save":
                raise ValueError(f"sem a gravação do quadro {esperado}: os dois CSV não são da mesma rodada")
            a["salvar"].append(eventos[i][2])
            i += 1
        a["total"] = sum(a["refeito"]) + a["mostrado"] + sum(a["salvar"]) + sum(a["carregar"])
        saidas.append(a)
        atual = []
    return saidas


def ler(caminho):
    with open(caminho, newline="") as f:
        trace = [(int(l["resimulation"]), int(l["session_frame"]), int(l["advance_ns"]) - int(l["pace_ns"]))
                 for l in csv.DictReader(f) if l["session_frame"] != "-1"]
    with open(caminho + ".snapshots.csv", newline="") as f:
        eventos = [(l["event"], int(l["frame"]), int(l["duration_ns"])) for l in csv.DictReader(f)]
    return atualizacoes(trace, eventos)


def resumo(amostras):
    """(mediana, p99 pelo posto mais próximo, máximo) em ms."""
    if not amostras:
        return None
    s = sorted(amostras)
    return (statistics.median(s) / 1e6, s[math.ceil(0.99 * len(s)) - 1] / 1e6, s[-1] / 1e6)


QUADRO = 1001 / 60 * 1e6  # ns


def atraso(totais):
    """(atualizações acima do quadro por minuto de jogo, maior atraso acumulado em ms)."""
    acumulado = maior = 0
    for total in totais:
        acumulado = max(0, acumulado + total - QUADRO)
        maior = max(maior, acumulado)
    minutos = len(totais) * QUADRO / 60e9  # tempo de jogo que as atualizações medidas representam
    return (sum(t > QUADRO for t in totais) / minutos, maior / 1e6)


def medir(todas):
    medidas = [a for a in todas if a["carregar"]] or todas[1:]
    return {
        "atualizacoes": len(medidas),
        "avancos": max(len(a["refeito"]) + 1 for a in medidas),
        "quadro refeito": resumo([n for a in medidas for n in a["refeito"]]),
        "refeito escondido": resumo([n for a in medidas for n in a["refeito"][:-1]]),  # todos menos o último
        "último refeito": resumo([n for a in medidas for n in a["refeito"][-1:]]),
        "quadro mostrado": resumo([a["mostrado"] for a in medidas]),
        "salvar": resumo([n for a in medidas for n in a["salvar"]]),
        "carregar": resumo([n for a in medidas for n in a["carregar"]]),
        "ATUALIZAÇÃO": resumo([a["total"] for a in medidas]),
        "atraso": atraso([a["total"] for a in medidas]),
    }


def resumir(caminhos):
    for caminho in caminhos:
        m = medir(ler(caminho))
        por_minuto, maior = m.pop("atraso")
        print(f"{caminho}: {m.pop('atualizacoes')} atualizações, {m.pop('avancos')} avanços por atualização")
        print(f"  {'ms':17} {'mediana':>8} {'p99':>8} {'máximo':>8}")
        for nome, v in m.items():
            print(f"  {nome:17} " + (" ".join(f"{x:8.2f}" for x in v) if v else f"{'-':>8}"))
        print(f"  acima do quadro por minuto: {por_minuto:.2f}; maior atraso acumulado: {maior:.2f} ms")


def self_test():
    d = controles(300, 7)
    assert d == controles(300, 7) and d != controles(300, 8)
    assert d[:16] == b"BRPAD001" + struct.pack("<II", 300, 1) and len(d) == 16 + 300 * 256
    assert d[16 + 64 + 0x38] == 0xff and d[16 + 0x38] == 0
    porta1 = [d[16 + i * 256:16 + i * 256 + 64] for i in range(300)]
    botoes = 0
    for p in porta1:
        botoes |= struct.unpack_from(">I", p)[0]
    assert botoes & A and botoes & X and any(p[0x30] for p in porta1)
    assert registro(A, ESQ)[:8] == bytes((0, 0, 1, 0, 0, 0, 1, 0)) and registro(A, ESQ)[0x30] == 0x80
    # distância 2: o quadro 0 só mostra; os quadros 1 e 2 carregam, refazem um e mostram outro
    ms = 1_000_000
    trace = [(0, 0, 9 * ms), (0, 1, 8 * ms), (1, 1, 1 * ms), (0, 2, 5 * ms), (1, 2, 2 * ms), (0, 3, 6 * ms)]
    eventos = [("save", -1, 50 * ms), ("save", 0, 50 * ms), ("save", 1, 3 * ms),
               ("load", 0, 4 * ms), ("save", 1, 3 * ms), ("save", 2, 3 * ms),
               ("load", 1, 4 * ms), ("save", 2, 3 * ms), ("save", 3, 3 * ms)]
    a = atualizacoes(trace, eventos)
    assert [x["total"] // ms for x in a] == [59, 11, 16, 18]
    m = medir(a)
    assert m["atualizacoes"] == 2 and m["avancos"] == 2
    assert m["ATUALIZAÇÃO"] == (17.0, 18.0, 18.0) and m["quadro refeito"] == (1.5, 2.0, 2.0)
    assert m["refeito escondido"] is None and m["último refeito"] == (1.5, 2.0, 2.0)  # distância 2
    d4 = medir([{"carregar": [ms], "salvar": [ms], "refeito": [1 * ms, 2 * ms, 7 * ms], "mostrado": ms, "total": ms}])
    assert d4["refeito escondido"] == (1.5, 2.0, 2.0) and d4["último refeito"] == (7.0, 7.0, 7.0)
    assert resumo(list(range(0, 200_000_000, ms)))[1] == 197.0 and resumo([]) is None
    q = QUADRO
    # exatamente um quadro não conta; o atraso soma, desce e não passa de zero para baixo
    por_minuto, maior = atraso([q, q + 2 * ms, q + 3 * ms, q - 4 * ms, q - 9 * ms, q + ms])
    assert math.isclose(por_minuto, 3 / (6 * q / 60e9)) and math.isclose(maior, 5.0)
    assert atraso([ms, ms]) == (0.0, 0.0) and m["atraso"][0] > 0
    try:
        atualizacoes(trace, eventos[:4])
    except ValueError:
        pass
    else:
        raise AssertionError("CSV cortado passou")
    print("ok")


if __name__ == "__main__":
    comando, resto = (sys.argv[1:2] or [""])[0], sys.argv[2:]
    if comando == "--self-test":
        self_test()
    elif comando == "gerar" and 1 <= len(resto) <= 3:
        with open(resto[0], "wb") as f:
            f.write(controles(*(([int(x) for x in resto[1:]] + [1200, 1][len(resto) - 1:]))))
    elif comando == "resumir" and resto:
        resumir(resto)
    else:
        sys.exit(__doc__)
