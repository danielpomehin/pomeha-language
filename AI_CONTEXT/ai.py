#!/usr/bin/env python3
"""Run from the project root: python AI_CONTEXT/ai.py <command>

  next             decide the next step and prepare archive(s) for the AI (use this)
  status           short overview: archived waves, plan, patch states (builds no archives)
  integrate        apply the current wave patch, run checks, and roll back automatically on failure
  done [--no-commit] [--skip-tests]  after successful integration: archive the wave and make a
                   git commit (--no-commit: archive only). Checks are skipped only when
                   `integrate` recorded a pass for exactly the current patch hashes.
  replan           drop the unfinished waves back into the backlog and plan again
  index            rebuild AI_CONTEXT/INDEX.md
  check [patch]    git apply --check for a patch
  audit            pack the whole project for an audit chat (only when no plan is active)
"""
import hashlib, json, os, re, shlex, shutil, subprocess, sys, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CTX = ROOT / "AI_CONTEXT"
PATCHES, SUMS, HIST = CTX / "patches", CTX / "summaries", CTX / "history"
PROJECT, TASKS, LOG, BACKLOG, COUNTER = (CTX / n for n in
                                          ("PROJECT.md", "TASKS.md", "LOG.md", "BACKLOG.md", "counter.txt"))
STATE = CTX / "state.json"                # applied-wave record, passed checks, approved test.cmd changes
ALLOWED_FILE = CTX / "patch_allowed.json"  # per-patch allowed path sets, written by pack_fix
OUT = CTX / "_packs"          # inside AI_CONTEXT/, ignored by AI_CONTEXT/.gitignore
SKIP = {".git", "node_modules", "__pycache__", ".venv", "venv", "dist", "build",
        "_packs", "target", ".idea", ".vscode"}
SKIP_FILES = {".gitignore"}
MAX_BYTES = 200_000
CHUNK_KB = 300
BUDGET_KB = 40
MAX_FILES = 3  # files a task may change
MAX_WAVES, MAX_PER_WAVE, MAX_TASKS = 3, 5, 12
LOG_TAIL = 40  # LOG.md lines packed into each archive
rel = lambda p: Path(p).relative_to(ROOT).as_posix()
TEST_CMD = "AI_CONTEXT/test.cmd"


SHELL_META = re.compile(r"[|;&<>`$()]")
# Patch features the workflow never allows: rename/copy sections hide the old path
# from `git apply --numstat` (a rename out of AI_CONTEXT/prompts/ or into an allowed path would
# slip past the path checks), and non-regular new files (symlink 120000, gitlink
# 160000) can point reads and checks outside the repository.
RENAME_COPY = re.compile(r"(?m)^(rename|copy) (?:from|to) ")
BAD_MODE = re.compile(r"(?m)^new (?:file )?mode (?!100(?:644|755)\b)(\S+)")

def run_checked_command(command, label):
    """Run a simple executable + arguments only; require interactive approval."""
    if SHELL_META.search(command):
        raise RuntimeError(f"{label} uses shell operators or expansion; run it manually or simplify it.")
    argv = shlex.split(command, posix=(os.name != "nt"))
    if not argv:
        return 0, ""
    print(f"\nCommand requested ({label}):\n  {command}")
    if not sys.stdin.isatty():
        raise RuntimeError("Refusing to run configured commands without an interactive terminal.")
    if input("Run this command? [y/N] ").strip().lower() not in {"y", "yes"}:
        raise RuntimeError(f"Command declined: {command}")
    r = subprocess.run(argv, cwd=ROOT, capture_output=True, text=True)
    return r.returncode, (r.stdout + r.stderr).strip()


# ---- patch paths (from git apply itself) and state file --------------------

def sha256_file(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def patch_hashes():
    """sha256 of every patch file currently in AI_CONTEXT/patches."""
    if not PATCHES.is_dir():
        return {}
    return {p.name: sha256_file(p) for p in sorted(PATCHES.glob("*.patch"))}


def load_state():
    try:
        return json.loads(STATE.read_text(encoding="utf-8"))
    except Exception:
        return {}


def save_state(st):
    CTX.mkdir(exist_ok=True)
    STATE.write_text(json.dumps(st, indent=1, sort_keys=True) + "\n", encoding="utf-8")


def clear_state():
    if STATE.exists():
        STATE.unlink()
    if ALLOWED_FILE.exists():
        ALLOWED_FILE.unlink()


def record_applied(ids, names):
    """Remember that this wave was verified as applied (task ids + wave patch hashes)."""
    st = load_state()
    hashes = patch_hashes()
    st["tasks"] = ids
    st["applied"] = {n: hashes[n] for n in names if n in hashes}
    save_state(st)


def record_checks_passed():
    st = load_state()
    st["checks"] = patch_hashes()
    save_state(st)


def wave_patch_names(tasks):
    merged = PATCHES / "merged.patch"
    if merged.is_file():
        return ["merged.patch"]
    return [f"{t}.patch" for t in sorted(tasks)]


def patch_paths(pf):
    """Files a patch would change, as reported by git apply itself.

    Unlike a scan for `diff --git` lines this also sees plain unified-diff
    sections (only ---/+++ headers), which git apply happily applies.
    Returns None if git apply cannot read the patch.
    """
    r = subprocess.run(["git", "apply", "--numstat", "-z", "--recount", str(pf)],
                       cwd=ROOT, capture_output=True, text=True)
    if r.returncode != 0:
        return None
    out = set()
    for tok in r.stdout.split("\0"):
        tok = tok.strip()
        if not tok:
            continue
        m = re.match(r"^(?:-|\d+)\t(?:-|\d+)\t?(.*)$", tok, re.S)
        p = (m.group(1) if m else tok).strip()
        if p:
            out.add(p)
    return out


def git_paths_from_patches(patches):
    paths = set()
    for pf in patches:
        if pf.exists():
            pp = patch_paths(pf)
            if pp:
                paths.update(pp)
    return sorted(paths)


def verify_wave_applied(tasks):
    ids = sorted(tasks)
    st = load_state()
    hashes = patch_hashes()
    rec = st.get("applied") or {}
    if st.get("tasks") == ids and rec and all(hashes.get(n) == h for n, h in rec.items()):
        return True  # an earlier run verified this exact wave as applied
    merged = PATCHES / "merged.patch"
    if merged.is_file() and already_applied(merged):
        record_applied(ids, wave_patch_names(tasks))
        return True
    problems = []
    for task in tasks:
        pf = PATCHES / f"{task}.patch"
        if not pf.is_file():
            problems.append(f"missing patch for {task}: {rel(pf)}")
        elif not already_applied(pf):
            problems.append(f"{task}.patch is not applied (run git apply --recount {rel(pf)})")
    if problems:
        print("Cannot finish this wave:")
        for problem in problems:
            print("  - " + problem)
        if merged.is_file():
            print(f"  Or apply the integrator patch: git apply --recount {rel(merged)}")
        return False
    record_applied(ids, wave_patch_names(tasks))
    return True


# ---- patch validation -------------------------------------------------------

GIT_CONFIG_NAMES = {".gitignore", ".gitattributes", ".gitmodules"}


def hard_denied(path):
    """Paths no AI patch may ever change: AI_CONTEXT/ai.py, AI_CONTEXT/test_ai.py, AI_CONTEXT/prompts/,
    .git directories, the root .github and git config files (.gitignore, .gitattributes, .gitmodules).
    Compared case-insensitively: on case-insensitive file systems `Ai.py` is the same file as `ai.py`."""
    parts = tuple(x.casefold() for x in Path(path).parts)
    if not parts:
        return False
    if parts[0] == ".github" or ".git" in parts:
        return True
    if parts[0] == "ai_context" and len(parts) > 1 and parts[1] in ("ai.py", "test_ai.py", "prompts"):
        return True
    return parts[-1] in GIT_CONFIG_NAMES


def patch_sections(pf, target):
    """Patch sections (diff --git / plain unified headers) whose header lines name target."""
    text = pf.read_text(encoding="utf-8", errors="replace")
    parts = re.split(r"(?m)^(?=diff --git |--- (?:a/|\./)|--- /dev/null)", text)
    return [p for p in parts if p.strip() and any(target in ln for ln in p.splitlines()[:3])]


def confirm_test_cmd_change(pf, label, problems):
    """A patch that changes AI_CONTEXT/test.cmd must be shown to and confirmed by the user."""
    st = load_state()
    h = sha256_file(pf)
    if (st.get("approved") or {}).get(pf.name) == h:
        return  # this exact patch version was already approved
    print(f"\n{label} changes {TEST_CMD}. The changed section(s):")
    secs = patch_sections(pf, TEST_CMD)
    text = "\n".join(secs) if secs else pf.read_text(encoding="utf-8", errors="replace")
    lines = text.splitlines()
    print("\n".join(lines[:60]) + ("\n... (truncated)" if len(lines) > 60 else ""))
    if not sys.stdin.isatty():
        problems.append(f"{label} changes {TEST_CMD} and needs your confirmation; "
                        f"re-run in an interactive terminal (or review the file by hand)")
        return
    if input(f"Accept this change to {TEST_CMD}? [y/N] ").strip().lower() not in {"y", "yes"}:
        problems.append(f"{label} changes {TEST_CMD}: not approved")
        return
    st.setdefault("approved", {})[pf.name] = h
    save_state(st)


def allowed_for_task(v):
    return set(v["files"]) | {f"AI_CONTEXT/summaries/{v['id']}.txt"}


def allowed_for_merged(tasks):
    out = set()
    for v in tasks.values():
        out |= allowed_for_task(v)
    return out


def summarize_name():
    n = len(list(SUMS.glob(f"T{counter()}-s*.txt"))) + 1
    return f"AI_CONTEXT/summaries/T{counter()}-s{n}.txt"


def fix_summaries_name(mx):
    n = len(list(SUMS.glob(f"T{mx}-fix*.txt"))) + 1
    return f"AI_CONTEXT/summaries/T{mx}-fix{n}.txt"


def start_allowed(i):
    out = {f"AI_CONTEXT/summaries/T0-{i}.txt"}
    if i == 1:  # start-1 also creates PROJECT.md and test.cmd
        out |= {"AI_CONTEXT/PROJECT.md", TEST_CMD}
    return out


def allowed_for_patch(pf, tasks):
    """The allowed path set for one patch file; a sidecar written by pack_fix wins."""
    name = pf.name
    if ALLOWED_FILE.exists():
        try:
            sidecar = json.loads(ALLOWED_FILE.read_text(encoding="utf-8"))
            if name in sidecar:
                return set(sidecar[name])
        except Exception:
            pass
    if name == "merged.patch":
        return allowed_for_merged(tasks) | {TEST_CMD}
    if name == "fix.patch":
        try:
            items, _ = read_plan()
            wave = min(i["wave"] for i in items)
            mx = max(int(i["id"][1:]) for i in items if i["wave"] == wave)
            return {TEST_CMD, fix_summaries_name(mx)}
        except SystemExit:
            return {TEST_CMD}
    m = re.fullmatch(r"start-(\d+)\.patch", name)
    if m:
        return start_allowed(int(m.group(1)))
    if name == "summarize.patch":
        return {summarize_name()}
    m = re.fullmatch(r"(T\d+)\.patch", name)
    if m and m.group(1) in tasks:
        return allowed_for_task(tasks[m.group(1)])
    return None


def validate_patch_file(pf, allowed, label):
    """Validate one patch: parseable by git apply, only allowed paths, no hard-denied
    paths, no renames/copies or non-regular new files, user confirmation for
    AI_CONTEXT/test.cmd, applies cleanly when unapplied."""
    problems = []
    if not pf.is_file():
        return problems
    text = pf.read_text(encoding="utf-8", errors="replace")
    paths = patch_paths(pf)
    if paths is None:
        r = subprocess.run(["git", "apply", "--check", "--recount", str(pf)], cwd=ROOT,
                           capture_output=True, text=True)
        problems.append(f"{label}: git apply cannot read the patch: "
                        + ((r.stderr or r.stdout).strip().splitlines() or ["?"])[0])
        return problems
    if not paths:
        problems.append(f"{label} contains no file changes")
    m = RENAME_COPY.search(text)
    if m:
        problems.append(f"{label} uses a {m.group(1)} section: renames and copies are not supported; "
                        "output a delete section and a new-file section instead")
    m = BAD_MODE.search(text)
    if m:
        problems.append(f"{label} sets a non-regular file mode ({m.group(0).strip()}): "
                        "patches may create only regular files (modes 100644 and 100755)")
    denied = sorted(p for p in paths if hard_denied(p))
    if denied:
        problems.append(f"{label} changes files it must never change: {', '.join(denied)} "
                        f"(AI_CONTEXT/ai.py, AI_CONTEXT/prompts/ and git config files are off limits for AI patches)")
    if allowed is not None:
        extra = sorted(set(paths) - set(allowed) - set(denied))
        if extra:
            problems.append(f"{label} changes files outside its allowed set: {', '.join(extra)}")
    if TEST_CMD in paths:
        confirm_test_cmd_change(pf, label, problems)
    status, res = patch_status(pf)
    if status == "conflict":
        problems.append(f"{label} does not apply: "
                        + ((res.stderr or res.stdout).strip().splitlines() or ["?"])[0])
    return problems


def validate_patches(tasks):
    problems = []
    for t in sorted(tasks):
        pf = PATCHES / f"{t}.patch"
        if not pf.exists():
            continue
        problems += validate_patch_file(pf, allowed_for_task(tasks[t]), f"{t}.patch")
    return problems


# ---- packing ----------------------------------------------------------------

def _candidate_files():
    try:
        r = subprocess.run(["git", "ls-files", "-co", "--exclude-standard"], cwd=ROOT,
                           capture_output=True, text=True, check=True)
        paths = [p for p in r.stdout.split("\n") if p]
    except Exception:
        paths = []
        for d, ds, fs in os.walk(ROOT):
            ds[:] = [x for x in ds if x not in SKIP]
            paths += [rel(Path(d) / f) for f in fs]
    return sorted(set(paths))


def scan_project():
    """Files that are packed and indexed, plus {path: reason} for the skipped ones
    (too large for the archives or not UTF-8 text). The skipped files must still be
    visible: INDEX.md lists them so the AI can ask for them by path."""
    res, skipped = [], {}
    for p in _candidate_files():
        fp, parts = ROOT / p, Path(p).parts
        if parts[0] == "AI_CONTEXT" or p in SKIP_FILES or any(x in SKIP for x in parts) or not fp.is_file():
            continue
        size = fp.stat().st_size
        if size > MAX_BYTES:
            skipped[p] = f"too large ({max(1, size // 1024)} KB)"
            continue
        try:
            fp.read_text(encoding="utf-8")
        except Exception:
            skipped[p] = "not UTF-8 text"
            continue
        res.append(p)
    return res, skipped


def project_files():
    return scan_project()[0]


def num_key(f):
    ints = tuple(int(x) for x in re.findall(r"\d+", f.name))
    return (ints, bool(ints) and f.name != f"T{ints[0]}.txt", f.name)


def load_sums():
    d = {}
    if SUMS.is_dir():
        for f in sorted(SUMS.glob("*.txt"), key=num_key):
            for line in f.read_text(encoding="utf-8").splitlines():
                if " | " in line:
                    p, s = line.split(" | ", 1)
                    d[p.strip()] = s.strip()
    return d


def cmd_index():
    files, skipped = scan_project()
    sums, lines, missing = load_sums(), ["# INDEX (generated by AI_CONTEXT/ai.py; path | lines and KB | summary)", ""], []
    for p in files:
        n = len((ROOT / p).read_text(encoding="utf-8").splitlines())
        kb = max(1, round((ROOT / p).stat().st_size / 1024))
        s = sums.get(p)
        if not s:
            s = "(no summary)"; missing.append(p)
        lines.append(f"{p} | {n}L {kb}K | {s}")
    if skipped:
        lines.append("")
        lines.append("# Not packed: too large or not UTF-8. Ask for these by path if needed.")
        for p in sorted(skipped):
            kb = max(1, round((ROOT / p).stat().st_size / 1024))
            lines.append(f"{p} | {kb}K | {skipped[p]}")
    CTX.mkdir(exist_ok=True)
    (CTX / "INDEX.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    return missing


CHANGE_NOTE = re.compile(r"^(new|added|updated|fixed|synced|locked|declares)\b|unchanged|\bnow\b|appended|\bremoved\b",
                         re.I)


def lint_summaries():
    sums = load_sums()
    return [p for p in project_files() if p in sums and CHANGE_NOTE.search(sums[p])]


def counter():
    return int(COUNTER.read_text().strip()) if COUNTER.exists() else 0


def _paths(part, key):
    fm = re.search(rf"(?m)^{key}:[ \t]*(.*)$", part)
    out, new = [], []
    for f in (fm.group(1).split(",") if fm else []):
        is_new = "(new)" in f
        f = re.sub(r"\(new\)", "", f).strip()
        if f and f != "-":
            out.append(f)
            if is_new:
                new.append(f)
    return out, new


def read_plan():
    """TASKS.md = '# Wave N' sections of '## T<id> title' tasks, then '## Backlog'. No wave heading = wave 1."""
    text = TASKS.read_text(encoding="utf-8")
    items, backlog, wave = [], "", 1
    for part in re.split(r"(?m)^(?=# Wave \d+|## T\d+|## Backlog)", text):
        m = re.match(r"# Wave (\d+)", part)
        if m:
            wave = int(m.group(1))
            continue
        m = re.match(r"## (T\d+)[ \t]*(.*)", part)
        if m:
            files, new = _paths(part, "Files")
            read, _ = _paths(part, "Read")
            cm = re.search(r"(?m)^Check:[ \t]*(.*)$", part)
            check = cm.group(1).strip() if cm and cm.group(1).strip() != "-" else ""
            items.append({"id": m.group(1), "title": m.group(2).strip(), "text": part.strip() + "\n",
                          "files": files, "read": read, "new": new, "wave": wave, "check": check})
        elif re.match(r"## Backlog", part):
            backlog = part.strip()
    if not items:
        sys.exit("AI_CONTEXT/TASKS.md has no '## T<number> title' sections")
    return items, backlog


def parse_tasks():
    """Tasks of the current wave (the first wave that is not finished)."""
    items, _ = read_plan()
    w = min(i["wave"] for i in items)
    return {i["id"]: i for i in items if i["wave"] == w}


def print_overview():
    items, _ = read_plan()
    waves = sorted({i["wave"] for i in items})
    parts = []
    for k, w in enumerate(waves):
        ids = ", ".join(i["id"] for i in items if i["wave"] == w)
        parts.append(("NOW " if k == 0 else "later ") + f"wave {w} of {waves[-1]}: {ids}"
                     + (" (parallel)" if sum(1 for i in items if i["wave"] == w) > 1 else ""))
    print("Plan: " + "; ".join(parts))


def wave_text(tasks):
    return "".join(v["text"] + "\n" for v in tasks.values())


def make_zip(name, role, files=(), meta="", extra=None, patches=False, patch_list=(), index_text=None):
    OUT.mkdir(exist_ok=True)
    zp = OUT / f"{name}.zip"
    with zipfile.ZipFile(zp, "w", zipfile.ZIP_DEFLATED) as z:
        for f in ("README.md", "PROJECT.md", "INDEX.md", "BACKLOG.md", "test.cmd"):
            if f == "INDEX.md" and index_text is not None:
                z.writestr("AI_CONTEXT/INDEX.md", index_text)
            elif (CTX / f).exists():
                z.write(CTX / f, f"AI_CONTEXT/{f}")
        if LOG.exists():
            tail = "\n".join(LOG.read_text(encoding="utf-8").splitlines()[-LOG_TAIL:]) + "\n"
            z.writestr("AI_CONTEXT/LOG.md", tail)
        z.write(CTX / "prompts" / f"{role}.md", "PROMPT.md")
        z.writestr("META.md", meta)
        for f in files:
            if (ROOT / f).is_file():
                z.write(ROOT / f, f)
        for arc, text in (extra or {}).items():
            z.writestr(arc, text)
        if patches:
            for pf in sorted(PATCHES.glob("T*.patch"), key=num_key):
                z.write(pf, f"AI_CONTEXT/patches/{pf.name}")
        for pf, arc in patch_list:
            z.write(pf, arc)
    print(f"  created {rel(zp)} ({zp.stat().st_size // 1024} KB)")


def do_check(pf):
    r = subprocess.run(["git", "apply", "--check", "--recount", str(pf)], cwd=ROOT,
                       capture_output=True, text=True)
    ok = r.returncode == 0
    print(f"  {rel(pf)}: {'applies cleanly' if ok else 'DOES NOT APPLY'}")
    if not ok:
        print("  " + (r.stderr or r.stdout).strip().replace("\n", "\n  "))
    return ok


def patch_status(pf):
    """Classify a patch against the current worktree: applied | applicable | conflict.

    Returns (status, result): result is the git apply run that decided it (the
    forward check when the patch is not applied), so callers can reuse its
    output instead of running the same check again.

    Exact forward/reverse --check only: a match that needs --ignore-whitespace is a
    conflict, because whitespace is significant (Python, Makefile) and "applied" must be true.
    """
    def run(args):
        return subprocess.run(
            ["git", "apply", "--check", "--recount"] + args + [str(pf)],
            cwd=ROOT, capture_output=True, text=True
        )

    rev = run(["--reverse"])
    if rev.returncode == 0:
        return "applied", rev
    fwd = run([])
    if fwd.returncode == 0:
        return "applicable", fwd
    return "conflict", fwd


def already_applied(pf):
    return patch_status(pf)[0] == "applied"


def show_apply(pfs):
    print("Patch status:")
    all_applied = True
    for p in pfs:
        st, _ = patch_status(p)
        if st == "applied":
            print(f"  {rel(p)}: already applied")
        elif st == "applicable":
            print(f"  apply: git apply --recount {rel(p)}")
            all_applied = False
        else:
            print(f"  {rel(p)}: conflict (neither applies nor reverses cleanly)")
            all_applied = False
    if all_applied:
        print("All patches are already applied.")
        return True
    print("Apply only patches marked 'apply', then run next.")
    return False


def chunk_project_files():
    chunks, size = [[]], 0
    for p in project_files():
        sz = (ROOT / p).stat().st_size
        if chunks[-1] and size + sz > CHUNK_KB * 1024:
            chunks.append([]); size = 0
        chunks[-1].append(p); size += sz
    return chunks


def pack_start():
    cmd_index()
    chunks = chunk_project_files()
    print(f"PROJECT.md does not exist yet. Initialization, {len(chunks)} archive(s):")
    for i, ch in enumerate(chunks, 1):
        meta = (f"Part {i} of {len(chunks)}\nOutput patch file: start-{i}.patch\n"
                f"Summaries file to create: AI_CONTEXT/summaries/T0-{i}.txt\n")
        if len(chunks) > 1 and i == 1:
            meta += (f"Note: this archive holds only part 1 of {len(chunks)} of the project's files "
                     "(INDEX.md still lists every file). The other parts are summarized by separate chats "
                     "into AI_CONTEXT/summaries/T0-<n>.txt. If anything essential (purpose, goals, stack, "
                     "run/test/build) may live in those parts, ask the user before you finalize PROJECT.md.\n")
        make_zip(f"start-{i}", "start" if i == 1 else "summarize", ch, meta)
    print("Upload each zip to a separate chat, message: Follow PROMPT.md.")
    print("Answer its questions. Save each patch as AI_CONTEXT/patches/start-<n>.patch, then run next.")


def pack_summarize(missing):
    print(f"{len(missing)} file(s) have no summary:")
    meta = f"Output patch file: summarize.patch\nSummaries file to create: {summarize_name()}\n"
    make_zip("summarize", "summarize", missing, meta)
    print("Upload the zip, message: Follow PROMPT.md. Save the patch as AI_CONTEXT/patches/summarize.patch, then run next.")


def pack_plan():
    meta = (f"Next task id: T{counter() + 1}\nTask budget: {BUDGET_KB} KB of Files plus Read per task (sizes are in INDEX.md); at most {MAX_FILES} Files per task\n"
            f"Planning horizon: at most {MAX_WAVES} waves, {MAX_PER_WAVE} tasks per wave, {MAX_TASKS} tasks in total\n")
    print("Planning:")
    make_zip("plan", "plan", (), meta)
    print("Upload the zip, message: Follow PROMPT.md. Answer its questions. Save the plan as AI_CONTEXT/TASKS.md, then run next.")


def worker_index(ctx):
    keep, out = set(ctx), []
    for line in (CTX / "INDEX.md").read_text(encoding="utf-8").splitlines():
        if not line.strip() or line.startswith("#"):
            out.append(line)
            continue
        out.append(line if line.split(" | ")[0] in keep else " | ".join(line.split(" | ")[:2]))
    out.insert(1, "# Rows without a summary are files that are NOT in this archive (name them if you need them).")
    return "\n".join(out) + "\n"


def pack_tasks(tasks, pending):
    print_overview()
    print(f"{len(pending)} task(s) of the current wave" + (", each in a separate chat (can run in parallel):" if len(pending) > 1 else ":"))
    for t in pending:
        meta = (f"Task id: {t}\nOutput patch file: {t}.patch\n"
                f"Summaries file to create: AI_CONTEXT/summaries/{t}.txt\n")
        ctx = list(dict.fromkeys(tasks[t]["files"] + tasks[t]["read"]))
        for f in ctx:
            if not (ROOT / f).is_file() and f not in tasks[t]["new"]:
                print(f"    WARNING: {f} does not exist (the plan may be stale; see: python AI_CONTEXT/ai.py replan)")
        for f in tasks[t]["new"]:
            if (ROOT / f).is_file():
                print(f"    WARNING: {f} is marked (new) but already exists (stale plan? python AI_CONTEXT/ai.py replan)")
        make_zip(t, "work", ctx, meta, {"TASK.md": tasks[t]["text"]}, index_text=worker_index(ctx))
        kb = sum((ROOT / f).stat().st_size for f in ctx if (ROOT / f).is_file()) // 1024
        big = f"  [LARGE: {kb} KB, budget {BUDGET_KB}; consider splitting or trimming Read]" if kb > BUDGET_KB else f"  [{kb} KB]"
        print(f"    {t}: {tasks[t]['title']}{big}  ->  save patch as AI_CONTEXT/patches/{t}.patch")
    print("Message for each: Follow PROMPT.md. Then run next.")


def auto_merge(tasks):
    """Disjoint task patches need no integrator: concatenate and verify with git apply --check."""
    seen = {}
    for t in tasks:
        pp = patch_paths(PATCHES / f"{t}.patch")
        if pp is None:
            return f"{t}.patch cannot be read by git apply"
        for f in pp:
            if f in seen:
                return f"{f} is changed by both {seen[f]} and {t}"
            seen[f] = t
    ids = sorted(tasks, key=lambda x: int(x[1:]))
    text = "".join((PATCHES / f"{t}.patch").read_text(encoding="utf-8").rstrip("\n") + "\n" for t in ids)
    mp = PATCHES / "merged.patch"
    mp.write_text(text, encoding="utf-8")
    r = subprocess.run(["git", "apply", "--check", "--recount", str(mp)], cwd=ROOT, capture_output=True, text=True)
    if r.returncode != 0:
        mp.unlink()
        return "concatenated patch does not apply: " + (r.stderr or r.stdout).strip().splitlines()[0]
    print("Task patches touch different files: merged by the script, no integrator chat needed.")
    return None


def pack_merge(tasks):
    files = sorted({f for t in tasks.values() for f in t["files"]})
    meta = "Output patch file: merged.patch\n"
    print("All task patches of the wave are ready. Integration:")
    make_zip("merge", "merge", files, meta, {"TASKS.md": wave_text(tasks)}, patches=True)
    print("Upload the zip to a new chat, message: Follow PROMPT.md. Save the patch as AI_CONTEXT/patches/merged.patch, then run next.")


def validate_plan():
    """Returns (errors, warnings) for AI_CONTEXT/TASKS.md."""
    items, _ = read_plan()
    errors, warns = [], []
    ids = [i["id"] for i in items]
    for d in {x for x in ids if ids.count(x) > 1}:
        errors.append(f"task id {d} appears more than once")
    waves = sorted({i["wave"] for i in items})
    if len(waves) > MAX_WAVES or len(items) > MAX_TASKS:
        warns.append(f"plan is long ({len(waves)} waves, {len(items)} tasks; limits {MAX_WAVES}/{MAX_TASKS}): it may go stale")
    created = set()
    for k, w in enumerate(waves):
        cur = [i for i in items if i["wave"] == w]
        if len(cur) > MAX_PER_WAVE:
            warns.append(f"wave {w} has {len(cur)} tasks (limit {MAX_PER_WAVE})")
        for i in cur:
            if not i["files"]:
                errors.append(f"{i['id']} has no Files")
            if not re.search(r"(?m)^Do:", i["text"]):
                errors.append(f"{i['id']} has no Do")
            if len(i["files"]) > MAX_FILES:
                warns.append(f"{i['id']} changes {len(i['files'])} files (limit {MAX_FILES}): split it into smaller tasks")
            if len(i["text"].splitlines()) > 12:
                warns.append(f"{i['id']} is long ({len(i['text'].splitlines())} lines): split it into smaller tasks")
            for f in i["files"] + i["read"]:
                fp = Path(f)
                if fp.is_absolute() or ".." in fp.parts:
                    errors.append(f"{i['id']} lists unsafe path {f}")
                if f.startswith("AI_CONTEXT/"):
                    errors.append(f"{i['id']} lists {f}: AI_CONTEXT files are not task files")
            for f in i["files"] + i["read"]:
                if f.startswith("AI_CONTEXT/"):
                    continue
                if not (ROOT / f).is_file() and f not in created and f not in i["new"]:
                    errors.append(f"{i['id']} uses {f}, which does not exist and is not created by an earlier wave")
            if k == 0:
                for f in i["new"]:
                    if (ROOT / f).is_file():
                        errors.append(f"{i['id']} marks {f} as (new) but it already exists")
            kb = sum((ROOT / f).stat().st_size for f in set(i["files"] + i["read"]) if (ROOT / f).is_file()) // 1024
            if kb > BUDGET_KB:
                warns.append(f"{i['id']} needs {kb} KB of Files+Read (budget {BUDGET_KB})")
        for a in range(len(cur)):
            for b in range(len(cur)):
                if a == b:
                    continue
                x, y = cur[a], cur[b]
                if a < b:
                    for f in set(x["files"]) & set(y["files"]):
                        errors.append(f"{x['id']} and {y['id']} (wave {w}) both change {f}: not parallel")
                for f in set(x["read"]) & set(y["files"]):
                    errors.append(f"{x['id']} reads {f}, which {y['id']} changes in the same wave: put {x['id']} in a later wave")
        for i in cur:
            created |= set(i["new"])
    return errors, warns


def cmd_next():
    PATCHES.mkdir(parents=True, exist_ok=True)
    waves_done = len([d for d in HIST.iterdir() if d.is_dir()]) if HIST.is_dir() else 0
    if waves_done and waves_done % 5 == 0 and not TASKS.exists():
        print(f"{waves_done} waves archived: consider an audit (python AI_CONTEXT/ai.py audit).")
    cmd_index()
    left = []
    for p in sorted(PATCHES.glob("start-*.patch")):
        i = re.search(r"start-(\d+)", p.name).group(1)
        if (SUMS / f"T0-{i}.txt").exists():
            p.unlink()
        else:
            left.append(p)
    if left:
        problems = []
        for p in left:
            i = int(re.search(r"start-(\d+)", p.name).group(1))
            problems += validate_patch_file(p, start_allowed(i), p.name)
        if problems:
            print("Problems with initialization patches:")
            for q in problems:
                print("  -", q)
            print("Send these lines to that chat and ask for a corrected patch, then run next.")
            return
        return show_apply(left)
    if not PROJECT.exists():
        return pack_start()
    missing = cmd_index()
    sp = PATCHES / "summarize.patch"
    if missing:
        if sp.exists():
            problems = validate_patch_file(sp, allowed_for_patch(sp, {}), "summarize.patch")
            if problems:
                print("Problems with summarize.patch:")
                for q in problems:
                    print("  -", q)
                print("Send these lines to the summarizer chat and ask for a corrected patch, then run next.")
                return
            return show_apply([sp])
        return pack_summarize(missing)
    if sp.exists():
        sp.unlink()
    if not TASKS.exists():
        return pack_plan()
    errors, warns = validate_plan()
    for w in warns:
        print("warning:", w)
    if errors:
        print("The plan in AI_CONTEXT/TASKS.md has problems:")
        for e in errors:
            print("  -", e)
        print("Send these lines to the planner chat and ask for a corrected TASKS.md (or fix the file by hand), then run next.")
        return
    tasks = parse_tasks()
    fp = PATCHES / "fix.patch"
    if fp.exists():
        problems = validate_patch_file(fp, allowed_for_patch(fp, tasks), "fix.patch")
        if problems:
            print("Problems with fix.patch:")
            for q in problems:
                print("  -", q)
            print("Send the problem and the patch back to the fixer chat, then run next.")
            return
    problems = validate_patches(tasks)
    if problems:
        print("Problems with saved patches:")
        for q in problems:
            print("  -", q)
        print("Send the problem and the patch back to that task's chat. If the extra file is intended, add it to the task's Files line in TASKS.md.")
        return
    pending = [t for t in tasks if not (PATCHES / f"{t}.patch").exists()]
    if pending:
        return pack_tasks(tasks, pending)
    if len(tasks) == 1:
        final = PATCHES / f"{next(iter(tasks))}.patch"
    else:
        final = PATCHES / "merged.patch"
        if not final.exists():
            why = auto_merge(tasks)
            if why:
                print(f"Automatic merge not possible ({why}).")
                return pack_merge(tasks)
    problems = validate_patch_file(final, allowed_for_patch(final, tasks), rel(final))
    if problems:
        print(f"Problems with {rel(final)}:")
        for q in problems:
            print("  -", q)
        print("Send the problem and the patch back to the chat that produced it, then run next.")
        return
    if show_apply([final]):
        print("Recommended: python AI_CONTEXT/ai.py integrate")
        print("This applies the wave patch, runs checks, and automatically rolls it back if checks fail.")
        print("After success: python AI_CONTEXT/ai.py done")


def cmd_status():
    """Short overview: archived waves, plan state, patch states. Builds no archives."""
    dirs = sorted((d for d in HIST.iterdir() if d.is_dir()), key=num_key) if HIST.is_dir() else []
    print(f"Archived waves: {len(dirs)}" + (f" (last: {dirs[-1].name})" if dirs else ""))
    if not PROJECT.exists():
        print("Not initialized: no AI_CONTEXT/PROJECT.md. Run python AI_CONTEXT/ai.py next.")
        return
    notes = []
    if (CTX / "INTEGRATION_FAILURE.txt").is_file():
        notes.append("an integration failed and was rolled back (AI_CONTEXT/INTEGRATION_FAILURE.txt)")
    if (PATCHES / "fix.patch").is_file():
        notes.append("fix.patch is waiting in AI_CONTEXT/patches/")
    if notes:
        print("; ".join(notes))
    st = load_state()
    if st.get("tasks"):
        print(f"Recorded: wave {'/'.join(st['tasks'])} verified as applied, "
              + ("checks passed" if st.get("checks") else "checks not recorded yet") + ".")
    if TASKS.exists():
        try:
            errors, warns = validate_plan()
            print_overview()
            for e in errors:
                print("  plan problem:", e)
            for w in warns:
                print("  plan warning:", w)
            tasks = parse_tasks()
            for t in sorted(tasks, key=lambda x: int(x[1:])):
                pf = PATCHES / f"{t}.patch"
                stt = "no patch yet" if not pf.is_file() else patch_status(pf)[0]
                print(f"  {t} {tasks[t]['title']}: {stt}"
                      + (f"; Check: {tasks[t]['check']}" if tasks[t]["check"] else ""))
        except SystemExit:
            print("AI_CONTEXT/TASKS.md cannot be parsed; run python AI_CONTEXT/ai.py next.")
    else:
        bl = BACKLOG.read_text(encoding="utf-8") if BACKLOG.exists() else ""
        n = len([ln for ln in bl.splitlines() if ln.strip()])
        print("No active plan" + (f"; BACKLOG.md holds {n} line(s)." if n else "."))
    missing = cmd_index()
    if missing:
        print(f"{len(missing)} file(s) without a summary; python AI_CONTEXT/ai.py next will pack them for a summarizer chat.")
    for p in lint_summaries():
        print(f"  summary of {p} reads like a change note")


def pack_fix(failures, replace=False):
    """Build _packs/fix.zip from check failures.

    replace=False: the wave is applied; the reply is fix.patch on top of it.
    replace=True:  the wave patch failed integration and was rolled back; the reply
                   REPLACES the failed merged.patch (base = pre-wave state).
    """
    tasks = parse_tasks()
    pfiles = set(project_files())
    alltext = "\n".join(f["output"] for f in failures).replace("\\", "/").replace(ROOT.as_posix() + "/", "")
    mentioned = sorted({t for t in re.findall(r"[A-Za-z0-9_./+-]+", alltext) if t in pfiles})
    ids = sorted(tasks, key=lambda x: int(x[1:]))
    changed = {}
    for t in ids:
        pf = PATCHES / f"{t}.patch"
        pp = patch_paths(pf) if pf.exists() else None
        changed[t] = set(pp) if pp else set(tasks[t]["files"])
    suspects = {f: [t for t in ids if f in changed[t]] for f in mentioned}
    owners = sorted({f["task"] for f in failures if f["task"]}, key=lambda x: int(x[1:]))
    sus_tasks = sorted({t for ts in suspects.values() for t in ts} | set(owners), key=lambda x: int(x[1:]))
    cycle = sorted({f for t in tasks.values() for f in t["files"] if (ROOT / f).is_file()})
    owner_files = sorted({f for t in owners for f in tasks[t]["files"] if (ROOT / f).is_file()})
    kb = lambda fl: sum((ROOT / f).stat().st_size for f in fl) // 1024
    files = set(mentioned)
    if kb(cycle) <= BUDGET_KB:
        files |= set(cycle)
    elif owner_files and kb(owner_files) <= BUDGET_KB:
        files |= set(owner_files)
    files = sorted(files)
    omitted = [f for f in cycle if f not in files]
    mx = int(ids[-1][1:])
    sums_name = fix_summaries_name(mx)
    if replace:
        meta = ("Task: fix the integration failure of the current wave patch: checks failed and the patch was rolled back\n"
                + "".join(f"Failed: {f['label']}: {f['cmd']} (exit {f['rc']})\n" for f in failures)
                + "Details in TEST_OUTPUT.txt. The base files in this archive are the state BEFORE the wave:\n"
                "the wave patches are NOT applied. Output patch file: merged.patch — it REPLACES the failed\n"
                "patch (the user saves it over AI_CONTEXT/patches/merged.patch): your ONE patch must contain\n"
                "ALL changes of the wave's task patches plus the fixes for the failures (merge them like the\n"
                "Integrator role does). Do not apply the failed patch yourself and do not create fix.patch:\n"
                "python AI_CONTEXT/ai.py integrate applies your single patch.\n"
                "A 'check Tn' is the acceptance command of task Tn; fix the code, change the check only if it is wrong.\n"
                + "Files named in the output and the tasks that changed them: "
                + ("; ".join(f"{f} <- {', '.join(ts) or 'no task of this cycle'}" for f, ts in suspects.items()) or "none found")
                + (f"\nFiles changed in this cycle but not included (too large, ask for them by path if needed): {', '.join(omitted)}" if omitted else "")
                + f"\nSummaries file (only if the role of a file changed): {sums_name}\n")
    else:
        meta = (f"Task: fix failures found after applying the patches of this cycle ({', '.join(ids)})\n"
                + "".join(f"Failed: {f['label']}: {f['cmd']} (exit {f['rc']})\n" for f in failures)
                + "Details in TEST_OUTPUT.txt. A 'check Tn' is the acceptance command of task Tn; fix the code, change the check only if it is wrong.\n"
                + "Files named in the output and the tasks that changed them: "
                + ("; ".join(f"{f} <- {', '.join(ts) or 'no task of this cycle'}" for f, ts in suspects.items()) or "none found")
                + (f"\nFiles changed in this cycle but not included (too large, ask for them by path if needed): {', '.join(omitted)}" if omitted else "")
                + "\nOutput patch file: fix.patch (against the current state: the cycle's patches are already applied)\n"
                + f"Summaries file (only if the role of a file changed): {sums_name}\n")
    plist = []
    if replace and (PATCHES / "merged.patch").exists():
        plist.append((PATCHES / "merged.patch", "AI_CONTEXT/patches/merged.patch"))
    for t in (sus_tasks or ids):
        pf = PATCHES / f"{t}.patch"
        if pf.exists():
            plist.append((pf, f"AI_CONTEXT/patches/{t}.patch"))
    if not plist and (PATCHES / "merged.patch").exists():
        plist.append((PATCHES / "merged.patch", "AI_CONTEXT/patches/merged.patch"))
    if (PATCHES / "fix.patch").exists():
        plist.append((PATCHES / "fix.patch", "AI_CONTEXT/patches/previous-fix.patch"))
    text = "".join(f"$ {f['cmd']}   [{f['label']}, exit {f['rc']}]\n" + "\n".join(f["output"].splitlines()[-200:]) + "\n\n"
                   for f in failures)
    print("Fix archive:")
    for f, ts in suspects.items():
        print(f"  {f}  <- {', '.join(ts) if ts else 'not changed by this cycle'}")
    for o in owners:
        print(f"  check of {o} failed")
    make_zip("fix", "fix", files, meta, {"TEST_OUTPUT.txt": text, "TASKS.md": wave_text(tasks)}, patch_list=plist)
    allowed = set(files) | {TEST_CMD, sums_name}
    if replace:
        allowed |= allowed_for_merged(tasks)
        sidecar = {"merged.patch": sorted(allowed)}
    else:
        sidecar = {"fix.patch": sorted(allowed)}
    ALLOWED_FILE.write_text(json.dumps(sidecar, indent=1, sort_keys=True) + "\n", encoding="utf-8")
    if kb(files) > BUDGET_KB:
        print(f"  [LARGE: {kb(files)} KB of files]")
    if replace:
        print("Upload _packs/fix.zip to a new chat, message: Follow PROMPT.md.")
        print("Save its patch as AI_CONTEXT/patches/merged.patch (it REPLACES the failed patch), then run:")
        print("python AI_CONTEXT/ai.py integrate")
    else:
        print("Upload _packs/fix.zip to a new chat, message: Follow PROMPT.md. Save the patch as AI_CONTEXT/patches/fix.patch,")
        print("apply it (git apply --recount AI_CONTEXT/patches/fix.patch), then run: python AI_CONTEXT/ai.py done")


def run_checks(tasks):
    """AI_CONTEXT/test.cmd (one command per non-empty line, stop at the first failure)
    plus the Check: command of every task of the wave. Returns the failures."""
    jobs = []
    tc = CTX / "test.cmd"
    if tc.exists():
        for line in tc.read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if line and not line.startswith("#"):
                jobs.append(("tests", line, None))
    jobs += [(f"check {t}", v["check"], t) for t, v in tasks.items() if v["check"]]
    if not jobs:
        print("No AI_CONTEXT/test.cmd and no Check: lines: nothing to run.")
    failures = []
    results = {}  # normalized command -> (rc, output): an identical command runs once per pass
    norm = lambda c: " ".join(c.split())
    stop_tests = False
    for label, cmd, t in jobs:
        if t is None and stop_tests:
            print(f"Not running {label}: stopped after an earlier test failure: {cmd}")
            continue
        key = norm(cmd)
        if key in results:
            rc, out = results[key]
            print(f"Skipping {label}: same command already ran ({'passed' if rc == 0 else 'FAILED'}): {cmd}")
        else:
            print(f"Running {label}: {cmd}")
            try:
                rc, out = run_checked_command(cmd, label)
            except RuntimeError as e:
                rc, out = 126, str(e)
            results[key] = (rc, out)
            if rc == 0:
                print("  passed")
            else:
                print("  FAILED (exit %d):" % rc)
                print("    " + "\n    ".join(out.splitlines()[-15:]))
        if rc != 0:
            failures.append({"label": label, "cmd": cmd, "rc": rc, "output": out, "task": t})
            if t is None:
                stop_tests = True  # remaining test.cmd lines are not run
    return failures


def cmd_integrate():
    """Apply the current wave patch, run its checks, and roll it back on failure."""
    if not TASKS.exists():
        sys.exit("nothing to integrate (no AI_CONTEXT/TASKS.md)")
    tasks = parse_tasks()
    merged = PATCHES / "merged.patch"
    if merged.is_file():
        patch = merged
    elif len(tasks) == 1:
        patch = PATCHES / f"{next(iter(tasks))}.patch"
    else:
        sys.exit("merged.patch is missing; run python AI_CONTEXT/ai.py next first")

    problems = validate_patch_file(patch, allowed_for_patch(patch, tasks), rel(patch))
    if problems:
        print(f"Refusing to integrate; problems with {rel(patch)}:")
        for p in problems:
            print("  - " + p)
        sys.exit("nothing was changed")

    if already_applied(patch):
        record_applied(sorted(tasks), wave_patch_names(tasks))
        sys.exit(f"{rel(patch)} is already applied; run python AI_CONTEXT/ai.py done")

    check = subprocess.run(
        ["git", "apply", "--check", "--recount", str(patch)],
        cwd=ROOT, capture_output=True, text=True
    )
    if check.returncode:
        sys.exit("Integration pre-check failed; nothing was changed.\n" + (check.stderr or check.stdout).strip())

    applied = subprocess.run(
        ["git", "apply", "--recount", str(patch)],
        cwd=ROOT, capture_output=True, text=True
    )
    if applied.returncode:
        sys.exit("git apply failed; Git did not complete the patch application.\n" +
                 (applied.stderr or applied.stdout).strip())

    record_applied(sorted(tasks), wave_patch_names(tasks))
    print(f"Applied {rel(patch)}. Running wave checks...")
    failures = run_checks(tasks)
    if not failures:
        record_checks_passed()
        print("All checks passed.")
        print("Finish and archive with: python AI_CONTEXT/ai.py done")
        return

    # Preserve diagnostic output before attempting rollback.
    report = []
    for failure in failures:
        report.append(f"## {failure['label']} — exit {failure['rc']}\n")
        report.append(f"$ {failure['cmd']}\n")
        report.append(failure["output"] + "\n")
    report_text = "\n".join(report)
    (CTX / "INTEGRATION_FAILURE.txt").write_text(report_text, encoding="utf-8")

    reverse_check = subprocess.run(
        ["git", "apply", "--reverse", "--check", "--recount", str(patch)],
        cwd=ROOT, capture_output=True, text=True
    )
    if reverse_check.returncode:
        print("CHECKS FAILED, but automatic rollback pre-check also failed.")
        print("No reverse patch was attempted, to avoid overwriting subsequent edits.")
        print(f"Diagnostics: {rel(CTX / 'INTEGRATION_FAILURE.txt')}")
        print(f"Manual recovery: inspect `git diff` and {rel(patch)}.")
        sys.exit(1)

    rollback = subprocess.run(
        ["git", "apply", "--reverse", "--recount", str(patch)],
        cwd=ROOT, capture_output=True, text=True
    )
    if rollback.returncode:
        print("CHECKS FAILED and automatic rollback failed.")
        print("Do not continue until the worktree has been inspected.")
        print((rollback.stderr or rollback.stdout).strip())
        print(f"Diagnostics: {rel(CTX / 'INTEGRATION_FAILURE.txt')}")
        sys.exit(2)

    clear_state()  # the wave is not applied anymore; drop the recorded verification
    print("Checks failed. The integration patch has been automatically rolled back.")
    print(f"Diagnostics saved to: {rel(CTX / 'INTEGRATION_FAILURE.txt')}")
    pack_fix(failures, replace=True)
    sys.exit(1)


def cmd_done(skip_tests=False, commit=False):
    if not TASKS.exists():
        sys.exit("nothing to finish (no AI_CONTEXT/TASKS.md)")
    tasks = parse_tasks()
    if not verify_wave_applied(tasks):
        sys.exit(1)
    hashes = patch_hashes()
    st = load_state()
    checks_ok = bool(hashes) and st.get("tasks") == sorted(tasks) and (st.get("checks") or {}) == hashes
    if checks_ok:
        print("Checks already passed for exactly these patch hashes (recorded by integrate); skipping them.")
    else:
        if skip_tests:
            print("No integrate pass recorded for the current patch hashes; running the checks anyway.")
        failures = run_checks(tasks)
        if failures:
            print("Cycle not archived.")
            pack_fix(failures)
            print("(done skips the checks only after a passing integrate of exactly these patches)")
            sys.exit(1)

    patch_files = [PATCHES / n for n in wave_patch_names(tasks)]
    fp = PATCHES / "fix.patch"
    if fp.exists():
        problems = validate_patch_file(fp, allowed_for_patch(fp, tasks), "fix.patch")
        if problems:
            for p in problems:
                print("  - " + p)
            sys.exit("fix.patch is not acceptable; refusing to archive")
        patch_files.append(fp)
    changed_paths = git_paths_from_patches(patch_files)
    if not changed_paths:
        sys.exit("No changed paths found in wave patches; refusing to archive.")

    items, backlog = read_plan()
    wave = min(i["wave"] for i in items)
    cur = [i for i in items if i["wave"] == wave]
    rest = [i for i in items if i["wave"] != wave]
    ids = sorted(int(i["id"][1:]) for i in cur)
    dest = HIST / f"T{ids[0]}-T{ids[-1]}"
    if dest.exists():
        sys.exit(f"archive already exists: {rel(dest)}; refusing to overwrite it")
    dest.mkdir(parents=True, exist_ok=False)
    (dest / "TASKS.md").write_text("".join(i["text"] + "\n" for i in cur), encoding="utf-8")
    with LOG.open("a", encoding="utf-8") as f:
        for i in cur:
            f.write(f"{i['id']} {i['title']}" + (f" (files: {', '.join(i['files'])})" if i["files"] else "") + "\n")
    plan_finished = not rest
    if rest:
        out = []
        for wv in sorted({i["wave"] for i in rest}):
            out.append(f"# Wave {wv}\n")
            out += [i["text"] for i in rest if i["wave"] == wv]
        if backlog:
            out.append(backlog + "\n")
        TASKS.write_text("\n".join(out), encoding="utf-8")
    else:
        TASKS.unlink()
        body = re.sub(r"^## Backlog[ \t]*\n", "", backlog).strip()
        if body:
            BACKLOG.write_text(body + "\n", encoding="utf-8")
    COUNTER.write_text(str(max(counter(), ids[-1])), encoding="utf-8")
    cmd_index()
    clear_state()  # the wave is archived; the recorded verification no longer applies

    commit_failed = False
    if commit:
        msg = f"Wave {wave}: " + "; ".join(f"{i['id']} {i['title']}" for i in cur)
        book = [LOG, CTX / "INDEX.md", COUNTER, TASKS, dest]
        if plan_finished:
            book.append(BACKLOG)
        cand = []
        for p in book:
            rp = rel(p)
            if rp not in cand:
                cand.append(rp)
        tracked = set(subprocess.run(["git", "ls-files", "--", *cand], cwd=ROOT,
                                     capture_output=True, text=True).stdout.split())
        staged = sorted(set(changed_paths)
                        | {rp for rp in cand if (ROOT / rp).exists() or rp in tracked})
        r = subprocess.run(["git", "add", "--", *staged], cwd=ROOT, capture_output=True, text=True)
        if r.returncode == 0:
            r = subprocess.run(["git", "commit", "-m", msg], cwd=ROOT, capture_output=True, text=True)
        if r.returncode != 0:
            commit_failed = True
            print("git commit FAILED (wave archived; commit manually): " + (r.stderr or r.stdout).strip())
        else:
            print("Committed: " + ", ".join(staged))
    if commit_failed:
        kept = dest / "patches"
        kept.mkdir(exist_ok=True)
        for pf in PATCHES.glob("*.patch"):
            shutil.move(str(pf), str(kept / pf.name))
        print(f"Wave patches kept in {rel(kept)}; delete them after the manual commit.")
    else:
        for pf in PATCHES.glob("*.patch"):
            pf.unlink()
    print(f"Wave archived to {rel(dest)}." + (f" {len({i['wave'] for i in rest})} planned wave(s) left." if rest else " Plan finished."))
    print("Run: python AI_CONTEXT/ai.py next")


def cmd_replan():
    if not TASKS.exists():
        sys.exit("no plan (AI_CONTEXT/TASKS.md)")
    items, backlog = read_plan()
    w = min(i["wave"] for i in items)
    if any((PATCHES / f"{i['id']}.patch").exists() for i in items if i["wave"] == w):
        sys.exit("patches of the current wave exist: finish it with done first (or delete them by hand)")
    lines = []
    for i in items:
        d = re.search(r"(?ms)^Do:\s*(.*)", i["text"])
        lines.append(f"{i['title']} (was planned as {i['id']}): " + (d.group(1).strip().replace("\n", " ")[:200] if d else ""))
    body = re.sub(r"^## Backlog[ \t]*\n", "", backlog).strip()
    old = BACKLOG.read_text(encoding="utf-8").strip() if BACKLOG.exists() else ""
    BACKLOG.write_text("\n".join(lines + [body or old]).strip() + "\n", encoding="utf-8")
    TASKS.unlink()
    print(f"{len(items)} unfinished task(s) moved to BACKLOG.md. Run: python AI_CONTEXT/ai.py next (it will plan again)")


def cmd_audit():
    """Pack the whole project for audit chats. The auditor changes no code."""
    if TASKS.exists():
        sys.exit("audit is allowed only when there is no active plan (finish the waves or run replan first)")
    if not PROJECT.exists():
        sys.exit("no AI_CONTEXT/PROJECT.md: run python AI_CONTEXT/ai.py next (initialization) before an audit")
    if not BACKLOG.exists():
        BACKLOG.write_text("", encoding="utf-8")  # the auditor compares BACKLOG.md with PROJECT.md
    cmd_index()
    chunks = chunk_project_files()
    print(f"Audit, {len(chunks)} archive(s) (the auditor changes no code and sends no patch):")
    for i, ch in enumerate(chunks, 1):
        meta = f"Part {i} of {len(chunks)}\nOutput: findings report only (see PROMPT.md); NO patch.\n"
        make_zip(f"audit-{i}", "audit", ch, meta)
    print("Upload each zip to a separate chat, message: Follow PROMPT.md.")
    print("Each finding ends with a one-line BACKLOG entry; copy the entries you approve into AI_CONTEXT/BACKLOG.md yourself.")


if __name__ == "__main__":
    a = sys.argv[1:]
    if not a:
        sys.exit(__doc__)
    if a[0] == "next":
        cmd_next()
    elif a[0] == "status":
        cmd_status()
    elif a[0] == "integrate":
        cmd_integrate()
    elif a[0] == "done":
        cmd_done("--skip-tests" in a, "--no-commit" not in a)
    elif a[0] == "replan":
        cmd_replan()
    elif a[0] == "index":
        print(f"{len(cmd_index())} file(s) without summary")
        for p in lint_summaries():
            print(f"  summary of {p} reads like a change note")
    elif a[0] == "check":
        do_check(Path(a[1]) if len(a) > 1 else PATCHES / "merged.patch")
    elif a[0] == "audit":
        cmd_audit()
    else:
        sys.exit(__doc__)
