#!/usr/bin/env python3
"""Keeps each role to its own files: the orchestrator writes only docs/ps5/ (and its private memory) and runs only git,
QA writes only ps5/tests/ inside the project. A guard rail against slips, not a security boundary.
`limite-de-escrita.py --test` checks the rules."""
import json, re, shlex, sys
from pathlib import Path

FORK = Path(__file__).resolve().parents[2]  # EmissaryRecomp/; the task worktrees are its siblings
ROOT = FORK.parent
READ = {"log", "diff", "show", "status", "blame", "grep", "rev-parse", "ls-files", "merge-base"}


def git_problem(cmd, cwd):
    bare = re.sub(r"'[^']*'|\"(?:\\.|[^\"\\])*\"", "Q", cmd.strip())
    if re.search(r"[;&|<>\n(){}]", bare) or "`" in cmd or "$(" in cmd:
        return "um comando git por vez, sem encadear nem redirecionar"
    w = shlex.split(cmd)
    where = Path(cwd)
    if w[:2] == ["git", "-C"]:
        where, w = where / w[2], ["git"] + w[3:]
    if len(w) < 2 or w[0] != "git" or any(x.startswith("--output") for x in w):
        return "só git"
    sub, args = w[1], w[2:]
    forced = {"-D", "-f", "-m", "-M", "--force"} & set(args)
    if sub in READ or sub == "branch" and not forced:
        return None
    if sub == "worktree":
        return None if args and args[0] in {"list", "add", "remove"} and not forced else "worktree: só list, add e remove, sem forçar"
    if where.resolve() != FORK:
        return f"git {sub} só em EmissaryRecomp; na worktree da tarefa quem escreve é o desenvolvedor"
    if sub == "add":
        ok = args and all((FORK / a).resolve().is_relative_to(FORK / "docs/ps5") for a in args)
        return None if ok else "git add só em docs/ps5/"
    if sub == "commit":
        return "commit sem -a nem --amend, só do que está em docs/ps5/" if any(re.match(r"-[b-zA-Z]*a|--all|--amend", a) for a in args) else None
    if sub == "merge":
        return None
    return f"git {sub} não é do orquestrador"


def problem(call):
    who, tool, i = call.get("agent_type") or "", call.get("tool_name"), call["tool_input"]
    if tool == "Bash":
        p = who == "orquestrador" and git_problem(i.get("command", ""), call["cwd"])
        return f"orquestrador: {p}. Código e compilação são dos dev-*, teste é do qa, busca é do explorador: delegue." if p else None
    path = (Path(call["cwd"]) / (i.get("file_path") or i.get("notebook_path") or "")).resolve()
    if who == "orquestrador":
        ok = path.is_relative_to(FORK / "docs/ps5") or path.is_relative_to(Path.home() / ".claude/projects")
        return None if ok else f"orquestrador não edita {path}, só docs/ps5/. Código é tarefa de um dev-*: delegue."
    if who == "qa" and path.is_relative_to(ROOT):
        ok = path.relative_to(ROOT).parts[1:3] == ("ps5", "tests")
        return None if ok else f"qa não edita {path}, só ps5/tests/. Relate o defeito ao orquestrador."


def test():
    def run(who, tool, value):
        return problem({"agent_type": who, "tool_name": tool, "cwd": str(ROOT), "tool_input": {"command": value, "file_path": value}}) is None
    for ok, who, tool, value in [
        (1, "orquestrador", "Bash", "git -C EmissaryRecomp log --oneline -5"),
        (1, "orquestrador", "Bash", "git -C wt-2.1-setup diff ps5...HEAD"),
        (1, "orquestrador", "Bash", "git -C EmissaryRecomp worktree add ../wt-2.5-cmake -b ps5-2.5-cmake ps5"),
        (1, "orquestrador", "Bash", "git -C EmissaryRecomp worktree remove ../wt-2.5-cmake"),
        (0, "orquestrador", "Bash", "git -C EmissaryRecomp worktree remove --force ../wt-2.5-cmake"),
        (1, "orquestrador", "Bash", "git -C EmissaryRecomp merge --no-ff ps5-2.5-cmake"),
        (0, "orquestrador", "Bash", "git -C wt-2.1-setup merge ps5"),
        (1, "orquestrador", "Bash", "git -C EmissaryRecomp add docs/ps5/BACKLOG.md"),
        (0, "orquestrador", "Bash", "git -C EmissaryRecomp add docs/ps5/../../wiicompiled"),
        (1, "orquestrador", "Bash", "git -C EmissaryRecomp commit -m 'docs(ps5): a; b\n\nCo-Authored-By: x <y>'"),
        (0, "orquestrador", "Bash", "git -C EmissaryRecomp commit -am x"),
        (0, "orquestrador", "Bash", "git -C EmissaryRecomp branch -D ps5"),
        (0, "orquestrador", "Bash", "git -C EmissaryRecomp push"),
        (0, "orquestrador", "Bash", "git -C EmissaryRecomp log; ninja"),
        (0, "orquestrador", "Bash", "ninja -C build"),
        (1, "orquestrador", "Write", "EmissaryRecomp/docs/ps5/planos/2.5.md"),
        (0, "orquestrador", "Edit", "wt-2.1-setup/ps5/tools/setup.sh"),
        (0, "orquestrador", "Edit", "EmissaryRecomp/AGENTS.md"),
        (1, "dev-plataforma", "Bash", "ninja -C build"),
        (1, "dev-plataforma", "Edit", "wt-2.1-setup/ps5/tools/setup.sh"),
        (1, "qa", "Write", "wt-2.3-testes-console/ps5/tests/klog.py"),
        (0, "qa", "Edit", "wt-2.3-testes-console/ps5/src/main.c"),
        (1, "qa", "Write", "/tmp/klog.py"),
        (1, "", "Edit", "EmissaryRecomp/AGENTS.md"),
    ]:
        assert run(who, tool, value) == bool(ok), (ok, who, tool, value)
    print("ok")


if sys.argv[1:] == ["--test"]:
    test()
elif why := problem(json.load(sys.stdin)):
    print(why, file=sys.stderr)
    sys.exit(2)
