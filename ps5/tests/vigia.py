#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Vigia somente-leitura do console durante uma rodada: vigia.py <console> <pasta> [titulo]."""
import json, os, sys, time, urllib.request

console, out = sys.argv[1], sys.argv[2]
logs = "/data/homebrew/%s/userdata/logs" % (sys.argv[3] if len(sys.argv) > 3 else "PPSA99412")
os.makedirs(out, exist_ok=True)
files = {n: open(os.path.join(out, n), "a", buffering=1) for n in ("vigia.log", "syslog.log", "alertas.log")}

def put(name, msg):
    files[name].write(time.strftime("%H:%M:%S ") + msg + "\n")

def get(path):
    t = time.monotonic()
    try:
        with urllib.request.urlopen("http://127.0.0.1:19113/api/ps5/" + path, timeout=8) as r:
            body = json.load(r)
    except Exception as e:
        body = {"_erro": "%s %s" % (e, getattr(e, "read", lambda: b"")()[:200])}
    return body, time.monotonic() - t

prev, last_log, changed, game = [], None, time.monotonic(), False
state = {}

def alert(key, bad, msg):
    if bool(state.get(key)) != bool(bad):
        put("alertas.log", ("INICIO " if bad else "FIM ") + msg)
    state[key] = bad

while True:
    start = time.monotonic()
    st, dt = get("status?addr=" + console)
    alert("helper", "_erro" in st or dt > 1.0, "helper %.3fs %s" % (dt, st.get("_erro", "ok")))
    ld, dtl = get("list-dir?addr=%s&path=%s" % (console, logs))
    entry = next((e for e in ld.get("entries", []) if e["name"] == "emissary.log"), None)
    alert("list", "_erro" in ld or dtl > 1.0, "list-dir %.3fs %s" % (dtl, ld.get("_erro", "ok")))
    pl, dtp = get("proc/list?addr=" + console)
    if "procs" in pl:
        now_game = any(p["name"].startswith(("eboot", "PPSA99")) for p in pl["procs"])
        alert("jogo", now_game, "processo do jogo: %s" % [p for p in pl["procs"] if p["name"].startswith(("eboot", "PPSA99"))])
        game = now_game
    sl, dts = get("syslog/tail?addr=" + console)
    new = []
    if "text" in sl:
        cur = sl["text"].split("\n")
        # o buffer do kernel roda: acha o fim do anterior dentro do atual
        cut = 0
        if prev:
            tail = prev[-4:-1]
            for i in range(len(cur) - len(tail), -1, -1):
                if cur[i:i + len(tail)] == tail:
                    cut = i + len(tail)
                    break
            else:
                put("syslog.log", "--- lacuna: buffer inteiro novo ---")
        new = [l for l in cur[cut:] if l]
        prev = cur
        for line in new:
            put("syslog.log", line)
            low = line.lower()
            if any(k in low for k in ("fsync slow", "frozen for", "scevoiceandagent", "fatal trap", "panic:", "app crash", "onapplaunchend is running", "ugen1")):
                put("alertas.log", "syslog " + line[:300])
    sig = entry and (entry["size"], entry["mtime"])
    if sig != last_log:
        last_log, changed = sig, time.monotonic()
    idle = time.monotonic() - changed
    alert("parado", game and idle > 30, "emissary.log sem gravar ha %.0fs com o jogo aberto" % idle)
    put("vigia.log", "helper=%.3f%s list=%.3f proc=%.3f syslog=%.3f+%d jogo=%d log=%s mtime=%s" % (
        dt, " ERRO" if "_erro" in st else "", dtl, dtp, dts, len(new), game,
        sig and sig[0], sig and time.strftime("%H:%M:%S", time.localtime(sig[1]))))
    time.sleep(max(0, 10 - (time.monotonic() - start)))
