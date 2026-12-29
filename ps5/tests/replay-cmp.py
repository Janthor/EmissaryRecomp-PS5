#!/usr/bin/env python3
"""Compara duas execuções de replay.sh, coluna por coluna. Sai 1 se diferirem.
uso: replay-cmp.py <a.hashes> <b.hashes>   (as cenas vêm de a.log)
     replay-cmp.py --self-test
"""
import re, sys

COLUNAS = ("relogio", "mem1", "mem2", "jogo")

def ler(caminho):
    return {int(p[0]): p[1:] for p in (l.split() for l in open(caminho)) if len(p) == 5}

def primeiras(a, b):
    """coluna -> (primeiro retrace diferente ou None, quantos diferem)"""
    comuns = sorted(a.keys() & b.keys())
    res = {}
    for i, nome in enumerate(COLUNAS):
        dif = [r for r in comuns if a[r][i] != b[r][i]]
        res[nome] = (dif[0] if dif else None, len(dif))
    return res

def cena(log, retrace, ultimo):
    cenas = re.findall(r"\[padscript\] frame (\d+): scene (\w+)", log)
    saida = re.findall(r"\[padscript\] frame (\d+): \S+:EXIT", log)
    # O relógio do roteiro fica parado sob o cartão de abertura: a diferença para o retrace sai do EXIT.
    atraso = ultimo - int(saida[-1]) if saida else 0
    antes = [n for f, n in cenas if int(f) + atraso <= retrace]
    return antes[-1] if antes else "?"

def main(pa, pb):
    a, b = ler(pa), ler(pb)
    if not a or not b:
        sys.exit("arquivo de hashes vazio")
    log = open(pa.rsplit(".", 1)[0] + ".log", errors="replace").read()
    print(f"retraces: {len(a)} e {len(b)}, comparados {len(a.keys() & b.keys())}")
    res = primeiras(a, b)
    for nome, (r, n) in res.items():
        print(f"{nome}: igual" if r is None else
              f"{nome}: {n} diferentes, primeiro no retrace {r} (cena {cena(log, r, max(a))})")
    return 1 if len(a) != len(b) or any(n for _, n in res.values()) else 0

if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        a = {1: ["1", "a", "b", "c"], 2: ["2", "a", "b", "c"]}
        b = {1: ["1", "a", "b", "c"], 2: ["2", "a", "X", "c"]}
        assert primeiras(a, b)["mem2"] == (2, 1) and primeiras(a, b)["jogo"] == (None, 0)
        assert cena("[padscript] frame 0: scene s\n[padscript] frame 9: x:EXIT", 61, 69) == "s"
        print("ok")
    elif len(sys.argv) == 3:
        sys.exit(main(*sys.argv[1:]))
    else:
        sys.exit(__doc__)
