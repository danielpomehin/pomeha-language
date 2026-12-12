#!/usr/bin/env python3
"""Run `python3 ai.py` in an empty (or new) project folder and follow the screen.

The script writes one .md file per chat into .ai/out/. Upload it to any free chat.
Copy the reply (or download it) and the script picks it up by itself, validates it,
writes the files, runs the checks, commits, and prepares the next step.
"""
import hashlib, json, os, re, secrets, shutil, signal, subprocess, sys, time
from pathlib import Path

PARALLEL = 3               # chats open at the same time
MAX_LINES, MAX_BYTES = 300, 16_000   # limits for every file the AI writes
MAX_FAILS = 3              # failed checks before the task goes back to the planner
PACK_BYTES = 100_000       # project files sent to a worker; required files always go
TIMEOUT = 300              # seconds per check command
ROOT = Path.cwd()
AI = ROOT / ".ai"
STATE, OUT, INBOX = AI / "state.json", AI / "out", AI / "inbox"

REPLY_FORMAT = """## Reply format (parsed by a script, follow exactly)
Send the reply as a downloadable .txt file, or as ONE code block fenced with four backticks.
First line: AI-REPLY, a space, then the id {token}
Last line: AI-END
Between them only blocks. Each block starts with a line `<<<KIND argument` and ends with a line `<<<END`.
"""

PLANNER = """# You are the planner
You have no memory. Everything about the project is in this file.
If anything that changes the plan is unknown (goal, stack, audience, priorities), ask the user
ALL questions in ONE plain-text message, in the user's language, and wait. Never guess.
Then plan the next small step: at most 8 tasks. Another chat executes each task and sees only
the files you list, PROJECT text and the file index.
- One task = one small change in exactly ONE file. Independent tasks run in parallel.
- All checks must pass after EVERY task. To change an interface: add the new form, move the
  callers one by one, then remove the old form. A change over several files = several tasks.
- Every file must stay under {lines} lines and {bytes} bytes. Design many small files.
- `write`: the single file the task creates, changes or deletes. `read`: files it must see (interfaces, callers).
- `after`: ids of tasks that must finish first.
- `check`: one shell command run from the project root that exits 0 only if the task works
  (it is re-run after every later task). Write tests as part of the task. Use `-` only if impossible.
- `do`: exact behavior, names and signatures other tasks rely on.
If all goals are reached and the user wants nothing more, send only a DONE block.

""" + REPLY_FORMAT + """
Blocks:
<<<PROJECT
goals, stack, conventions, decisions (the COMPLETE text, under 60 lines)
<<<END
<<<TASK T1
title: short title
write: src/a.py
read: -
after: -
check: python3 -m unittest tests.test_a
do: description, may take several lines
<<<END
or:
<<<DONE
<<<END
"""

WORKER = """# You are the worker
You have no memory. Do exactly the task below, using only what is in this file.
- Return the COMPLETE new content of every file you create or change. No diffs, no omissions.
- Change only the one file in `write`. If that is not enough, send a PROBLEM block.
- Every file must stay under {lines} lines and {bytes} bytes.
- Do not invent APIs. Send NEED blocks only for a file listed under `Not included`.
- If the task is wrong or impossible, send only a PROBLEM block.
- If you must ask the user, ask everything in ONE message and wait.

""" + REPLY_FORMAT + """
Blocks:
<<<FILE path/to/file | one line: what this file is and what it provides
full file content
<<<END
<<<DELETE path/to/file
<<<END
<<<NEED path/to/file
<<<END
<<<PROBLEM
what is wrong
<<<END
"""


def sh(cmd, **kw):
    return subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, **kw)


def git(*args):
    return sh(["git", "-c", "core.quotepath=false", *args])


def load():
    if STATE.exists():
        return json.loads(STATE.read_text())
    return {"project": "", "tasks": [], "done": [], "checks": [], "purpose": {},
            "plan": None, "note": "", "finished": False, "backup": {}, "seen": []}


def save(s):
    tmp = STATE.with_suffix(".tmp")
    tmp.write_text(json.dumps(s, ensure_ascii=False, indent=1))
    tmp.replace(STATE)


def safe(path):
    p = Path(path)
    bad = (not path or p.is_absolute() or ".." in p.parts or p.parts[:1] in ((".ai",), ("ai.py",))
           or ".git" in (x.lower() for x in p.parts)
           or not (ROOT / p).resolve().is_relative_to(ROOT.resolve()) or (ROOT / p).is_dir())
    if bad:
        raise ValueError(f"forbidden path: {path!r}")
    return p.as_posix()


def files():
    out = git("ls-files", "-z", "--cached", "--others", "--exclude-standard").stdout.split("\0")
    return sorted(f for f in set(out) if f and f != "ai.py" and not f.startswith(".ai/")
                  and (ROOT / f).is_file())


def read(path):
    try:
        return (ROOT / path).read_text()
    except (OSError, UnicodeDecodeError):
        return None


def index(s):
    return "\n".join(f"- {f}: {s['purpose'].get(f, '')}" for f in files()) or "(no files yet)"


def related(paths):
    """Local files imported or included by `paths` (one level)."""
    names = {}
    for f in files():
        p = Path(f)
        for key in (f, p.name, p.with_suffix("").as_posix().replace("/", "."), p.stem):
            names.setdefault(key, set()).add(f)
    found = set()
    for path in paths:
        for line in (read(path) or "").splitlines():
            if m := re.match(r'\s*#include\s+"([^"]+)"', line):   # C: relative to the file first
                local = os.path.normpath((Path(path).parent / m[1]).as_posix())
                found |= {local} if (ROOT / local).is_file() else names.get(m[1], set())
            elif re.match(r"\s*(from|import|use|mod|require|export .* from)\b|.*(@import|require\()", line):
                for word in re.findall(r"[\w./-]+", line):
                    word = re.sub(r"^(\.{1,2}/)+|^\.+", "", word)
                    found |= names.get(word, set())
    return sorted(found - set(paths))


def dump(paths):
    parts = []
    for f in paths:
        text = read(f)
        if text is not None:
            parts.append(f"### {f}\n~~~~\n{text.rstrip()}\n~~~~\n")
    return "\n".join(parts) or "(none)\n"


def copy(text):
    for cmd in (["wl-copy"], ["xclip", "-selection", "clipboard", "-i"]):
        if shutil.which(cmd[0]):
            try:
                if subprocess.run(cmd, input=text, text=True, stdout=subprocess.DEVNULL,
                                  stderr=subprocess.DEVNULL, timeout=3).returncode == 0:
                    return True
            except subprocess.TimeoutExpired:
                pass
    return False


def token():
    return secrets.token_hex(4)


def pack(s, name, tok, template, body):
    head = template.replace("{token}", tok).replace("{lines}", str(MAX_LINES)).replace("{bytes}", str(MAX_BYTES))
    path = OUT / f"{name}-{tok}.md"
    path.write_text(f"{head}\n## PROJECT\n{s['project'] or '(new project)'}\n\n## File index\n{index(s)}\n\n{body}")
    print(f"\n>> New chat: upload {path.relative_to(ROOT)} and send: Follow this file.")


def pack_plan(s):
    s["plan"] = token()
    done = "\n".join(s["done"][-30:]) or "(nothing)"
    pack(s, "plan", s["plan"], PLANNER, f"## Done tasks\n{done}\n\n## Problem to solve first\n{s['note'] or '(none)'}\n")


def pack_task(s, t):
    """One upload carries everything: task files, their dependencies, then the rest of the project."""
    t["token"] = token()
    base = [f for f in dict.fromkeys(t["write"] + t["read"]) if (ROOT / f).is_file()]
    deps, todo = [], base
    while todo:                                   # dependencies of dependencies too
        todo = [f for f in related(todo) if f not in base + deps]
        deps += todo
    sent, left, size = [], [], 0
    for f in dict.fromkeys(base + deps + files()):
        text = read(f)
        if text is None:
            continue
        if f in base or size + len(text.encode()) <= PACK_BYTES:
            sent.append(f)
            size += len(text.encode())
        else:
            left.append(f)
    spec = "\n".join(f"{k}: {t[k]}" for k in ("title", "write", "read", "check", "do"))
    pack(s, t["id"], t["token"], WORKER,
         f"## Task\n{spec}\n\n## Not included\n{', '.join(left) or '(nothing: every text file is here)'}"
         f"\n\n## Files\n{dump(sent)}")


def schedule(s):
    """Open every chat that can be opened right now."""
    if s["finished"]:
        return
    open_ = [t for t in s["tasks"] if t.get("token") and not t["done"]]
    left = [t for t in s["tasks"] if not t["done"]]
    if s["note"] or not left:
        if not open_ and not s["plan"]:
            s["tasks"] = []
            pack_plan(s)
        return
    done = {t["id"] for t in s["tasks"] if t["done"]}
    for t in left:
        if len(open_) >= PARALLEL or t.get("token") or not set(t["after"]) <= done:
            continue
        clash = any(set(t["write"]) & set(o["write"] + o["read"]) or set(o["write"]) & set(t["read"])
                    for o in open_)
        if not clash:
            pack_task(s, t)
            open_.append(t)


def parse(text):
    """Return (token, blocks) for a complete reply, else None."""
    lines = text.replace("\r\n", "\n").split("\n")
    starts = [(i, m[1]) for i, l in enumerate(lines) if (m := re.fullmatch(r"\s*AI-REPLY ([0-9a-f]{8})\s*", l))]
    if not starts:
        return None
    i, tok = starts[-1]
    blocks, cur = [], None
    for line in lines[i + 1:]:
        if cur:
            if line.rstrip() == "<<<END":
                blocks.append(cur)
                cur = None
            else:
                cur[2].append(line)
        elif line.strip() == "AI-END":
            return tok, blocks
        elif m := re.fullmatch(r"<<<(\w+)\s*(.*)", line.rstrip()):
            cur = (m[1], m[2], [])
    return tok, None          # truncated


def parse_plan(blocks, s):
    project, tasks = s["project"], []
    for kind, arg, body in blocks:
        if kind == "PROJECT":
            project = "\n".join(body).strip()
        elif kind == "TASK":
            t = {"id": arg.strip(), "done": False, "fails": 0}
            for n, line in enumerate(body):
                key, sep, val = line.partition(":")
                if key == "do" and sep:
                    t["do"] = "\n".join([val, *body[n + 1:]]).strip()
                    break
                t[key.strip()] = val.strip()
            missing = {"title", "write", "do"} - t.keys()
            if missing or not re.fullmatch(r"[\w-]+", t["id"]):
                raise ValueError(f"task {t['id']!r}: bad id or missing {missing}")
            for k in ("write", "read", "after"):
                t[k] = [x.strip() for x in t.get(k, "").split(",") if x.strip() not in ("", "-")]
            t["write"], t["read"] = [safe(x) for x in t["write"]], [safe(x) for x in t["read"]]
            t["check"] = t.get("check", "-") or "-"
            if len(t["write"]) != 1:
                raise ValueError(f"task {t['id']}: write must name exactly one file")
            tasks.append(t)
    ids = [t["id"] for t in tasks]
    if not project or not tasks or len(ids) != len(set(ids)) or len(ids) > 8:
        raise ValueError("need a PROJECT block and 1-8 TASK blocks with unique ids (or a DONE block)")
    for n, t in enumerate(tasks):
        if set(t["after"]) - set(ids):
            raise ValueError(f"task {t['id']}: unknown id in after")
        for o in tasks[:n]:                       # same file: keep the listed order
            if set(o["write"]) & set(t["write"] + t["read"]):
                t["after"].append(o["id"])
        for f in t["read"]:
            if not (ROOT / f).is_file():
                makers = [o["id"] for o in tasks if f in o["write"] and o is not t]
                if not makers:
                    raise ValueError(f"task {t['id']}: reads {f}, which does not exist and no task creates")
                t["after"].append(makers[0])
    for t in tasks:
        t["after"] = list(dict.fromkeys(t["after"]))
    ok = set()
    while len(ok) < len(tasks):
        ready = {t["id"] for t in tasks if set(t["after"]) <= ok} - ok
        if not ready:
            raise ValueError("tasks depend on each other in a cycle")
        ok |= ready
    return project, tasks


def run_checks(cmds):
    for cmd in cmds:
        print(f"   check: {cmd}")
        p = subprocess.Popen(cmd, shell=True, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             text=True, errors="replace", start_new_session=True,
                             env={**os.environ, "PYTHONDONTWRITEBYTECODE": "1"})
        try:
            out, _ = p.communicate(timeout=TIMEOUT)
        except (subprocess.TimeoutExpired, KeyboardInterrupt) as e:
            os.killpg(p.pid, signal.SIGKILL)
            out, _ = p.communicate()
            if isinstance(e, KeyboardInterrupt):
                raise
            out += "\nTIMEOUT"
        if p.returncode == 77:
            print("   SKIPPED (exit 77): not verified")
        elif p.returncode:
            return f"`{cmd}` exited with {p.returncode}:\n{out[-4000:]}"
    return ""


def restore(s):
    for f, text in s["backup"].items():
        if text is None:
            (ROOT / f).unlink(missing_ok=True)
        else:
            (ROOT / f).write_text(text)
    s["backup"] = {}


def commit(s, paths, msg):
    save(s)
    paths = [*paths, ".ai/state.json", ".ai/.gitignore"]
    tracked = set(git("ls-files", "-z").stdout.split("\0"))
    paths = [p for p in paths if (ROOT / p).exists() or p in tracked]
    git("add", "-A", "--", *paths)
    r = git("commit", "-m", msg, "--", *paths)
    if r.returncode:
        print("!! git commit failed, commit by hand:\n" + r.stderr + r.stdout)


def apply(s, t, blocks):
    """Write a worker reply. Returns an error text, or '' when committed."""
    changes, purpose = {}, {}
    for kind, arg, body in blocks:
        if kind not in ("FILE", "DELETE"):
            raise ValueError(f"unexpected block {kind}")
        name, _, why = arg.partition("|")
        f = safe(name.strip())
        if f not in t["write"]:
            raise ValueError(f"{f} is not in this task's write list")
        if (ROOT / f).is_file() and read(f) is None:
            raise ValueError(f"{f} is binary and cannot be changed")
        if kind == "DELETE":
            changes[f] = None
            continue
        if len(body) > 1 and body[0].startswith("```") and body[-1].strip() == "```":
            body = body[1:-1]
        text = "\n".join(body).rstrip("\n") + "\n"
        if len(body) > MAX_LINES or len(text.encode()) > MAX_BYTES:
            raise ValueError(f"{f} is too big ({len(body)} lines); keep it smaller, or send PROBLEM")
        if not why.strip():
            raise ValueError(f"{f}: add `| description` after the path")
        changes[f], purpose[f] = text, why.strip()
    if not changes:
        raise ValueError("no FILE or DELETE blocks")
    s["backup"] = {f: read(f) for f in changes}
    save(s)
    try:
        for f, text in changes.items():
            if text is None:
                (ROOT / f).unlink(missing_ok=True)
            else:
                (ROOT / f).parent.mkdir(parents=True, exist_ok=True)
                (ROOT / f).write_text(text)
        new = [t["check"]] if t["check"] != "-" else []
        error = run_checks(dict.fromkeys(s["checks"] + new))
    except BaseException:
        restore(s)
        save(s)
        raise
    if error:
        restore(s)
        return error
    s["backup"] = {}
    s["checks"] = list(dict.fromkeys(s["checks"] + new))
    for f, text in changes.items():
        s["purpose"].pop(f, None)
        if text is not None:
            s["purpose"][f] = purpose[f]
    t["done"] = True
    s["done"].append(f"- {t['title']}" + ("" if new else " (NOT VERIFIED: no check)"))
    commit(s, changes, t["title"])
    print(f"OK {t['id']}: {t['title']}" + ("" if new else "  (not verified: task has no check)"))
    return ""


def tell(tok, message):
    text = f"{message}\nSend the complete corrected reply again, same format, same id {tok}."
    how = "copied to clipboard" if copy(text) else "also saved in .ai/out/feedback.txt"
    (OUT / "feedback.txt").write_text(text)
    print(f"\n!! {message[:600]}\n>> Paste this into the SAME chat ({how}).")


def handle(s, tok, blocks):
    t = next((x for x in s["tasks"] if x.get("token") == tok and not x["done"]), None)
    if not t and tok != s["plan"]:
        return                                       # old or foreign reply
    if blocks is None:
        return tell(tok, "The reply was cut off (no AI-END). Send it as a downloadable file.")
    try:
        if not t:
            if [b[0] for b in blocks] == ["DONE"]:
                s.update(finished=True, plan=None, note="")
                commit(s, [], "All goals reached")
                return print("\nProject finished. Run python3 ai.py again to add features.")
            project, tasks = parse_plan(blocks, s)
            s.update(project=project, tasks=tasks, plan=None, note="")
            commit(s, [], "Plan")
            return print(f"OK plan: {len(tasks)} tasks")
        need = [safe(a.strip()) for k, a, _ in blocks if k == "NEED"]
        if need:
            t["read"] = list(dict.fromkeys(t["read"] + [f for f in need if (ROOT / f).is_file()]))
            absent = [f for f in need if not (ROOT / f).is_file()]
            return tell(tok, f"Requested files:\n{dump(need)}\nThese do not exist: {absent or 'none'}")
        problem = "\n".join(l for k, _, b in blocks if k == "PROBLEM" for l in b)
        error = problem or apply(s, t, blocks)
        if error:
            t["fails"] += 1
            if problem or t["fails"] >= MAX_FAILS:
                s["note"] += f"Task {t['title']!r} ({t['do']}) failed:\n{error}\n"
                t["token"] = None
                s["tasks"].remove(t)
                return print(f"!! {t['id']} goes back to the planner")
            tell(tok, "Your files were rolled back because a check failed:\n" + error)
    except (ValueError, OSError) as e:
        tell(tok, f"Reply rejected: {e}")


def sources(downloads):
    """Texts that may be replies: clipboard, ~/Downloads, .ai/inbox."""
    for cmd in (["wl-paste", "-n"], ["xclip", "-selection", "clipboard", "-o"]):
        if shutil.which(cmd[0]):
            try:
                r = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=3)
                if r.returncode == 0:
                    yield r.stdout
                    break
            except subprocess.TimeoutExpired:
                pass
    for folder in (downloads, INBOX):
        for p in folder.glob("*") if folder.is_dir() else []:
            try:
                st = p.stat()
                if p.is_file() and st.st_size < 500_000 and time.time() - st.st_mtime < 86_400:
                    yield p.read_text()
            except (OSError, UnicodeDecodeError):
                pass


def setup():
    if not shutil.which("git"):
        sys.exit("git is required: install it and run again")
    for d in (OUT, INBOX):
        d.mkdir(parents=True, exist_ok=True)
    (AI / ".gitignore").write_text("out/\ninbox/\n*.tmp\n")
    if git("rev-parse", "--show-toplevel").stdout.strip() != str(ROOT.resolve()):
        git("init")
    for key, val in (("user.name", "ai"), ("user.email", "ai@localhost")):
        if not git("config", key).stdout.strip():
            git("config", key, val)
    ignore = ROOT / ".git" / "info" / "exclude"
    ignore.parent.mkdir(exist_ok=True)
    if "__pycache__" not in (ignore.read_text() if ignore.exists() else ""):
        with ignore.open("a") as f:
            f.write("\n__pycache__/\nnode_modules/\ntarget/\nbuild/\n.zig-cache/\n")


def main():
    setup()
    s = load()
    restore(s)                                       # interrupted run
    s["finished"] = False
    downloads = Path(sh(["xdg-user-dir", "DOWNLOAD"]).stdout.strip()
                     if shutil.which("xdg-user-dir") else Path.home() / "Downloads")
    if downloads == Path.home():
        downloads = Path.home() / "Downloads"
    # keep chats that are still open: replies to them stay valid after a restart
    for t in [s, *s["tasks"]]:
        key = "plan" if t is s else "token"
        if t.get(key) and not t.get("done"):
            found = list(OUT.glob(f"*-{t[key]}.md"))
            if found:
                print(f">> Still waiting: {found[0].relative_to(ROOT)}")
            else:
                t[key] = None
    print(f"Waiting for replies from: clipboard, {downloads}, .ai/inbox  (Ctrl+C to stop)")
    while not s["finished"]:
        schedule(s)
        save(s)
        for text in sources(downloads):
            digest = hashlib.sha256(text.encode()).hexdigest()
            reply = parse(text)
            if reply and digest not in s["seen"]:
                s["seen"] = (s["seen"] + [digest])[-200:]
                handle(s, *reply)
                schedule(s)
                save(s)
        time.sleep(1)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\nStopped. Run python3 ai.py to continue.")
