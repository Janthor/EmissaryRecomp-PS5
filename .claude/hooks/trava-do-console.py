#!/usr/bin/env python3
"""PreToolUse hook for the ps5upload MCP: enforces docs/ps5/toolchain.md section 6 for every agent and the main chat.
Reads pass, writes pass only inside the port's two title folders (but not below PPSA99412/userdata or
userdata.pessoa*, the person's save), anything else waits for the person.
It sees MCP calls only, not Bash. `trava-do-console.py --test` checks the rules."""
import json, os, posixpath, sys, tempfile

PREFIX = "mcp__ps5upload__"
TITLES = ("PPSA99412", "PPSA99413")
HOMES = tuple("/data/homebrew/" + t for t in TITLES)
ASKABLE = ("default", "acceptEdits", "auto", "plan")  # modes where "ask" reaches a person; any other mode denies
READ = set("""
    api_catalog api_describe console_ui_state consoles_connect_timings consoles_discover consoles_link_history
    consoles_list consoles_readiness consoles_status devices_list disk_usage_start disk_usage_status
    engine_events_recent engine_status engine_version files_download files_hash files_list files_op_status files_read
    files_stat files_volumes folder_sizes games_doctor games_installed health_junk hw_fps hw_info hw_power hw_storage
    hw_temps install_history install_status install_wait jobs_get jobs_list jobs_wait logs_level_get logs_recent
    notifications_list payloads_list power_telemetry processes_list queue_list queue_wait registry_read rp_frame
    rp_session saves_backups_list saves_list settings_get space_check
""".split())
# tool: (console paths it changes -> may it be the title folder itself, other parameters that may pass)
WRITE = {
    "files_write": ({"path": False}, "text base64 create_only"),
    "files_mkdir": ({"path": True}, ""),
    "files_copy": ({"to": False}, "from op_id wait_s"),
    "files_move": ({"from": False, "to": False}, "op_id wait_s"),
    "upload_file": ({"dest": False}, "src tx_id bandwidth_cap_mbps"),
    "upload_dir": ({"dest_root": True}, "src_dir excludes skip_existing tx_id bandwidth_cap_mbps"),
    "upload_archive": ({"dest_root": True}, "archive format password excludes tx_id bandwidth_cap_mbps"),
    "games_launch": ({}, "title_id"),
    "games_stop": ({}, "title_id"),
}


def clean(path):
    """The normalized console path, or None if it cannot be trusted."""
    # ".." is refused, not resolved: the console may follow a link before it goes up
    if not isinstance(path, str) or not path.startswith("/") or ".." in path.split("/") or not path.isprintable():
        return None
    return posixpath.normpath("/" + path.lstrip("/"))


def theirs(name):
    """A folder of PPSA99412 with the person's save, mods and settings, in use or set aside by a test."""
    return name == "userdata" or name.startswith("userdata.pessoa")


def kept(path):
    """0 if a clean path is in none of those folders, 1 if it is one of them, more if it is below."""
    if not path or not path.startswith(HOMES[0] + "/"):
        return 0
    parts = path[len(HOMES[0]) + 1:].split("/")
    return len(parts) if theirs(parts[0]) else 0


def problem(name, args):
    """None if the call may run by itself, else why not."""
    if not name.startswith(PREFIX) or not isinstance(args, dict):
        return "chamada que a trava não entende"
    tool = name[len(PREFIX):]
    if tool == "files_download" and args.get("unsafe_read", False) is not False:
        return "leitura de pasta do sistema (unsafe_read)"
    if tool in READ:
        return None
    if tool == "api_request":
        return None if args.get("method", "GET") == "GET" else "api_request que não é GET"
    if tool not in WRITE:
        return "apaga ou muda o console, ou a trava não conhece a ferramenta"
    paths, other = WRITE[tool]
    # a false flag (overwrite: false) is the same as leaving it out; a true or unknown one is not
    extra = [k for k, v in args.items() if k not in ("console", *paths, *other.split()) and v is not False]
    if extra:
        return "opção fora da lista: " + ", ".join(extra)
    if "title_id" in other and args.get("title_id") not in TITLES:
        return "o título não é do port"
    # a copy's origin is only read, but taking a file out of the person's userdata still asks
    for key in (*paths, *(("from",) if tool == "files_copy" else ())):
        path = clean(args.get(key))
        if path is None:
            return f"{key}={args.get(key)!r} não dá para interpretar"
        if key in paths and not any(path.startswith(h + "/") or paths[key] and path == h for h in HOMES):
            return f"{key}={path!r} não está dentro de {' nem de '.join(HOMES)}"
        if kept(path) > 1:
            return f"{key}={path!r} mexe no userdata da pessoa"
    if tool == "files_move":
        ends = [clean(args["from"]), clean(args["to"])]
        if any(map(kept, ends)) and any(posixpath.dirname(e) != HOMES[0] for e in ends):
            return f"o userdata da pessoa só troca de nome dentro de {HOMES[0]}"
    # a folder or archive sent over the title can carry a userdata with it
    root = clean(args.get("dest_root"))
    if kept(root):
        return "envio direto no userdata da pessoa"
    if root == HOMES[0]:
        if tool == "upload_archive":
            return "o arquivo compactado pode trazer um userdata por cima do da pessoa"
        src = args.get("src_dir")
        if not (isinstance(src, str) and os.path.isabs(src) and os.path.isdir(src)):
            return "não deu para conferir se src_dir traz um userdata"
        if any(map(theirs, os.listdir(src))):
            return "src_dir traz um userdata, que cairia sobre o da pessoa"


def decide(raw):
    """The hook's JSON answer, or None to let the permission flow go on."""
    mode, what = None, "chamada ilegível"
    try:
        call = json.loads(raw)
        mode = call.get("permission_mode")
        name, args = call["tool_name"], call["tool_input"]
        what = name.removeprefix(PREFIX)
        why = problem(name, args)
        if why is None:
            return None
        what += " " + json.dumps({k: v for k, v in args.items() if k not in ("text", "base64")}, ensure_ascii=False)[:600]
    except Exception as e:  # fail closed
        why = f"erro da trava: {e!r}"
    decision = "ask" if mode in ASKABLE else "deny"
    reason = f"Trava do console: {what} -> {why}."
    if decision == "deny":
        reason += " Pare e relate; não tente por outro caminho."
    return {"hookSpecificOutput": {"hookEventName": "PreToolUse", "permissionDecision": decision,
                                   "permissionDecisionReason": reason}}


def test():
    def run(tool, args, mode="auto"):
        out = decide(json.dumps({"permission_mode": mode, "tool_name": PREFIX + tool, "tool_input": args}))
        return out["hookSpecificOutput"]["permissionDecision"] if out else "pass"

    ours, other = "/data/homebrew/PPSA99412", "/data/homebrew/PPSA01234"
    probe, user = "/data/homebrew/PPSA99413", ours + "/userdata"
    c = {"console": "10.0.0.2"}
    tmp = tempfile.TemporaryDirectory()
    plain, carries = tmp.name + "/plain", tmp.name + "/carries"
    os.makedirs(plain + "/sub/userdata")  # deeper down it does not land on the person's
    os.makedirs(carries + "/userdata")
    aside = user + ".pessoa-6.7c"
    os.makedirs(tmp.name + "/saved/userdata.pessoa")
    os.makedirs(tmp.name + "/test/userdata.teste")
    for want, tool, args in [
        # reads
        ("pass", "files_list", {"path": "/data"}),
        ("pass", "files_read", {"path": other + "/eboot.bin"}),
        ("pass", "files_hash", {"path": other, "algo": "blake3"}),
        ("pass", "files_download", {"src_path": other, "dest_dir": "/tmp/x", "kind": "folder"}),
        ("ask", "files_download", {"src_path": "/system", "dest_dir": "/tmp/x", "kind": "folder", "unsafe_read": True}),
        ("pass", "api_request", {"path": "/api/ps5/syslog/tail"}),
        ("pass", "api_request", {"path": "/api/ps5/volumes", "method": "GET"}),
        ("ask", "api_request", {"path": "/api/ps5/fs/delete", "method": "POST", "body": {}}),
        ("ask", "api_request", {"path": "/api/ps5/volumes", "method": "get"}),
        # writes
        ("pass", "upload_dir", {"src_dir": plain, "dest_root": ours}),
        ("pass", "upload_dir", {"src_dir": plain, "dest_root": ours + "/", "skip_existing": "safe"}),
        ("ask", "upload_dir", {"src_dir": plain, "dest_root": other}),
        ("ask", "upload_dir", {"src_dir": plain, "dest_root": "/data/homebrew"}),
        ("ask", "upload_dir", {"src_dir": plain, "dest_root": ours + "x"}),
        ("ask", "upload_dir", {"src_dir": plain, "dest_root": ours + "/../PPSA01234"}),
        ("ask", "upload_dir", {"src_dir": plain, "dest_root": "data/homebrew/PPSA99412"}),
        ("pass", "upload_file", {"src": "/tmp/e", "dest": "//data//homebrew/PPSA99413/./eboot.bin"}),
        ("ask", "upload_file", {"src": "/tmp/e", "dest": ours}),
        ("pass", "upload_archive", {"archive": "/tmp/a.zip", "format": "zip", "dest_root": ours + "/assets"}),
        ("ask", "upload_archive", {"archive": "/tmp/a.zip", "format": "zip", "dest_root": "/data"}),
        ("pass", "upload_archive", {"archive": "/tmp/a.zip", "format": "zip", "dest_root": probe}),
        ("pass", "files_write", {"path": ours + "/env.txt", "text": "A=1"}),
        ("ask", "files_write", {"path": "/data/ps5upload/autoload.txt", "text": "x"}),
        ("ask", "files_write", {"path": ours + "/a\u0000", "text": "x"}),
        ("ask", "files_write", {"path": [ours + "/env.txt"], "text": "x"}),
        ("ask", "files_write", {"text": "x"}),
        ("pass", "files_mkdir", {"path": ours}),
        ("ask", "files_mkdir", {"path": "/data/homebrew/NEW"}),
        ("pass", "files_copy", {"from": other + "/a", "to": ours + "/a", "overwrite": False}),
        ("ask", "files_copy", {"from": ours + "/a", "to": ours + "/b", "overwrite": True}),
        ("ask", "files_copy", {"from": ours + "/a", "to": "/mnt/usb0/a"}),
        # moves
        ("pass", "files_move", {"from": ours + "/a", "to": ours + "/a.old", "wait_s": 30}),
        ("ask", "files_move", {"from": ours, "to": ours + "/old"}),
        ("ask", "files_move", {"from": ours + "/", "to": "/data/homebrew/PPSA99413/old"}),
        ("ask", "files_move", {"from": other + "/a", "to": ours + "/a"}),
        ("ask", "files_move", {"from": ours + "/a", "to": "/data/a"}),
        ("ask", "files_move", {"from": ours + "/a", "to": ours + "/b", "overwrite": True}),
        # the person's userdata: only the whole folder is renamed, both ways
        ("pass", "files_move", {"from": user, "to": user + ".pessoa"}),
        ("pass", "files_move", {"from": user + ".pessoa", "to": user}),
        ("pass", "files_move", {"from": user + ".teste", "to": user}),
        ("ask", "files_move", {"from": user + "/nand", "to": ours + "/nand"}),
        ("ask", "files_move", {"from": ours + "/env.txt", "to": user + "/env.txt"}),
        ("ask", "files_write", {"path": user + "/Config.toml", "text": "x"}),
        ("ask", "files_write", {"path": ours + "//./userdata/Config.toml", "text": "x"}),
        ("pass", "files_write", {"path": user + ".teste/Config.toml", "text": "x"}),
        ("pass", "files_write", {"path": user + "-old", "text": "x"}),
        ("pass", "files_write", {"path": probe + "/userdata/Config.toml", "text": "x"}),
        ("pass", "files_mkdir", {"path": user + ".teste/nand"}),
        ("ask", "files_mkdir", {"path": user + "/nand"}),
        ("ask", "files_copy", {"from": user + "/save.bin", "to": user + ".teste/save.bin"}),
        ("ask", "files_copy", {"from": user + ".teste/save.bin", "to": user + "/save.bin"}),
        ("ask", "files_copy", {"from": ours + "/x/../userdata/save.bin", "to": ours + "/save.bin"}),
        ("pass", "files_copy", {"from": user, "to": user + ".copia"}),
        ("ask", "upload_file", {"src": "/tmp/s", "dest": user + "/save.bin"}),
        ("pass", "upload_file", {"src": "/tmp/s", "dest": user + ".teste/save.bin"}),
        ("ask", "upload_dir", {"src_dir": plain, "dest_root": user}),
        ("ask", "upload_dir", {"src_dir": plain, "dest_root": user + "/nand"}),
        ("pass", "upload_dir", {"src_dir": plain, "dest_root": user + ".teste"}),
        ("ask", "upload_dir", {"src_dir": carries, "dest_root": ours}),
        ("pass", "upload_dir", {"src_dir": carries, "dest_root": probe}),
        ("ask", "upload_dir", {"src_dir": tmp.name + "/missing", "dest_root": ours}),
        ("ask", "upload_dir", {"src_dir": "plain", "dest_root": ours}),
        ("ask", "upload_dir", {"dest_root": ours}),
        ("ask", "upload_archive", {"archive": "/tmp/a.zip", "format": "zip", "dest_root": ours}),
        ("ask", "upload_archive", {"archive": "/tmp/a.zip", "format": "zip", "dest_root": user}),
        ("pass", "upload_archive", {"archive": "/tmp/a.zip", "format": "zip", "dest_root": user + ".teste"}),
        # the same folder while a test has it set aside
        ("pass", "files_move", {"from": user, "to": aside}),
        ("pass", "files_move", {"from": aside, "to": user}),
        ("pass", "files_move", {"from": user, "to": user + ".teste"}),  # the test's own goes back after the run
        ("ask", "files_move", {"from": user, "to": ours + "/bak/userdata"}),
        ("ask", "files_move", {"from": user, "to": probe + "/userdata"}),
        ("ask", "files_move", {"from": aside, "to": probe + "/x"}),
        ("ask", "files_move", {"from": user + ".pessoa", "to": ours + "/bak/x"}),
        ("ask", "files_move", {"from": probe + "/userdata", "to": user}),
        ("ask", "files_move", {"from": aside + "/save.bin", "to": ours + "/save.bin"}),
        ("ask", "files_write", {"path": user + ".pessoa/Config.toml", "text": "x"}),
        ("ask", "files_write", {"path": aside + "/Config.toml", "text": "x"}),
        ("ask", "files_mkdir", {"path": aside + "/nand"}),
        ("ask", "files_copy", {"from": aside + "/save.bin", "to": user + ".teste/save.bin"}),
        ("ask", "files_copy", {"from": user + ".teste/save.bin", "to": aside + "/save.bin"}),
        ("ask", "upload_file", {"src": "/tmp/s", "dest": aside + "/save.bin"}),
        ("ask", "upload_dir", {"src_dir": plain, "dest_root": aside}),
        ("ask", "upload_archive", {"archive": "/tmp/a.zip", "format": "zip", "dest_root": aside}),
        ("ask", "upload_dir", {"src_dir": tmp.name + "/saved", "dest_root": ours}),
        ("pass", "upload_dir", {"src_dir": tmp.name + "/test", "dest_root": ours}),
        # titles
        ("pass", "games_launch", {"title_id": "PPSA99412"}),
        ("pass", "games_stop", {"title_id": "PPSA99413"}),
        ("ask", "games_launch", {"title_id": "PPSA47989"}),
        ("ask", "games_stop", {"title_id": "PPSA01234"}),
        ("ask", "games_stop", {}),
        ("ask", "games_stop", {"title_id": "PPSA99412", "confirm_friends": True}),
        # everything else, and the unknown
        ("ask", "files_delete", {"path": ours + "/env.txt"}),
        ("ask", "files_chmod", {"path": ours, "mode": "0755"}),
        ("ask", "power_control", {"action": "reboot"}),
        ("ask", "processes_kill", {"pid": 100}),
        ("ask", "shell_run", {"cmd": "ls"}),
        ("ask", "games_unregister", {"title_id": "PPSA99412"}),
        ("ask", "games_register", {"src_path": ours}),
        ("ask", "saves_restore", {}),
        ("ask", "cleanup_apply", {}),
        ("ask", "payloads_send", {}),
        ("ask", "health_scan", {}),
        ("ask", "tool_that_does_not_exist", {}),
    ]:
        got = run(tool, {**c, **args})
        assert got == want, (want, got, tool, args)

    # no person to ask: deny
    for mode in ("bypassPermissions", "dontAsk", None):
        assert run("files_delete", {"path": ours}, mode) == "deny", mode
        assert run("files_list", {"path": "/data"}, mode) == "pass", mode
    # malformed input fails closed
    for raw in (b"\xff\xfe", "", "not json", "[]", "{}", '{"permission_mode": "auto", "tool_name": 3, "tool_input": {}}',
                '{"permission_mode": "auto", "tool_name": "mcp__ps5upload__files_write", "tool_input": "x"}'):
        assert decide(raw)["hookSpecificOutput"]["permissionDecision"] in ("ask", "deny"), raw
    assert decide(json.dumps({"tool_name": "Bash", "tool_input": {}}))
    reason = decide(json.dumps({"permission_mode": "auto", "tool_name": PREFIX + "files_delete",
                                "tool_input": {"path": other}}))["hookSpecificOutput"]["permissionDecisionReason"]
    assert "files_delete" in reason and other in reason, reason
    print("ok")


if sys.argv[1:] == ["--test"]:
    test()
elif answer := decide(sys.stdin.buffer.read()):  # bytes: a bad encoding fails inside decide()
    print(json.dumps(answer))
