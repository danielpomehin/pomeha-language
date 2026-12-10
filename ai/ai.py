#!/usr/bin/env python3
"""Run from the project root: python ai/ai.py <command>

  next [--resummarize]  decide the next step and prepare archive(s) for the AI (use this);
                   --resummarize also packs files whose summary is older than the file (edited outside waves)
  status           short overview: archived waves, plan, patch states (builds no archives)
  integrate [--dry-run]  apply the current wave patch, run checks, and roll back automatically on failure
  done [--no-commit] [--skip-tests] [--dry-run] [--allow-skipped]  after successful integration: archive the wave and make a
                   git commit (--no-commit: archive only). Checks are skipped only when
                   `integrate` recorded a pass for exactly the current patch hashes.
  rollback [--dry-run]  undo the applied patches of the current wave (before `done`)
  replan           drop the unfinished waves back into the backlog and plan again
  clean            delete ai/_packs and Python caches inside ai/
  compact          fold old LOG.md lines (only without a plan)
  index            rebuild ai/INDEX.md
  check [patch]    git apply --check for a patch
  audit            pack the whole project for an audit chat (only when no plan is active)

Files are always packed WHOLE, never as fragments. Code files larger than
MAX_FILE_KB (30 KB) cannot be given to any chat: before any task may touch
them, Split tasks must move a cohesive group of functions into a new smaller
file. `next` inserts the needed Split tasks into the plan itself when a wave
is blocked by such files. Every file has a brief summary in
ai/summaries/<path>.md (Purpose, API, Notes - no code); INDEX.md carries one
Purpose line per file, so the planner sees the whole project without the code.
"""
import hashlib, json, os, re, shlex, shutil, subprocess, sys, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CTX = ROOT / "ai"
PATCHES, SUMS, HIST = CTX / "patches", CTX / "summaries", CTX / "history"
PROJECT, TASKS, LOG, BACKLOG, COUNTER = (CTX / n for n in
                                          ("PROJECT.md", "TASKS.md", "LOG.md", "BACKLOG.md", "counter.txt"))
STATE = CTX / "state.json"                # applied-wave record, passed checks, approved test.cmd changes
ALLOWED_FILE = CTX / "patch_allowed.json"  # per-patch allowed path sets, written by pack_fix
OUT = CTX / "_packs"          # inside ai/, ignored by ai/.gitignore
SKIP = {".git", "node_modules", "__pycache__", ".venv", "venv", "dist", "build",
        "_packs", "target", ".idea", ".vscode"}
SKIP_FILES = {".gitignore"}
MAX_BYTES = 200_000   # a file above this size is never packed (INDEX.md still lists its path)
INDEX_BYTES = 1_000_000  # files up to this size are listed in INDEX.md
CHUNK_KB = 150        # size cap per archive for init / summarize / audit chunking
PACK_KB = 48          # soft budget for one worker pack: Files + Read, packed whole
MAX_FILE_KB = 30      # code files above this are TOO BIG: a Split task must shrink them first
MAX_FILES = 3  # files a task may change
AUTO_CTX_KB = 20    # cap for files auto-added to a pack because the task's files include/import them
MAX_WAVES, MAX_PER_WAVE, MAX_TASKS = 3, 5, 12
LOG_TAIL = 40  # LOG.md lines packed into each archive
LOG_KEEP = 40  # newest task entries `compact` leaves untouched
STALE_TOL = 2   # seconds: commit times have 1 s resolution; the files of one applied patch are written one by one
SKIP_RC = 77   # a check that exits with this code is reported as skipped (tool missing), not failed
CODE_FRAG = re.compile(r"\.(c|h|cc|cpp|cxx|hpp|hxx|m|mm|py|go|rs|java|js|ts|jsx|tsx|swift|kt|cs|zig|pomeha|php|rb|scala|sql|sh)$")  # source code: the TOO BIG rule applies
rel = lambda p: Path(p).relative_to(ROOT).as_posix()
TEST_CMD = "ai/test.cmd"
AI_EDITABLE = {"ai/PROJECT.md"}  # the ai/ files a task may edit: stable facts in PROJECT.md (goals, stack, conventions); every other ai/ file stays off limits


SHELL_META = re.compile(r"[|;&<>`$()]")
# Patch features the workflow never allows: rename/copy sections hide the old path
# from `git apply --numstat` (a rename out of ai/prompts/ or into an allowed path would
# slip past the path checks), and non-regular new files (symlink 120000, gitlink
# 160000) can point reads and checks outside the repository.
RENAME_COPY = re.compile(r"(?m)^(rename|copy) (?:from|to) ")
BAD_MODE = re.compile(r"(?m)^new (?:file )?mode (?!100(?:644|755)\b)(\S+)")

SCRIPTISH = re.compile(r"\.(sh|cmd|bat|mk|ps1)$|(^|/)Makefile$|(^|/)(tools|scripts)/")


def changed_scripts(argv):
    """Uncommitted changes (a just applied wave) in scripts that a command may run. The y/N prompt
    shows only the command line, not what the script it starts now contains."""
    r = subprocess.run(["git", "status", "--porcelain", "-uall"], cwd=ROOT, capture_output=True, text=True)
    argv = {a[2:] if a.startswith("./") else a for a in argv}
    out = []
    for ln in r.stdout.splitlines():
        path = ln[3:].strip().strip('"')
        if " -> " in path or path.startswith("ai/"):
            continue
        if path in argv or SCRIPTISH.search(path):
            out.append(path)
    return out


def run_checked_command(command, label):
    """Run a simple executable + arguments only; require interactive approval."""
    if SHELL_META.search(command):
        raise RuntimeError(f"{label} uses shell operators or expansion; run it manually or simplify it.")
    argv = shlex.split(command, posix=(os.name != "nt"))
    if not argv:
        return 0, ""
    print(f"\nCommand requested ({label}):\n  {command}")
    risky = changed_scripts(argv)
    if risky:
        print("  note: these files are changed in the working tree and may be run by this command: "
              + ", ".join(risky[:8]) + (" ..." if len(risky) > 8 else ""))
    if not sys.stdin.isatty():
        raise RuntimeError("Refusing to run configured commands without an interactive terminal.")
    if input("Run this command? [y/N] ").strip().lower() not in {"y", "yes"}:
        raise RuntimeError(f"Command declined: {command}")
    try:
        r = subprocess.run(argv, cwd=ROOT, capture_output=True, text=True)
    except FileNotFoundError:
        return 127, f"command not found: {argv[0]}"
    return r.returncode, (r.stdout + r.stderr).strip()


# ---- patch paths (from git apply itself) and state file --------------------

def sha256_file(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def patch_hashes():
    """sha256 of every patch file currently in ai/patches."""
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


def file_hash(p):
    fp = ROOT / p
    return sha256_file(fp) if fp.is_file() else ""


def snapshot(paths):
    return {p: file_hash(p) for p in paths}


def record_applied(ids, names, pre=None):
    """Remember that this wave was verified as applied (task ids + wave patch hashes).
    `pre` is the snapshot of the files the wave changes taken BEFORE it was applied: with it
    `done` can tell later that the changes were undone by hand (file back in its pre-wave state)."""
    st = load_state()
    hashes = patch_hashes()
    if st.get("tasks") != ids:
        st.pop("files", None)
    st["tasks"] = ids
    st["applied"] = {n: hashes[n] for n in names if n in hashes}
    if pre is not None:
        st["files"] = {p: [h, file_hash(p)] for p, h in pre.items()}
    save_state(st)


def undone_files(st):
    """Files the recorded wave changed that are back in their pre-wave state."""
    return sorted(p for p, (pre, post) in (st.get("files") or {}).items()
                  if pre != post and file_hash(p) == pre)


def checks_signature(tasks):
    """Hash of everything that decides which checks run: ai/test.cmd and the tasks' Check lines."""
    tc = CTX / "test.cmd"
    h = hashlib.sha256(tc.read_bytes() if tc.exists() else b"")
    for t in sorted(tasks):
        h.update(("\0" + t + "\0" + tasks[t]["check"]).encode())
    return h.hexdigest()


SKIPPED = []  # (label, command) of the checks the last run_checks reported as skipped


def record_checks_passed(tasks):
    st = load_state()
    st["checks"] = patch_hashes()
    st["sig"] = checks_signature(tasks)
    st["skipped"] = [list(x) for x in SKIPPED]
    save_state(st)


def norm_skipped(raw):
    """[(label, command)] from the state file (older records held bare command strings)."""
    return [tuple(x) if isinstance(x, (list, tuple)) else ("tests", x) for x in raw or []]


def skipped_note(pairs):
    return ("NOT VERIFIED (skipped, exit %d): " % SKIP_RC) + "; ".join(f"{l}: {c}" for l, c in pairs)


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
        gone = undone_files(st)
        if not gone:
            return True  # an earlier run verified this exact wave as applied
        print("The recorded wave is no longer in the working tree (back in the pre-wave state): "
              + ", ".join(gone[:5]) + (" ..." if len(gone) > 5 else ""))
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
    """Paths no AI patch may ever change: ai/ai.py, ai/test_ai.py, ai/prompts/,
    .git directories, the root .github and git config files (.gitignore, .gitattributes, .gitmodules).
    Compared case-insensitively: on case-insensitive file systems `Ai.py` is the same file as `ai.py`."""
    parts = tuple(x.casefold() for x in Path(path).parts)
    if not parts:
        return False
    if parts[0] == ".github" or ".git" in parts:
        return True
    if parts[0] == "ai" and len(parts) > 1 and parts[1] in ("ai.py", "test_ai.py", "prompts"):
        return True
    return parts[-1] in GIT_CONFIG_NAMES


def patch_sections(pf, target):
    """Patch sections (diff --git / plain unified headers) whose header lines name target."""
    text = pf.read_text(encoding="utf-8", errors="replace")
    parts = re.split(r"(?m)^(?=diff --git |--- (?:a/|\./)|--- /dev/null)", text)
    return [p for p in parts if p.strip() and any(target in ln for ln in p.splitlines()[:3])]


def confirm_test_cmd_change(pf, label, problems):
    """A patch that changes ai/test.cmd must be shown to and confirmed by the user."""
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
    files = set(v["files"])
    return files | {sum_rel(f) for f in files if f not in AI_EDITABLE}


def allowed_for_merged(tasks):
    out = set()
    for v in tasks.values():
        out |= allowed_for_task(v)
    return out


def _allowed_side():
    if ALLOWED_FILE.exists():
        try:
            return json.loads(ALLOWED_FILE.read_text(encoding="utf-8"))
        except Exception:
            pass
    return {}


def _save_allowed(side):
    ALLOWED_FILE.write_text(json.dumps(side, indent=1, sort_keys=True) + "\n", encoding="utf-8")


def allowed_for_patch(pf, tasks):
    """The allowed path set for one patch file; the sidecar written when its pack was
    built (start-N, summarize-N, fix patches) wins."""
    name = pf.name
    side = _allowed_side()
    if name in side:
        return set(side[name])
    if name == "merged.patch":
        return allowed_for_merged(tasks) | {TEST_CMD}
    if name == "fix.patch":
        return {TEST_CMD}
    m = re.fullmatch(r"(T\d+)\.patch", name)
    if m and m.group(1) in tasks:
        return allowed_for_task(tasks[m.group(1)])
    return None


def validate_patch_file(pf, allowed, label):
    """Validate one patch: parseable by git apply, only allowed paths, no hard-denied
    paths, no renames/copies or non-regular new files, user confirmation for
    ai/test.cmd, applies cleanly when unapplied."""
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
                        f"(ai/ai.py, ai/prompts/ and git config files are off limits for AI patches)")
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


def scan_project(cand=None, cap=MAX_BYTES):
    """Files that are packed and indexed, plus {path: reason} for the skipped ones
    (too large to pack at all, or not UTF-8 text). The skipped files must still be
    visible: INDEX.md lists them so the AI can ask for them by path.
    `cap` bounds the packable size (INDEX.md lists bigger files too, but they are
    never packed). `cand` is an already known candidate list (saves a git call)."""
    res, skipped = [], {}
    for p in (_candidate_files() if cand is None else cand):
        fp, parts = ROOT / p, Path(p).parts
        if parts[0] == "ai" or p in SKIP_FILES or any(x in SKIP for x in parts) or not fp.is_file():
            continue
        size = fp.stat().st_size
        if size > cap:
            skipped[p] = f"too large ({max(1, size // 1024)} KB)"
            continue
        try:
            fp.read_text(encoding="utf-8")
        except Exception:
            skipped[p] = "not UTF-8 text"
            continue
        res.append(p)
    return res, skipped


def project_files(cand=None):
    return scan_project(cand)[0]


def num_key(f):
    ints = tuple(int(x) for x in re.findall(r"\d+", f.name))
    return (ints, bool(ints) and f.name != f"T{ints[0]}.txt", f.name)


# ---- summaries: one brief file per source file, ai/summaries/<path>.md ----------

def sum_rel(p):
    return f"ai/summaries/{p}.md"


def sum_path(p):
    return SUMS / (p + ".md")


def load_sums_src():
    """Old one-line summaries (ai/summaries/*.txt, `path | summary`): only read by the migration."""
    d = {}
    if SUMS.is_dir():
        for f in sorted(SUMS.glob("*.txt"), key=num_key):
            for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
                if " | " in line:
                    p, s = line.split(" | ", 1)
                    d[p.strip()] = (s.strip(), f)
    return d


_MIGRATED = [False]


def ensure_summary_layout():
    """One-time migration: old one-line summaries become per-file ai/summaries/<path>.md
    (the old line becomes the Purpose line). Runs at most once per process, then the
    *.txt files are gone and later runs skip it."""
    if _MIGRATED[0] or not SUMS.is_dir() or not list(SUMS.glob("*.txt")):
        _MIGRATED[0] = True
        return
    _MIGRATED[0] = True
    src = load_sums_src()
    n = 0
    for p, (s, _) in sorted(src.items()):
        if not (ROOT / p).is_file() or sum_path(p).exists():
            continue
        sum_path(p).parent.mkdir(parents=True, exist_ok=True)
        sum_path(p).write_text(
            f"Purpose: {s}\nAPI:\n- (not listed yet; the next worker or summarizer chat fills this in)\n",
            encoding="utf-8")
        n += 1
    for f in SUMS.glob("*.txt"):
        f.unlink()
    if n:
        print(f"Migrated {n} one-line summary/ies to ai/summaries/<path>.md files (old *.txt removed).")


def load_sums():
    """{source path: full summary text} from ai/summaries/<path>.md."""
    d = {}
    if SUMS.is_dir():
        for f in SUMS.rglob("*.md"):
            p = f.relative_to(SUMS).as_posix()
            if p.endswith(".md"):
                d[p[:-3]] = f.read_text(encoding="utf-8", errors="replace")
    return d


def purpose_line(text):
    """The first non-empty line, with a leading 'Purpose:' stripped (the INDEX display line)."""
    for ln in text.splitlines():
        if not ln.strip():
            continue
        s = ln.strip()
        return s[len("Purpose:"):].strip() if s.startswith("Purpose:") else s
    return ""


def build_index():
    """(text, files without summary): what INDEX.md should contain now. Writes nothing.
    Code files bigger than MAX_FILE_KB are marked TOO BIG: no task may touch them until
    a Split task shrinks them. Files bigger than MAX_BYTES are listed too but never packed."""
    _, skipped = scan_project()                        # packable files and why others are not
    listing, skipped2 = scan_project(cap=INDEX_BYTES)  # everything INDEX should list
    sums = load_sums()
    lines = ["# INDEX (generated by ai/ai.py; path | lines and KB | Purpose line of the summary)", ""]
    missing = []
    old = set(outdated_summaries(listing))
    for p in listing:
        fp = ROOT / p
        n = len(fp.read_text(encoding="utf-8").splitlines())
        kb = max(1, round(fp.stat().st_size / 1024))
        s = sums.get(p)
        if p in skipped:  # only 'too large' files land here; non-UTF-8 ones are not listed at all
            note = "too large to pack: split it by hand into smaller files before planning anything in it"
        elif not s or not purpose_line(s):
            note = "(no summary yet)"
            missing.append(p)
        else:
            note = purpose_line(s)
        if p in old:
            note += " (outdated: the file was edited after this summary was written)"
        if p not in skipped and kb > MAX_FILE_KB and CODE_FRAG.search(p):
            note += f" [TOO BIG: {kb} KB > {MAX_FILE_KB} KB - plan a Split task before any task touches it]"
        lines.append(f"{p} | {n}L {kb}K | {note}")
    if skipped2:
        lines.append("")
        lines.append("# Not packed: too large or not UTF-8. Ask for these by path if needed.")
        for p in sorted(skipped2):
            kb = max(1, round((ROOT / p).stat().st_size / 1024))
            lines.append(f"{p} | {kb}K | {skipped2[p]}")
    return "\n".join(lines) + "\n", missing


def cmd_index():
    ensure_summary_layout()
    text, missing = build_index()
    CTX.mkdir(exist_ok=True)
    (CTX / "INDEX.md").write_text(text, encoding="utf-8")
    return missing


CHANGE_NOTE = re.compile(r"^(new|added|updated|fixed|synced|locked|declares)\b|unchanged|\bnow\b|appended|\bremoved\b",
                         re.I)


def lint_summaries():
    """Human-readable problems with the summaries themselves (not a staleness check)."""
    sums = load_sums()
    out = []
    for p in project_files():
        s = sums.get(p)
        if not s:
            continue
        first = purpose_line(s)
        if not first:
            out.append(f"summary of {p} is empty")
        elif not next((ln for ln in s.splitlines() if ln.strip()), "").startswith("Purpose:"):
            out.append(f"summary of {p} must start with a 'Purpose:' line")
        elif CHANGE_NOTE.search(first):
            out.append(f"summary of {p} reads like a change note (describe the file's state, not its history)")
    return out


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
        sys.exit("ai/TASKS.md has no '## T<number> title' sections")
    return items, backlog


def parse_tasks():
    """Tasks of the current wave (the first wave that is not finished)."""
    items, _ = read_plan()
    w = min(i["wave"] for i in items)
    return {i["id"]: i for i in items if i["wave"] == w}


def overview_text():
    items, _ = read_plan()
    waves = sorted({i["wave"] for i in items})
    parts = []
    for k, w in enumerate(waves):
        ids = ", ".join(i["id"] for i in items if i["wave"] == w)
        parts.append(("NOW " if k == 0 else "later ") + f"wave {w} of {waves[-1]}: {ids}"
                     + (" (parallel)" if sum(1 for i in items if i["wave"] == w) > 1 else ""))
    return "Plan: " + "; ".join(parts)


def print_overview():
    print(overview_text())


def wave_text(tasks):
    return "".join(v["text"] + "\n" for v in tasks.values())


def applied_creates(tasks):
    """Files the current wave marks (new) that already exist because the wave's patches
    are applied (its task patches, or the wave's merged patch). Their (new) marks are
    stale bookkeeping, not plan errors: the plan was written before the wave ran."""
    merged = PATCHES / "merged.patch"
    merged_ok = merged.is_file() and already_applied(merged)
    out = set()
    for t in tasks.values():
        pf = PATCHES / f"{t['id']}.patch"
        if merged_ok or (pf.is_file() and already_applied(pf)):
            out |= {f for f in t["new"] if (ROOT / f).is_file()}
    return out


def strip_stale_new_marks(tasks):
    """Mechanical plan fix: remove '(new)' marks from Files lines when the file already
    exists because the wave's patches are applied. Keeps TASKS.md truthful after a wave
    ran, so `next` and `status` do not report fake plan errors. Returns the fixed paths."""
    ok = applied_creates(tasks)
    if not ok:
        return []
    text = TASKS.read_text(encoding="utf-8")
    out, fixed, changed = [], [], False
    for ln in text.splitlines():
        m = re.match(r"^(Files:[ \t]*)(.*)$", ln)
        if m:
            parts = []
            for item in m.group(2).split(","):
                core = re.sub(r"\(new\)", "", item).strip()
                if core in ok and "(new)" in item:
                    item = re.sub(r"\s*\(new\)", "", item)
                    fixed.append(core)
                    changed = True
                if item.strip():
                    parts.append(item.strip())
            ln = m.group(1) + ", ".join(parts)
        out.append(ln)
    if changed:
        TASKS.write_text("\n".join(out) + ("\n" if text.endswith("\n") else ""), encoding="utf-8")
    return fixed


# ---- project hygiene: doc drift, stale summaries, health, digest ------------------

PATH_EXT = r"(?:c|h|py|sh|md|txt|json|ya?ml|toml|cmd|pomeha|rs|go|js|ts|cfg|ini|html|css)"


def path_tokens(text):
    """Backtick-quoted tokens in text that look like repository paths (outside fenced code)."""
    text = re.sub(r"(?s)```.*?```", "", text)
    out = []
    for tok in re.findall(r"`([^`\n]+)`", text):
        t = tok.strip().rstrip(".,;:")
        if not t or re.search(r"[\s*<>{}$|=()\[\]\\?!\"']|^[A-Za-z]+:|^[-~/@#.]", t):
            continue
        if t.startswith("./"):
            t = t[2:]
        if not t or Path(t).parts[0] in SKIP or ".." in Path(t).parts:
            continue
        has_ext = re.search(r"\.%s$" % PATH_EXT, t)
        if "/" in t:
            if not (has_ext or t.endswith("/") or (ROOT / Path(t).parts[0]).is_dir()):
                continue
        elif not has_ext:
            continue
        if t not in out:
            out.append(t)
    return out


def drift_ignored():
    """Names the project declared intentional (planned or example names) in ai/drift_ignore.txt."""
    f = CTX / "drift_ignore.txt"
    if not f.exists():
        return set()
    return {ln.strip() for ln in f.read_text(encoding="utf-8").splitlines()
            if ln.strip() and not ln.lstrip().startswith("#")}


def docs_drift(cand=None):
    """[(doc, path)]: paths that project docs (*.md outside ai/) name but that do not exist."""
    cand = _candidate_files() if cand is None else cand
    names = {Path(p).name for p in cand}
    skip = drift_ignored()
    missing = []
    for d in project_files(cand):
        if not d.lower().endswith(".md"):
            continue
        here = ROOT / Path(d).parent
        for t in path_tokens((ROOT / d).read_text(encoding="utf-8")):
            ok = ((ROOT / t).exists() or (here / t).exists()) if "/" in t else (t in names or (ROOT / t).exists())
            if not ok and t not in skip:
                missing.append((d, t))
    if missing:  # generated or ignored paths (build output) legitimately do not exist; one git call for all
        r = subprocess.run(["git", "check-ignore", "--", *sorted({t for _, t in missing})], cwd=ROOT,
                           capture_output=True, text=True)
        ignored = {x.strip() for x in r.stdout.splitlines()}
        missing = [(d, t) for d, t in missing if t not in ignored]
    return missing


def symbol_tokens(text):
    """(flags, identifiers) that backticks in a doc name: `--flag`, `name(...)`, `snake_case`."""
    text = re.sub(r"(?s)```.*?```", "", text)
    flags, idents = [], []
    for tok in re.findall(r"`([^`\n]+)`", text):
        t = tok.strip()
        m = re.fullmatch(r"(--[A-Za-z][\w-]*)(?:[= ].*)?", t)
        if m:
            flags.append(m.group(1))
            continue
        m = re.fullmatch(r"([A-Za-z_]\w{2,})\(.*\)", t)
        if m:
            idents.append(m.group(1))
        elif len(t) >= 5 and re.fullmatch(r"[a-z][a-z0-9]*(?:_[a-z0-9]+)+", t):
            idents.append(t)
    return flags, idents


def docs_symbol_drift(cand=None):
    """[(doc, symbol)]: flags, functions and snake_case names that docs name in backticks but
    that occur in no non-doc project file."""
    files = project_files(cand)
    words, flags = set(), set()
    for f in files:
        if f.lower().endswith(".md"):
            continue
        txt = (ROOT / f).read_text(encoding="utf-8")
        words |= set(re.findall(r"[A-Za-z_]\w*", txt))
        flags |= set(re.findall(r"--[A-Za-z][\w-]*", txt))
    if not words:
        return []
    skip = drift_ignored()
    out = []
    for d in files:
        if not d.lower().endswith(".md"):
            continue
        fl, idn = symbol_tokens((ROOT / d).read_text(encoding="utf-8"))
        out += [(d, x) for x in dict.fromkeys(fl) if x not in flags and x not in skip]
        out += [(d, x) for x in dict.fromkeys(idn) if x not in words and x not in skip]
    return out


def stale_summaries(cand=None):
    """Summary lines about files that no longer exist."""
    have = set(_candidate_files() if cand is None else cand)
    return sorted(p for p in load_sums() if p not in have)


def last_changes(paths):
    """{path: (time, outside)}: when each path last changed and whether that change was made outside
    the tool's own bookkeeping, i.e. it is an uncommitted edit or its last commit touched nothing under
    ai/ (a wave commit made by `done` always does). Paths git knows nothing about are left out."""
    want, out = set(paths), {}
    if not want:
        return out
    try:
        st = subprocess.run(["git", "status", "--porcelain", "-z", "-uall"], cwd=ROOT,
                            capture_output=True, text=True, encoding="utf-8", check=True).stdout
    except Exception:
        return out
    dirty, toks, i = set(), st.split("\0"), 0
    while i < len(toks):
        t = toks[i]
        i += 1
        if len(t) > 3:
            dirty.add(t[3:])
            if t[0] in "RC":
                i += 1  # a rename entry is followed by the old path
    for p in want & dirty:
        fp = ROOT / p
        out[p] = (fp.stat().st_mtime if fp.exists() else 0, True)
    left = want - set(out)
    if not left:
        return out
    try:
        proc = subprocess.Popen(["git", "-c", "core.quotepath=false", "log", "--format=%x01%ct", "--name-only",
                                 "--no-renames"], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                text=True, encoding="utf-8", errors="replace")
    except Exception:
        return out

    def settle(ct, names):
        outside = not any(n.startswith("ai/") for n in names)
        for n in names:
            if n in left:
                out[n] = (ct, outside)
                left.discard(n)

    try:
        ct, names = None, []
        for line in proc.stdout:
            line = line.rstrip("\n")
            if line.startswith("\x01"):
                if ct is not None:
                    settle(ct, names)
                    if not left:
                        break
                ct, names = int(line[1:]), []
            elif line:
                names.append(line)
        else:
            if ct is not None:
                settle(ct, names)
    finally:
        proc.kill()
        proc.wait()
    return out


def outdated_summaries(files=None):
    """Files that were edited outside the waves (by hand: uncommitted, or in a commit without ai/ files)
    after their summary file was written. A wave changes a file and its summary together, so it never shows up
    here. Only what git shows: a hand edit committed together with ai/ files is not noticed."""
    sums = load_sums()
    mine = [p for p in (project_files() if files is None else files) if p in sums]
    ch = last_changes(set(mine) | {sum_rel(p) for p in mine})
    out = []
    for p in mine:
        f, s = ch.get(p), ch.get(sum_rel(p))
        if f and s and f[1] and f[0] > s[0] + STALE_TOL:
            out.append(p)
    return sorted(out)


def log_max_id():
    if not LOG.exists():
        return 0
    ids = [int(m.group(1)) for m in re.finditer(r"(?m)^T(\d+)\b", LOG.read_text(encoding="utf-8"))]
    return max(ids, default=0)


def history_dirs():
    return sorted((d for d in HIST.iterdir() if d.is_dir()), key=num_key) if HIST.is_dir() else []


def diagnose():
    """Short list of problems with the state of ai/ and the project docs; empty = healthy."""
    out = []
    c = counter()
    lm = log_max_id()
    if lm > c:
        out.append(f"counter.txt is {c} but LOG.md already lists T{lm}")
    hi = max((int(x) for d in history_dirs() for x in re.findall(r"\d+", d.name)), default=0)
    if hi > c:
        out.append(f"counter.txt is {c} but ai/history has a wave up to T{hi}")
    cand = _candidate_files()
    st = stale_summaries(cand)
    if st:
        out.append(f"{len(st)} summary line(s) describe files that do not exist: {', '.join(st[:3])}"
                   + (" ..." if len(st) > 3 else ""))
    od = outdated_summaries(project_files(cand))
    if od:
        out.append(f"{len(od)} summary line(s) are older than their files (edited outside waves): "
                   + ", ".join(od[:3]) + (" ..." if len(od) > 3 else "")
                   + "; python ai/ai.py next --resummarize packs them for a summarizer chat")
    dr = docs_drift(cand)
    if dr:
        out.append(f"{len(dr)} path(s) in docs do not exist: "
                   + ", ".join(f"{t} (in {d})" for d, t in dr[:3]) + (" ..." if len(dr) > 3 else ""))
    sy = docs_symbol_drift(cand)
    if sy:
        out.append(f"{len(sy)} flag/function name(s) in docs occur in no source file: "
                   + ", ".join(f"{t} (in {d})" for d, t in sy[:3]) + (" ..." if len(sy) > 3 else "")
                   + "; intentional names go into ai/drift_ignore.txt")
    loose = sorted(p.name for p in PATCHES.glob("*.patch")) if PATCHES.is_dir() else []
    if loose and not TASKS.exists() and PROJECT.exists():
        left = [n for n in loose if not re.match(r"(start-\d+|summarize)\.patch$", n)]
        if left:
            out.append(f"patches without a plan in ai/patches: {', '.join(left)}")
    if load_state().get("tasks") and not TASKS.exists():
        out.append("ai/state.json records a wave but there is no plan")
    if any(CTX.rglob("__pycache__")):
        out.append("ai/__pycache__ exists (python ai/ai.py clean removes it)")
    if LOG.exists() and len(LOG.read_text(encoding="utf-8").splitlines()) > 4 * LOG_KEEP:
        out.append("LOG.md is long: python ai/ai.py compact")
    return out


_DIGEST = []


def digest_text():
    """One short file for every archive: where the project stands, without reading the rest.
    Built once per run: a command writes all its archives after its last change."""
    if not _DIGEST:
        _DIGEST.append(build_digest())
    return _DIGEST[0]


def build_digest():
    c = counter()
    dirs = history_dirs()
    lines = ["# DIGEST (generated by ai/ai.py; read this first)", "",
             f"Task counter: T{c} (next task id T{c + 1}). Archived waves: {len(dirs)}."]
    for d in dirs[-3:]:
        f = d / "TASKS.md"
        titles = re.findall(r"(?m)^## (T\d+ .*)$", f.read_text(encoding="utf-8")) if f.is_file() else []
        lines.append(f"- {d.name}: " + ("; ".join(titles) if titles else "(no task list)"))
    if TASKS.exists():
        try:
            lines.append(overview_text())
        except SystemExit:
            lines.append("Plan: ai/TASKS.md cannot be parsed")
    else:
        lines.append("Plan: none active.")
    bl = BACKLOG.read_text(encoding="utf-8") if BACKLOG.exists() else ""
    lines.append(f"Backlog: {len([x for x in bl.splitlines() if x.strip()])} line(s) in ai/BACKLOG.md.")
    tc = CTX / "test.cmd"
    cmds = [x.strip() for x in tc.read_text(encoding="utf-8").splitlines()
            if x.strip() and not x.startswith("#")] if tc.exists() else []
    lines.append("Checks after every wave (ai/test.cmd): " + ("; ".join(cmds) if cmds else "none"))
    sk = norm_skipped(load_state().get("skipped"))
    if sk:
        lines.append(skipped_note(sk))
    for h in diagnose():
        lines.append("Health: " + h)
    return "\n".join(lines) + "\n"


def clean_caches():
    n = 0
    for d in list(CTX.rglob("__pycache__")):
        shutil.rmtree(d, ignore_errors=True)
        n += 1
    return n


def clean_packs():
    n = 0
    if OUT.is_dir():
        for f in OUT.glob("*.zip"):
            f.unlink()
            n += 1
    return n


def cmd_clean():
    print(f"Removed {clean_packs()} archive(s) from ai/_packs and {clean_caches()} Python cache folder(s).")


def packed_kb(files):
    """Size of a worker pack (all files whole), in KB."""
    return sum((ROOT / f).stat().st_size for f in files if (ROOT / f).is_file()) // 1024


# ---- automatic context: local includes and imports ---------------------------------

C_INC = re.compile(r'(?m)^\s*#\s*include\s*"([^"]+)"')
PY_IMP = re.compile(r"(?m)^\s*(?:import\s+([\w.]+)|from\s+([.\w]+)\s+import)")


def _resolve_inc(src, ref):
    for base in (ROOT / Path(src).parent, ROOT):
        q = base / ref
        if q.is_file():
            try:
                return rel(q)
            except ValueError:
                return None
    return None


def _py_import_files(src, mod):
    m = re.match(r"^(\.*)([\w.]*)$", mod)
    if not m:
        return []
    dots, parts = len(m.group(1)), [x for x in m.group(2).split(".") if x]
    pkg = ROOT / Path(src).parent
    for _ in range(max(0, dots - 1)):
        pkg = pkg.parent
    cands = []
    if parts:
        cands.append(pkg.joinpath(*parts[:-1], parts[-1] + ".py"))
        cands.append(pkg.joinpath(*parts, "__init__.py"))
    else:
        cands.append(pkg / "__init__.py")
    if dots == 0:  # absolute import: also try from the repository root
        if parts:
            cands.append(ROOT.joinpath(*parts[:-1], parts[-1] + ".py"))
            cands.append(ROOT.joinpath(*parts, "__init__.py"))
        else:
            cands.append(ROOT / "__init__.py")
    for q in cands:
        if q.is_file():
            try:
                return [rel(q)]
            except ValueError:
                return []
    return []


def auto_context(paths, blocked=frozenset()):
    """(extras, blocked_hits): read-only context the pack should additionally carry — local
    headers included (C family) and local modules imported (Python) by `paths`, resolved
    inside the repository, two levels deep, within AUTO_CTX_KB. Files another task of the
    wave changes (blocked), ai/ files and oversized files are never added."""
    seen, out, blocked_hits = set(paths), [], []
    frontier, budget = list(paths), AUTO_CTX_KB * 1024
    for _ in range(2):
        nxt = []
        for p in frontier:
            fp = ROOT / p
            if not fp.is_file():
                continue
            try:
                text = fp.read_text(encoding="utf-8", errors="replace")
            except Exception:
                continue
            ext = fp.suffix.lower()
            refs = []
            if ext in (".c", ".h", ".cc", ".cpp", ".cxx", ".hpp", ".hxx", ".m", ".mm"):
                refs = [(r, _resolve_inc(p, r)) for r in C_INC.findall(text)]
            elif ext == ".py":
                for a, b in PY_IMP.findall(text):
                    refs += [(a or b, q) for q in _py_import_files(p, a or b)]
            for _, q in refs:
                if not q or q in seen or q.startswith("ai/"):
                    continue
                if q in blocked:
                    if q not in blocked_hits:
                        blocked_hits.append(q)
                    continue
                sz = (ROOT / q).stat().st_size
                if sz > MAX_BYTES or sz > budget:
                    continue
                budget -= sz
                seen.add(q)
                out.append(q)
                nxt.append(q)
        frontier = nxt
    return out, blocked_hits


def make_zip(name, role, files=(), meta="", extra=None, patches=False, patch_list=(), index_text=None):
    OUT.mkdir(exist_ok=True)
    zp = OUT / f"{name}.zip"
    with zipfile.ZipFile(zp, "w", zipfile.ZIP_DEFLATED) as z:
        written = set()  # arcnames already in the zip: a task file like ai/PROJECT.md is already carried as ai/PROJECT.md
        for f in ("README.md", "PROJECT.md", "INDEX.md", "BACKLOG.md", "test.cmd"):
            if f == "INDEX.md" and index_text is not None:
                z.writestr("ai/INDEX.md", index_text)
                written.add("ai/INDEX.md")
            elif (CTX / f).exists():
                z.write(CTX / f, f"ai/{f}")
                written.add(f"ai/{f}")
        z.writestr("ai/DIGEST.md", digest_text())
        if LOG.exists():
            tail = "\n".join(LOG.read_text(encoding="utf-8").splitlines()[-LOG_TAIL:]) + "\n"
            z.writestr("ai/LOG.md", tail)
        z.write(CTX / "prompts" / f"{role}.md", "PROMPT.md")
        z.writestr("META.md", meta)
        for f in files:
            if (ROOT / f).is_file() and f not in written:
                z.write(ROOT / f, f)
                written.add(f)
        for arc, text in (extra or {}).items():
            z.writestr(arc, text)
        if patches:
            for pf in sorted(PATCHES.glob("T*.patch"), key=num_key):
                z.write(pf, f"ai/patches/{pf.name}")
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
    """Print per-patch apply state; returns 'applied' | 'ready' | 'partial' | 'conflict'.
    The caller prints what to run next (the wave flow can go straight to `integrate`,
    which applies the patch itself)."""
    print("Patch status:")
    states = []
    for p in pfs:
        st, _ = patch_status(p)
        states.append(st)
        if st == "applied":
            print(f"  {rel(p)}: already applied")
        elif st == "applicable":
            print(f"  apply: git apply --recount {rel(p)}")
        else:
            print(f"  {rel(p)}: conflict (neither applies nor reverses cleanly)")
    if all(s == "applied" for s in states):
        print("All patches are already applied.")
        return "applied"
    if all(s == "applicable" for s in states):
        return "ready"
    if any(s == "conflict" for s in states):
        return "conflict"
    return "partial"


def print_wave_recommendation(tasks):
    """The one command to run now: `integrate` applies the wave patch itself if needed,
    runs the checks and rolls the wave back on failure; `done` when the checks are
    already recorded for exactly these patches."""
    s = load_state()
    hashes = patch_hashes()
    checks_ok = (bool(hashes) and s.get("tasks") == sorted(tasks)
                 and (s.get("checks") or {}) == hashes and s.get("sig") == checks_signature(tasks))
    if checks_ok:
        print("Run: python ai/ai.py done")
    else:
        print("Run: python ai/ai.py integrate")
        print("(it applies the wave patch if needed, runs the wave checks and rolls the wave back on failure; "
              "then: python ai/ai.py done)")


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
    side = _allowed_side()
    print(f"PROJECT.md does not exist yet. Initialization, {len(chunks)} archive(s):")
    for i, ch in enumerate(chunks, 1):
        meta = (f"Part {i} of {len(chunks)}\nOutput patch file: start-{i}.patch\n"
                "Summaries to create (one ai/summaries/<path>.md per source file; format in ai/README.md):\n"
                + "".join(f"  ai/summaries/{p}.md\n" for p in ch))
        if len(chunks) > 1 and i == 1:
            meta += (f"Note: this archive holds only part 1 of {len(chunks)} of the project's files "
                     "(INDEX.md still lists every file). The other parts are summarized by separate chats. "
                     "If anything essential (purpose, goals, stack, run/test/build) may live in those parts, "
                     "ask the user before you finalize PROJECT.md.\n")
        make_zip(f"start-{i}", "start" if i == 1 else "summarize", ch, meta)
        side[f"start-{i}.patch"] = sorted({sum_rel(p) for p in ch}
                                          | ({"ai/PROJECT.md", TEST_CMD} if i == 1 else set()))
    _save_allowed(side)
    print("Upload each zip to a separate chat, message: Follow PROMPT.md.")
    print("Answer its questions. Save each patch as ai/patches/start-<n>.patch, then run next.")


def chunk_files(files):
    chunks, size = [[]], 0
    for p in files:
        sz = (ROOT / p).stat().st_size if (ROOT / p).is_file() else 0
        if chunks[-1] and size + sz > CHUNK_KB * 1024:
            chunks.append([]); size = 0
        chunks[-1].append(p); size += sz
    return chunks


def pack_summarize(missing, outdated=()):
    if outdated:
        print(f"{len(missing)} file(s) have no summary, {len(outdated)} have a summary older than the file:")
    else:
        print(f"{len(missing)} file(s) have no summary:")
    files = list(dict.fromkeys(list(missing) + list(outdated)))
    chunks = chunk_files(files)
    side = _allowed_side()
    for i, ch in enumerate(chunks, 1):
        meta = ("Summaries to create or update (ONE file ai/summaries/<path>.md per source file; "
                "format in ai/README.md):\n"
                + "".join(f"  ai/summaries/{p}.md\n" for p in ch)
                + f"Output patch file: summarize-{i}.patch\n")
        make_zip(f"summarize-{i}", "summarize", ch, meta)
        side[f"summarize-{i}.patch"] = sorted({sum_rel(p) for p in ch})  # summaries only: never the sources
    _save_allowed(side)
    if len(chunks) > 1:
        print(f"({len(chunks)} summarizer chats needed.)")
    print("Upload each zip to a separate chat, message: Follow PROMPT.md. Save each patch as "
          "ai/patches/summarize-<n>.patch, then run next.")


def pack_plan():
    cmd_index()
    # the planner must see the summaries (the map of the project); big files first, so a
    # plan can always start with the Split tasks it may need
    files = project_files()
    big = sorted(p for p in files if (ROOT / p).stat().st_size > MAX_FILE_KB * 1024 and CODE_FRAG.search(p))
    order = big + sorted(p for p in files if p not in big)
    sel, size, omitted = [], 0, []
    for p in order:
        sp = sum_path(p)
        if not sp.is_file():
            continue
        sz = sp.stat().st_size
        if sel and size + sz > 200_000:
            omitted.append(p)
            continue
        sel.append(sum_rel(p))
        size += sz
    meta = (f"Next task id: T{counter() + 1}\n"
            f"Task budget: {PACK_KB} KB of Files plus Read per task, whole files only (sizes are in INDEX.md); "
            f"at most {MAX_FILES} Files per task\n"
            f"Code files over {MAX_FILE_KB} KB are marked [TOO BIG] in INDEX.md: never plan a normal task in them; "
            "plan Split tasks first (they carry the big file alone)\n"
            f"Planning horizon: at most {MAX_WAVES} waves, {MAX_PER_WAVE} tasks per wave, {MAX_TASKS} tasks in total\n"
            + ("Summaries omitted to keep this archive small: " + ", ".join(omitted[:8])
               + (" ..." if len(omitted) > 8 else "") + "\n" if omitted else ""))
    print("Planning:")
    make_zip("plan", "plan", sel, meta)
    print("Upload the zip, message: Follow PROMPT.md. Answer its questions. Save the plan as ai/TASKS.md, then run next.")


def worker_index(ctx, autoset=()):
    keep, out = set(ctx), []
    for line in (CTX / "INDEX.md").read_text(encoding="utf-8").splitlines():
        if not line.strip() or line.startswith("#"):
            out.append(line)
            continue
        row = line.split(" | ")
        if row[0] in keep:
            if row[0] in autoset:
                row[-1] += " (auto-added read-only context)"
            out.append(" | ".join(row))
        else:
            out.append(" | ".join(row[:2]))
    out.insert(1, "# Rows without a summary are files that are NOT in this archive (name them if you need them).")
    return "\n".join(out) + "\n"


def _do_text(text):
    m = re.search(r"(?ms)^Do:\s*(.*?)(?=^\w+:|\Z)", text)
    return m.group(1) if m else ""


def is_split_task(t):
    """A Split task may carry one oversized file: its job is to shrink that file."""
    return bool(re.match(r"(?i)\s*split\b", t["title"]))


def next_free_split_name(f):
    d, stem, ext = Path(f).parent, Path(f).stem, Path(f).suffix
    for i in range(1, 40):
        cand = str(d / f"{stem}_split{i}{ext}")
        if not (ROOT / cand).exists():
            return cand
    return str(d / f"{stem}_split{counter()}{ext}")


def compose_split_task(items, f):
    """A ready-made Split task block for one oversized file (the script writes it into
    the plan itself, so the user does not have to bounce back to the planner chat)."""
    used = [int(i["id"][1:]) for i in items]
    used += [counter(), log_max_id()]
    used += [max((int(x) for d in history_dirs() for x in re.findall(r"\d+", d.name)), default=0)]
    nid = f"T{max(used) + 1}"
    newf = next_free_split_name(f)
    kb = (ROOT / f).stat().st_size // 1024
    text = (f"## {nid} Split {f} ({kb} KB)\n"
            f"Files: {f}, {newf} (new)\n"
            f"Read:\n"
            f"Do: move ONE cohesive group of functions (one theme: by name prefix or purpose) from {f} "
            f"into {newf}. Delete the moved bodies from {f}; give {newf} the #includes it needs; add "
            f"declarations to the shared header if needed. Pure code motion: no behavior change, everything "
            f"keeps compiling. The goal is {f} under {MAX_FILE_KB} KB eventually; several Split tasks are fine.\n"
            f"Check: -\n")
    return {"id": nid, "title": f"Split {f} ({kb} KB)", "text": text + "\n", "files": [f, newf],
            "read": [], "new": [newf], "wave": 1, "check": ""}


def ensure_splits(tasks, pending):
    """Returns True when the caller must stop (the plan was rewritten or is stuck).
    Pending tasks of the current wave that touch code files too big to pack whole get a
    new first wave with one Split task per such file (an existing Split task for the same
    file is moved to wave 1 instead); all other waves shift one wave later. The plan is
    NOT touched while the current wave is already in flight (patches exist)."""
    blocked = {}
    hard = []
    for t in pending:
        task = tasks[t]
        for f in task["files"] + task["read"]:
            fp = ROOT / f
            if not fp.is_file():
                continue
            if fp.stat().st_size > MAX_BYTES:
                hard.append(f)
            elif CODE_FRAG.search(f) and fp.stat().st_size > MAX_FILE_KB * 1024 and not is_split_task(task):
                blocked.setdefault(f, t)
    if hard:
        for f in sorted(set(hard)):
            print(f"    {f} is {(ROOT / f).stat().st_size // 1024} KB: too large to pack at all. "
                  "Split it by hand into smaller files (INDEX.md lists it), then run replan.")
        return True
    if not blocked:
        return False
    items, backlog = read_plan()
    wave = min(i["wave"] for i in items)
    if any((PATCHES / f"{i['id']}.patch").is_file() for i in items if i["wave"] == wave):
        for f, t in sorted(blocked.items()):
            print(f"    {t} touches {f} ({(ROOT / f).stat().st_size // 1024} KB > {MAX_FILE_KB} KB): "
                  "needs a Split task first, but this wave is already in flight.")
        print("Finish or roll back the wave, or move the affected tasks back to the planner: python ai/ai.py replan")
        return True
    first, notes = [], []
    for f, t in sorted(blocked.items()):
        kb = (ROOT / f).stat().st_size // 1024
        ex = [i for i in items if is_split_task(i) and f in i["files"]]
        if ex:
            first.append(ex[0]["id"])
            notes.append(f"    {t} needs {f} smaller: Split task {ex[0]['id']} moved to wave 1")
        else:
            st = compose_split_task(items, f)
            items.append(st)
            first.append(st["id"])
            notes.append(f"    {t} needs {f} smaller ({kb} KB > {MAX_FILE_KB} KB): "
                         f"added {st['id']} Split {f} ({kb} KB) (wave 1): create {st['files'][1]}")
    if not notes:
        return False
    for i in items:
        i["wave"] = 1 if i["id"] in first else i["wave"] + 1
    waves = sorted({i["wave"] for i in items})
    out = []
    for w in waves:
        out.append(f"# Wave {w}\n")
        out += [i["text"] for i in items if i["wave"] == w]
    if backlog:
        out.append(backlog + "\n")
    TASKS.write_text("\n".join(out), encoding="utf-8")
    print("The plan was rewritten: Split tasks come first (files too big for one chat must shrink before "
          "any task touches them). Waves after them shifted by one.")
    print("\n".join(notes))
    print("Check ai/TASKS.md (edit the Split tasks if you want a different grouping), then run next.")
    return True


def pack_tasks(tasks, pending):
    print_overview()
    print(f"{len(pending)} task(s) of the current wave" + (", each in a separate chat (can run in parallel):" if len(pending) > 1 else ":"))
    skip = []
    for t in pending:
        task = tasks[t]
        split = is_split_task(task)
        meta = (f"Task id: {t}\nOutput patch file: {t}.patch\n"
                "Summaries to add or update in this patch (ONE file per changed file; format in ai/README.md):\n"
                + "".join(f"  ai/summaries/{f}.md\n" for f in task["files"] if f not in AI_EDITABLE))
        if split:
            meta += "Task type: split (PROMPT.md has the split rules)\n"
        ctx = list(dict.fromkeys(task["files"] + task["read"]))
        for f in ctx:
            if not (ROOT / f).is_file() and f not in task["new"]:
                print(f"    WARNING: {f} does not exist (the plan may be stale; see: python ai/ai.py replan)")
        for f in task["new"]:
            if (ROOT / f).is_file():
                print(f"    WARNING: {f} is marked (new) but already exists (stale plan? python ai/ai.py replan)")
        blocked = set()
        for o in tasks:
            if o != t:
                blocked |= set(tasks[o]["files"])
        extras, blocked_hits = auto_context([f for f in ctx if (ROOT / f).is_file()], blocked=blocked)
        for q in blocked_hits:
            others = sorted(o for o in tasks if o != t and q in tasks[o]["files"])
            print(f"    note: {q} is included/imported by this task's files, but {', '.join(others)} "
                  "change(s) it in the same wave — it was not added (plan it for a later wave if needed)")
        ctx += [f for f in extras if f not in ctx]
        if extras:
            meta += "Auto-added read-only context (included/imported by the files above): " + ", ".join(extras) + "\n"
        toolarge = []
        for f in list(ctx):
            fp = ROOT / f
            if fp.is_file() and fp.stat().st_size > MAX_BYTES:
                if f in task["files"]:
                    toolarge.append(f)
                else:
                    print(f"    WARNING: {f} is {fp.stat().st_size // 1024} KB and cannot be packed; the worker must ask for it by path")
                    ctx.remove(f)
        if toolarge:
            print(f"    {t}: NOT packed — {' ,'.join(toolarge)} cannot be packed whole (too large); split by hand first")
            skip.append(t)
            continue
        make_zip(t, "work", ctx, meta, {"TASK.md": task["text"]}, index_text=worker_index(ctx, set(extras)))
        kb = packed_kb(ctx)
        big = f"  [LARGE: {kb} KB, budget {PACK_KB}]" if kb > PACK_KB else f"  [{kb} KB]"
        print(f"    {t}: {task['title']}{big}  ->  save patch as ai/patches/{t}.patch")
    if skip:
        print("Fix the listed tasks (replan), then run next.")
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
    extras, _ = auto_context(files)
    ctx = files + [f for f in extras if f not in files]
    meta = "Output patch file: merged.patch\n"
    if extras:
        meta += "Auto-added read-only context: " + ", ".join(extras) + "\n"
    print("All task patches of the wave are ready. Integration:")
    make_zip("merge", "merge", ctx, meta, {"TASKS.md": wave_text(tasks)}, patches=True)
    print("Upload the zip to a new chat, message: Follow PROMPT.md. Save the patch as ai/patches/merged.patch, then run next.")


def change_time(path):
    """When a file last changed: its last commit time if it is committed and unmodified,
    otherwise its mtime. Commit times survive clone, pull and checkout; mtimes do not."""
    dirty = subprocess.run(["git", "status", "--porcelain", "--", path], cwd=ROOT,
                           capture_output=True, text=True).stdout.strip()
    if not dirty:
        r = subprocess.run(["git", "log", "-1", "--format=%ct", "--", path], cwd=ROOT,
                           capture_output=True, text=True)
        v = r.stdout.strip()
        if r.returncode == 0 and v.isdigit():
            return int(v)
    fp = ROOT / path
    return fp.stat().st_mtime if fp.exists() else 0


def validate_plan(pending=None):
    """Returns (errors, warnings) for ai/TASKS.md. `pending` (task ids without a patch yet)
    restricts the Files+Read budget warnings to the tasks they still apply to."""
    items, _ = read_plan()
    errors, warns = [], []
    ids = [i["id"] for i in items]
    for d in {x for x in ids if ids.count(x) > 1}:
        errors.append(f"task id {d} appears more than once")
    waves = sorted({i["wave"] for i in items})
    if len(waves) > MAX_WAVES or len(items) > MAX_TASKS:
        warns.append(f"plan is long ({len(waves)} waves, {len(items)} tasks; limits {MAX_WAVES}/{MAX_TASKS}): it may go stale")
    created = set()
    everything_new = {f for i in items for f in i["new"]}
    c = counter()
    old_ids = [i["id"] for i in items if int(i["id"][1:]) <= c]
    if old_ids:
        warns.append(f"{', '.join(old_ids)}: ids are not above counter.txt (T{c}); the plan may be stale")
    first = [i for i in items if i["wave"] == waves[0]]
    started = any((PATCHES / f"{i['id']}.patch").exists() for i in first)
    plan_time = change_time(rel(TASKS))
    for k, w in enumerate(waves):
        cur = [i for i in items if i["wave"] == w]
        if len(cur) > MAX_PER_WAVE:
            warns.append(f"wave {w} has {len(cur)} tasks (limit {MAX_PER_WAVE})")
        ok_new = applied_creates({i["id"]: i for i in cur}) if k == 0 else set()
        for i in cur:
            if not i["files"]:
                errors.append(f"{i['id']} has no Files")
            if not re.search(r"(?m)^Do:", i["text"]):
                errors.append(f"{i['id']} has no Do")
            if len(i["files"]) > MAX_FILES:
                warns.append(f"{i['id']} changes {len(i['files'])} files (limit {MAX_FILES}): split it into smaller tasks")
            if re.match(r"(?i)(fix|bug|repair|regression)\b", i["title"]) and not i["check"]:
                warns.append(f"{i['id']} looks like a bug fix but has no Check: add a test that fails before the fix")
            if k == 0 and not started:
                for f in set(i["files"] + i["read"]):
                    fp = ROOT / f
                    if fp.is_file() and change_time(f) > plan_time:
                        warns.append(f"{i['id']}: {f} changed after the plan was written; "
                                     "if the task no longer fits, run replan")
            dm = re.search(r"(?ms)^Do:\s*(.*?)(?=^\w+:|\Z)", i["text"])
            for t in path_tokens(dm.group(1) if dm else ""):
                if "/" in t and not (ROOT / t).exists() and t not in created and t not in everything_new:
                    warns.append(f"{i['id']}: Do names {t}, which does not exist")
            if len(i["text"].splitlines()) > 12:
                warns.append(f"{i['id']} is long ({len(i['text'].splitlines())} lines): split it into smaller tasks")
            for f in i["files"] + i["read"]:
                fp = Path(f)
                if fp.is_absolute() or ".." in fp.parts:
                    errors.append(f"{i['id']} lists unsafe path {f}")
                if f.startswith("ai/") and f not in AI_EDITABLE:
                    errors.append(f"{i['id']} lists {f}: ai files are not task files "
                                  f"(only {', '.join(sorted(AI_EDITABLE))} may be edited)")
            for f in i["files"] + i["read"]:
                if f.startswith("ai/") and f not in AI_EDITABLE:
                    continue
                if not (ROOT / f).is_file() and f not in created and f not in i["new"]:
                    errors.append(f"{i['id']} uses {f}, which does not exist and is not created by an earlier wave")
            if k == 0:
                for f in i["new"]:
                    if (ROOT / f).is_file() and f not in ok_new:
                        errors.append(f"{i['id']} marks {f} as (new) but it already exists")
            for f in set(i["files"] + i["read"]):
                fp2 = ROOT / f
                if fp2.is_file() and CODE_FRAG.search(f) and fp2.stat().st_size > MAX_FILE_KB * 1024 \
                        and not is_split_task(i):
                    msg = (f"{i['id']} touches {f} ({fp2.stat().st_size // 1024} KB > {MAX_FILE_KB} KB): "
                           "a Split task must shrink it first")
                    if k == 0 and started:
                        errors.append(msg + "; the wave is in flight: finish it, roll it back, or replan")
                    else:
                        warns.append(msg)
            kb = sum((ROOT / f).stat().st_size for f in set(i["files"] + i["read"]) if (ROOT / f).is_file()) // 1024
            if kb > PACK_KB and (pending is None or i["id"] in pending):
                warns.append(f"{i['id']} needs {kb} KB of Files+Read (budget {PACK_KB}); "
                             "keep tasks minimal: one function or one test per task")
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


def cmd_next(resummarize=False):
    PATCHES.mkdir(parents=True, exist_ok=True)
    waves_done = len([d for d in HIST.iterdir() if d.is_dir()]) if HIST.is_dir() else 0
    if waves_done and waves_done % 5 == 0 and not TASKS.exists():
        print(f"{waves_done} waves archived: consider an audit (python ai/ai.py audit).")
    cmd_index()
    side = _allowed_side()
    left = []
    for p in sorted(PATCHES.glob("start-*.patch")):
        need = [x for x in side.get(p.name, []) if x.startswith("ai/summaries/")]
        if already_applied(p) or (need and all((ROOT / x).is_file() for x in need)):
            p.unlink()
        else:
            left.append(p)
    if left:
        problems = []
        for p in left:
            problems += validate_patch_file(p, allowed_for_patch(p, {}), p.name)
        if problems:
            print("Problems with initialization patches:")
            for q in problems:
                print("  -", q)
            print("Send these lines to that chat and ask for a corrected patch, then run next.")
            return
        if show_apply(left) != "applied":
            print("Apply only patches marked 'apply', then run next.")
        return
    if not PROJECT.exists():
        return pack_start()
    missing = cmd_index()
    outdated = [p for p in outdated_summaries() if p not in missing]
    spatches = sorted(PATCHES.glob("summarize-*.patch"))
    waiting = [p for p in spatches if not already_applied(p)]
    if outdated and not resummarize:
        print(f"note: {len(outdated)} summary/ies are older than their files (edited outside waves): "
              + ", ".join(outdated[:3]) + (" ..." if len(outdated) > 3 else "")
              + ". INDEX.md marks them; python ai/ai.py next --resummarize packs them for a summarizer chat.")
    todo = outdated if resummarize else []
    if missing or todo or waiting:
        if waiting:
            problems = []
            for p in waiting:
                problems += validate_patch_file(p, allowed_for_patch(p, {}), p.name)
            if problems:
                print("Problems with summarizer patches:")
                for q in problems:
                    print("  -", q)
                print("Send these lines to the summarizer chat and ask for a corrected patch, then run next.")
                return
            if show_apply(waiting) != "applied":
                print("Apply only patches marked 'apply', then run next.")
            return
        return pack_summarize(missing, todo)
    for p in spatches:
        p.unlink()
    if not TASKS.exists():
        return pack_plan()
    tasks = parse_tasks()
    # an applied wave makes the plan's (new) marks stale bookkeeping: fix the file here,
    # the user should not have to bounce this back to the planner chat
    fixed = strip_stale_new_marks(tasks)
    if fixed:
        print("note: removed stale (new) marks from ai/TASKS.md: " + ", ".join(sorted(set(fixed))))
        tasks = parse_tasks()
    pending = [t for t in tasks if not (PATCHES / f"{t}.patch").exists()]
    if pending and ensure_splits(tasks, pending):
        return
    errors, warns = validate_plan(pending=pending)
    for w in warns:
        print("warning:", w)
    if errors:
        print("The plan in ai/TASKS.md has problems:")
        for e in errors:
            print("  -", e)
        print("Send these lines to the planner chat and ask for a corrected TASKS.md (or fix the file by hand), then run next.")
        return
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
        elif patch_status(final)[0] == "conflict":
            # the wave was applied by hand patch by patch: merged.patch cannot go on top of it
            per = {}
            for t in sorted(tasks, key=lambda x: int(x[1:])):
                pf = PATCHES / f"{t}.patch"
                per[t] = patch_status(pf)[0] if pf.is_file() else "missing"
            if "missing" not in per.values() and all(s in ("applied", "applicable") for s in per.values()):
                if "applicable" in per.values():
                    print("Some task patches are already applied, so merged.patch does not apply on top of them.")
                    print("Apply the remaining task patches, then run next:")
                    for t, s in per.items():
                        if s == "applicable":
                            print(f"  git apply --recount ai/patches/{t}.patch")
                else:
                    print("All task patches are already applied; merged.patch is redundant.")
                    print_wave_recommendation(tasks)
                return
    problems = validate_patch_file(final, allowed_for_patch(final, tasks), rel(final))
    if problems:
        print(f"Problems with {rel(final)}:")
        for q in problems:
            print("  -", q)
        print("Send the problem and the patch back to the chat that produced it, then run next.")
        return
    if show_apply([final]) in ("applied", "ready"):
        print_wave_recommendation(tasks)
    else:
        print("Apply only patches marked 'apply', then run next.")


def cmd_status():
    """Short overview: archived waves, plan state, patch states. Builds no archives."""
    dirs = sorted((d for d in HIST.iterdir() if d.is_dir()), key=num_key) if HIST.is_dir() else []
    print(f"Archived waves: {len(dirs)}" + (f" (last: {dirs[-1].name})" if dirs else ""))
    if not PROJECT.exists():
        print("Not initialized: no ai/PROJECT.md. Run python ai/ai.py next.")
        return
    notes = []
    if (CTX / "INTEGRATION_FAILURE.txt").is_file():
        notes.append("an integration failed and was rolled back (ai/INTEGRATION_FAILURE.txt)")
    if (PATCHES / "fix.patch").is_file():
        notes.append("fix.patch is waiting in ai/patches/")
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
            print("ai/TASKS.md cannot be parsed; run python ai/ai.py next.")
    else:
        bl = BACKLOG.read_text(encoding="utf-8") if BACKLOG.exists() else ""
        n = len([ln for ln in bl.splitlines() if ln.strip()])
        print("No active plan" + (f"; BACKLOG.md holds {n} line(s)." if n else "."))
    new_index, missing = build_index()
    ip = CTX / "INDEX.md"
    if not ip.exists() or ip.read_text(encoding="utf-8") != new_index:
        print("INDEX.md is out of date: python ai/ai.py index (or next) rebuilds it.")
    if missing:
        print(f"{len(missing)} file(s) without a summary; python ai/ai.py next will pack them for a summarizer chat.")
    for line in lint_summaries():
        print("  " + line)
    if st.get("skipped"):
        print(skipped_note(norm_skipped(st["skipped"])))
    health = diagnose()
    for h in health:
        print("health:", h)
    if not health:
        print("Health: OK")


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
    if kb(cycle) <= PACK_KB * 2:
        files |= set(cycle)
    elif owner_files and kb(owner_files) <= PACK_KB * 2:
        files |= set(owner_files)
    files = sorted(files)
    omitted = [f for f in cycle if f not in files]
    if replace:
        meta = ("Task: fix the integration failure of the current wave patch: checks failed and the patch was rolled back\n"
                + "".join(f"Failed: {f['label']}: {f['cmd']} (exit {f['rc']})\n" for f in failures)
                + "Details in TEST_OUTPUT.txt. The base files in this archive are the state BEFORE the wave:\n"
                "the wave patches are NOT applied. Output patch file: merged.patch — it REPLACES the failed\n"
                "patch (the user saves it over ai/patches/merged.patch): your ONE patch must contain\n"
                "ALL changes of the wave's task patches plus the fixes for the failures (merge them like the\n"
                "Integrator role does). Do not apply the failed patch yourself and do not create fix.patch:\n"
                "python ai/ai.py integrate applies your single patch.\n"
                "A 'check Tn' is the acceptance command of task Tn; fix the code, change the check only if it is wrong.\n"
                + "Files named in the output and the tasks that changed them: "
                + ("; ".join(f"{f} <- {', '.join(ts) or 'no task of this cycle'}" for f, ts in suspects.items()) or "none found")
                + (f"\nFiles changed in this cycle but not included (too large, ask for them by path if needed): {', '.join(omitted)}" if omitted else "")
                + "\nSummaries (only if the role of a file changed): update ai/summaries/<path>.md for every file you change\n")
    else:
        meta = (f"Task: fix failures found after applying the patches of this cycle ({', '.join(ids)})\n"
                + "".join(f"Failed: {f['label']}: {f['cmd']} (exit {f['rc']})\n" for f in failures)
                + "Details in TEST_OUTPUT.txt. A 'check Tn' is the acceptance command of task Tn; fix the code, change the check only if it is wrong.\n"
                + "Files named in the output and the tasks that changed them: "
                + ("; ".join(f"{f} <- {', '.join(ts) or 'no task of this cycle'}" for f, ts in suspects.items()) or "none found")
                + (f"\nFiles changed in this cycle but not included (too large, ask for them by path if needed): {', '.join(omitted)}" if omitted else "")
                + "\nOutput patch file: fix.patch (against the current state: the cycle's patches are already applied)\n"
                + "Summaries (only if the role of a file changed): update ai/summaries/<path>.md for every file you change\n")
    plist = []
    if replace and (PATCHES / "merged.patch").exists():
        plist.append((PATCHES / "merged.patch", "ai/patches/merged.patch"))
    for t in (sus_tasks or ids):
        pf = PATCHES / f"{t}.patch"
        if pf.exists():
            plist.append((pf, f"ai/patches/{t}.patch"))
    if not plist and (PATCHES / "merged.patch").exists():
        plist.append((PATCHES / "merged.patch", "ai/patches/merged.patch"))
    if (PATCHES / "fix.patch").exists():
        plist.append((PATCHES / "fix.patch", "ai/patches/previous-fix.patch"))
    extras, _ = auto_context([f for f in files if (ROOT / f).is_file()])
    ctx = files + [f for f in extras if f not in files]
    dropped = [f for f in ctx if (ROOT / f).is_file() and (ROOT / f).stat().st_size > MAX_BYTES]
    ctx = [f for f in ctx if f not in dropped]
    text = "".join(f"$ {f['cmd']}   [{f['label']}, exit {f['rc']}]\n" + "\n".join(f["output"].splitlines()[-200:]) + "\n\n"
                   for f in failures)
    print("Fix archive:")
    for f, ts in suspects.items():
        print(f"  {f}  <- {', '.join(ts) if ts else 'not changed by this cycle'}")
    for o in owners:
        print(f"  check of {o} failed")
    if extras:
        meta += "Auto-added read-only context: " + ", ".join(extras) + "\n"
    make_zip("fix", "fix", ctx, meta, {"TEST_OUTPUT.txt": text, "TASKS.md": wave_text(tasks)}, patch_list=plist)
    allowed = set(files) | {TEST_CMD} | {sum_rel(f) for f in files}
    if replace:
        allowed |= allowed_for_merged(tasks)
        sidecar = {"merged.patch": sorted(allowed)}
    else:
        sidecar = {"fix.patch": sorted(allowed)}
    side = _allowed_side()
    side.update(sidecar)
    _save_allowed(side)
    fkb = packed_kb(ctx)
    if fkb > PACK_KB:
        print(f"  [LARGE: {fkb} KB of files]")
    if replace:
        print("Upload _packs/fix.zip to a new chat, message: Follow PROMPT.md.")
        print("Save its patch as ai/patches/merged.patch (it REPLACES the failed patch), then run:")
        print("python ai/ai.py integrate")
    else:
        print("Upload _packs/fix.zip to a new chat, message: Follow PROMPT.md. Save the patch as ai/patches/fix.patch,")
        print("apply it (git apply --recount ai/patches/fix.patch), then run: python ai/ai.py done")


def run_checks(tasks):
    """ai/test.cmd (one command per non-empty line, stop at the first failure)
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
        print("No ai/test.cmd and no Check: lines: nothing to run.")
    failures = []
    SKIPPED.clear()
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
            elif rc == SKIP_RC:
                print(f"  SKIPPED (exit {SKIP_RC}): the check could not run here (missing tool?); NOT verified")
                if out:
                    print("    " + "\n    ".join(out.splitlines()[-3:]))
            else:
                print("  FAILED (exit %d):" % rc)
                print("    " + "\n    ".join(out.splitlines()[-15:]))
        if rc == SKIP_RC:
            SKIPPED.append((label, cmd))
        elif rc != 0:
            failures.append({"label": label, "cmd": cmd, "rc": rc, "output": out, "task": t})
            if t is None:
                stop_tests = True  # remaining test.cmd lines are not run
    if SKIPPED:
        print(skipped_note(SKIPPED))
    return failures


def cmd_integrate(dry=False):
    """Apply the current wave patch, run its checks, and roll it back on failure."""
    if not TASKS.exists():
        sys.exit("nothing to integrate (no ai/TASKS.md)")
    tasks = parse_tasks()
    merged = PATCHES / "merged.patch"
    if merged.is_file():
        patch = merged
    elif len(tasks) == 1:
        patch = PATCHES / f"{next(iter(tasks))}.patch"
    else:
        sys.exit("merged.patch is missing; run python ai/ai.py next first")

    problems = validate_patch_file(patch, allowed_for_patch(patch, tasks), rel(patch))
    if problems:
        print(f"Refusing to integrate; problems with {rel(patch)}:")
        for p in problems:
            print("  - " + p)
        sys.exit("nothing was changed")

    if already_applied(patch):
        if dry:
            print(f"Dry run: {rel(patch)} is already applied; the checks would run unless a pass is "
                  "already recorded. Nothing was changed.")
            return
        record_applied(sorted(tasks), wave_patch_names(tasks))
        print(f"{rel(patch)} is already applied. Running wave checks...")
        failures = run_checks(tasks)
        if not failures:
            record_checks_passed(tasks)
            print("All checks passed." + (" (some were skipped, see above)" if SKIPPED else ""))
            print("Finish and archive with: python ai/ai.py done")
            return
        print("Checks failed on the already-applied patch; the patch stays applied.")
        print("Cycle not archived.")
        pack_fix(failures)
        print("(save the fix as ai/patches/fix.patch, apply it, then run: python ai/ai.py done)")
        sys.exit(1)

    check = subprocess.run(
        ["git", "apply", "--check", "--recount", str(patch)],
        cwd=ROOT, capture_output=True, text=True
    )
    if check.returncode:
        sys.exit("Integration pre-check failed; nothing was changed.\n" + (check.stderr or check.stdout).strip())

    if dry:
        print(f"Dry run: {rel(patch)} applies cleanly. Nothing was changed. It would change:")
        for f in sorted(patch_paths(patch) or []):
            print("  " + f)
        tc = CTX / "test.cmd"
        cmds = [x.strip() for x in tc.read_text(encoding="utf-8").splitlines()
                if x.strip() and not x.startswith("#")] if tc.exists() else []
        cmds += [v["check"] for v in tasks.values() if v["check"]]
        print("Then it would run: " + ("; ".join(cmds) if cmds else "(no checks)"))
        return

    pre = snapshot(patch_paths(patch) or [])
    applied = subprocess.run(
        ["git", "apply", "--recount", str(patch)],
        cwd=ROOT, capture_output=True, text=True
    )
    if applied.returncode:
        sys.exit("git apply failed; Git did not complete the patch application.\n" +
                 (applied.stderr or applied.stdout).strip())

    record_applied(sorted(tasks), wave_patch_names(tasks), pre)
    print(f"Applied {rel(patch)}. Running wave checks...")
    failures = run_checks(tasks)
    if not failures:
        record_checks_passed(tasks)
        print("All checks passed." + (" (some were skipped, see above)" if SKIPPED else ""))
        print("Finish and archive with: python ai/ai.py done")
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


def done_dry_run(tasks, commit):
    items, _ = read_plan()
    wave = min(i["wave"] for i in items)
    cur = [i for i in items if i["wave"] == wave]
    ids = sorted(int(i["id"][1:]) for i in cur)
    names = wave_patch_names(tasks)
    bad = [n for n in names if not (PATCHES / n).is_file() or not already_applied(PATCHES / n)]
    if bad:
        sys.exit("Dry run: not ready, these patches are not applied: " + ", ".join(bad))
    st = load_state()
    hashes = patch_hashes()
    checks_ok = (bool(hashes) and st.get("tasks") == sorted(tasks) and (st.get("checks") or {}) == hashes
                 and st.get("sig") == checks_signature(tasks))
    print(f"Dry run: wave {wave} ({', '.join(i['id'] for i in cur)}) is applied. Nothing was changed.")
    print("Checks: " + ("already passed for these patch hashes, would be skipped" if checks_ok else "would run again"))
    print(f"Would archive to ai/history/T{ids[0]}-T{ids[-1]}, update LOG.md, INDEX.md, counter.txt, TASKS.md")
    if commit:
        print("Would commit: " + ", ".join(git_paths_from_patches([PATCHES / n for n in names])))
        print("  message: " + f"Wave {wave}: " + "; ".join(f"{i['id']} {i['title']}" for i in cur))
    else:
        print("Would not commit (--no-commit).")


def cmd_done(skip_tests=False, commit=False, dry=False, allow_skipped=False):
    if not TASKS.exists():
        sys.exit("nothing to finish (no ai/TASKS.md)")
    tasks = parse_tasks()
    if dry:
        return done_dry_run(tasks, commit)
    if not verify_wave_applied(tasks):
        sys.exit(1)
    hashes = patch_hashes()
    st = load_state()
    checks_ok = (bool(hashes) and st.get("tasks") == sorted(tasks) and (st.get("checks") or {}) == hashes
                 and st.get("sig") == checks_signature(tasks))
    unverified = []
    if checks_ok:
        print("Checks already passed for exactly these patches and checks (recorded by integrate); skipping them.")
        unverified = norm_skipped(st.get("skipped"))
    else:
        if skip_tests:
            print("No integrate pass recorded for the current patch hashes; running the checks anyway.")
        failures = run_checks(tasks)
        if failures:
            print("Cycle not archived.")
            pack_fix(failures)
            print("(done skips the checks only after a passing integrate of exactly these patches)")
            sys.exit(1)
        unverified = list(SKIPPED)

    if unverified:
        print(skipped_note(unverified))
        if any(l != "tests" for l, _ in unverified):
            print("A Check: line of a task was skipped. Check lines are written by the AI: a script that "
                  f"always exits {SKIP_RC} would pass unnoticed.")
        if not allow_skipped:
            if not sys.stdin.isatty():
                sys.exit("Refusing to archive with unverified checks without a terminal "
                         "(run done interactively, or pass --allow-skipped).")
            if input("Archive the wave anyway? [y/N] ").strip().lower() not in {"y", "yes"}:
                sys.exit("Not archived. Run the skipped checks somewhere they can run, then run done again.")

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
        if unverified:
            f.write(f"! wave {wave}: {skipped_note(unverified)}\n")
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
    clean_packs()  # the archives of this wave are obsolete
    clean_caches()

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
            cmd = ["git", "commit", "-m", msg] + (["-m", skipped_note(unverified)] if unverified else [])
            r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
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
    print("Run: python ai/ai.py next")


def cmd_rollback(dry=False):
    """Undo the applied patches of the current wave (fix.patch first). Only before `done`."""
    if not TASKS.exists():
        sys.exit("nothing to roll back (no ai/TASKS.md); a wave that was already archived is undone with git revert")
    tasks = parse_tasks()
    cand = [PATCHES / n for n in wave_patch_names(tasks)]
    fp = PATCHES / "fix.patch"
    if fp.is_file():
        cand.append(fp)
    applied = [p for p in reversed(cand) if p.is_file() and already_applied(p)]
    if not applied:
        sys.exit("nothing to roll back: no patch of the current wave is applied")
    print("Patches to undo, in this order: " + ", ".join(rel(p) for p in applied))
    if dry:
        print("Dry run: nothing was changed.")
        return
    done = []
    for p in applied:
        r = subprocess.run(["git", "apply", "--reverse", "--recount", str(p)], cwd=ROOT,
                           capture_output=True, text=True)
        if r.returncode:
            for q in reversed(done):  # put back what was already undone
                subprocess.run(["git", "apply", "--recount", str(q)], cwd=ROOT, capture_output=True, text=True)
            sys.exit(f"Cannot undo {rel(p)}: " + ((r.stderr or r.stdout).strip().splitlines() or ["?"])[0]
                     + "\nNothing was changed (later edits to the same lines block the rollback; use git).")
        done.append(p)
    clear_state()
    print("Rolled back. The patch files stay in ai/patches: fix and run integrate again, or run replan.")


def log_task_lines(lines):
    out = []
    for n, ln in enumerate(lines):
        m = re.match(r"T(\d+) (.*?)(?: \(files: .*\))?$", ln)
        if m:
            out.append((n, int(m.group(1)), m.group(2)))
    return out


def cmd_compact():
    """Fold old LOG.md entries into one line per ten tasks. Per-file summaries in
    ai/summaries/<path>.md replace themselves in place, so they need no folding."""
    if TASKS.exists():
        sys.exit("compact works only when no plan is active (finish the waves or run replan first)")
    if PATCHES.is_dir() and list(PATCHES.glob("*.patch")):
        sys.exit("there are patches in ai/patches; finish them first")
    msgs = []
    if LOG.exists():
        lines = LOG.read_text(encoding="utf-8").splitlines()
        tl = log_task_lines(lines)
        old = tl[:-LOG_KEEP] if len(tl) > LOG_KEEP else []
        if old:
            drop = {n for n, _, _ in old}
            groups = {}
            for _, k, title in old:
                groups.setdefault((k - 1) // 10, []).append((k, title))
            head = []
            for g in sorted(groups):
                ks = [k for k, _ in groups[g]]
                head.append(f"T{min(ks)}-T{max(ks)} (compacted): " + "; ".join(t for _, t in groups[g]))
            rest = [ln for n, ln in enumerate(lines) if n not in drop]
            old_head = [ln for ln in rest if "(compacted):" in ln]
            rest = [ln for ln in rest if "(compacted):" not in ln]
            LOG.write_text("\n".join(old_head + head + rest) + "\n", encoding="utf-8")
            msgs.append(f"LOG.md: {len(old)} old task line(s) folded into {len(head)} line(s)")
    cmd_index()
    print("\n".join(msgs) if msgs else "nothing to compact")
    if msgs:
        print("Commit the result when you are happy: git add ai && git commit")


def cmd_replan():
    if not TASKS.exists():
        sys.exit("no plan (ai/TASKS.md)")
    items, backlog = read_plan()
    w = min(i["wave"] for i in items)
    if any((PATCHES / f"{i['id']}.patch").exists() for i in items if i["wave"] == w):
        sys.exit("patches of the current wave exist: finish it with done first (or delete them by hand)")
    lines = []
    for i in items:
        d = re.search(r"(?ms)^Do:\s*(.*?)(?=^(?:Files|Read|Check):|\Z)", i["text"])
        line = f"{i['title']} (was planned as {i['id']}): " + (" ".join(d.group(1).split())[:800] if d else "")
        if i["files"]:
            line += " | Files: " + ", ".join(i["files"])
        if i["read"]:
            line += " | Read: " + ", ".join(i["read"])
        if i["check"]:
            line += " | Check: " + i["check"]
        lines.append(line)
    body = re.sub(r"^## Backlog[ \t]*\n", "", backlog).strip()
    old = BACKLOG.read_text(encoding="utf-8").strip() if BACKLOG.exists() else ""
    BACKLOG.write_text("\n".join(lines + [body or old]).strip() + "\n", encoding="utf-8")
    TASKS.unlink()
    print(f"{len(items)} unfinished task(s) moved to BACKLOG.md. Run: python ai/ai.py next (it will plan again)")



def cmd_audit():
    """Pack the whole project for audit chats. The auditor changes no code."""
    if TASKS.exists():
        sys.exit("audit is allowed only when there is no active plan (finish the waves or run replan first)")
    if not PROJECT.exists():
        sys.exit("no ai/PROJECT.md: run python ai/ai.py next (initialization) before an audit")
    if not BACKLOG.exists():
        BACKLOG.write_text("", encoding="utf-8")  # the auditor compares BACKLOG.md with PROJECT.md
    cmd_index()
    chunks = chunk_project_files()
    print(f"Audit, {len(chunks)} archive(s) (the auditor changes no code and sends no patch):")
    cand = _candidate_files()
    drift = docs_drift(cand)
    syms = docs_symbol_drift(cand)
    stale = stale_summaries(cand)
    note = ("Machine-found hints, each still to be verified by reading:\n"
            + "".join(f"- {d} names `{t}`, which does not exist\n" for d, t in drift)
            + "".join(f"- {d} names `{t}`, which occurs in no source file\n" for d, t in syms)
            + "".join(f"- summary line for {p}, which does not exist\n" for p in stale)) \
        if (drift or syms or stale) else "No missing paths, names or summaries found.\n"
    print(f"Doc drift hints: {len(drift)} path(s), {len(syms)} name(s); stale summary lines: {len(stale)}")
    for i, ch in enumerate(chunks, 1):
        meta = f"Part {i} of {len(chunks)}\nOutput: findings report only (see PROMPT.md); NO patch.\n"
        make_zip(f"audit-{i}", "audit", ch, meta, {"DRIFT.txt": note})
    print("Upload each zip to a separate chat, message: Follow PROMPT.md.")
    print("Each finding ends with a one-line BACKLOG entry; copy the entries you approve into ai/BACKLOG.md yourself.")


if __name__ == "__main__":
    a = sys.argv[1:]
    if not a:
        sys.exit(__doc__)
    if a[0] == "next":
        cmd_next("--resummarize" in a)
    elif a[0] == "status":
        cmd_status()
    elif a[0] == "integrate":
        cmd_integrate("--dry-run" in a)
    elif a[0] == "done":
        cmd_done("--skip-tests" in a, "--no-commit" not in a, "--dry-run" in a, "--allow-skipped" in a)
    elif a[0] == "rollback":
        cmd_rollback("--dry-run" in a)
    elif a[0] == "clean":
        cmd_clean()
    elif a[0] == "compact":
        cmd_compact()
    elif a[0] == "replan":
        cmd_replan()
    elif a[0] == "index":
        print(f"{len(cmd_index())} file(s) without summary")
        for line in lint_summaries():
            print("  " + line)
    elif a[0] == "check":
        do_check(Path(a[1]) if len(a) > 1 else PATCHES / "merged.patch")
    elif a[0] == "audit":
        cmd_audit()
    else:
        sys.exit(__doc__)
