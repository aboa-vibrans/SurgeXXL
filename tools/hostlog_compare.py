#!/usr/bin/env python3
"""Compare two host event logs (host_events.log, docs/HOST_EVENTS.md) step by step: the MARKs (pad hits) of the
written procedure line them up; times and sequence numbers are left out.

    python3 tools/hostlog_compare.py A.log B.log            the last session of each
    python3 tools/hostlog_compare.py A.log B.log --session 2 [--session-b 1]   sessions counted from 1
    python3 tools/hostlog_compare.py A.log                  one log, step by step
    --full   every line in its order (runs folded); --raw   every line as it came
    --skip-b 16,17   B left out the procedure's steps 16 and 17: its later MARKs are renumbered to line up
    --extra-b 5      B's MARK 5 was a stray pad hit: its lines join the step before (--skip-a, --extra-a: for A)

By default a step is what MPC did and where the plugin ended: MPC's sets and the engine's verdicts in their order,
then "reported" (each parameter the plugin reported, at its last value, sorted). Left out: when MPC read a value and
the order of the plugin's reports, which depend on timing (two runs on one VM differ in them).

A drag sends many sets, and how many depends on the finger and the device: a run of sets of one parameter is folded
into one line "N times, first -> last" (--raw: not). The drag's values differ between devices; what to compare is
the shape: who sends what, and what UNDO and REDO set.
"""
import difflib
import signal
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

LINE = re.compile(r"^\d{6}\s+[\d.]+\s+(.*)$")
EV = re.compile(r"^(MPC>set|MPC read|plug>MPC)\s+(\S+)\s+(?:\(\s*\d+\)\s+)?(\S+)\s+(.*?)\s+was (\S+)$")


def sessions(path):
    """[(header lines, body lines)], a session per "========" header"""
    out = []
    with open(path, errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            if line.startswith("======== "):
                out.append(([line], []))
            elif not out:
                continue
            elif not out[-1][1] and not LINE.match(line):
                out[-1][0].append(line)
            else:
                out[-1][1].append(line)
    return out


def steps(body, raw=False, full=False):
    """{mark: [normalized lines]}; mark 0: before the first pad hit"""
    res, cur = {0: []}, 0
    for line in body:
        m = LINE.match(line)
        if not m:
            continue
        s = m.group(1)
        mk = re.match(r"-+ MARK (\d+) -+", s)
        if mk:
            cur = int(mk.group(1))
            res[cur] = []
            continue
        res[cur].append(re.sub(r" \( ?\d+\)", "", " ".join(s.split()), count=1) if EV.match(" ".join(s.split()))
                        else " ".join(s.split()))
    if raw:
        return res
    for k, lines in res.items():
        res[k] = fold(lines) if full else shape(lines)
    return res


def shape(lines):
    """MPC's sets, the engine's verdicts and the notes in order, then the plugin's reports' last values, sorted"""
    acts, told = [], {}
    for s in lines:
        m = EV.match(s)
        if not m:
            acts.append(s)
        elif m.group(1) == "plug>MPC":
            told[m.group(2)] = "%s %s" % (m.group(3), m.group(4))
        elif m.group(1) == "MPC>set":
            acts.append(s)
    acts = [a for a in fold(acts)]
    return acts + ["reported %s %s" % (k, v) for k, v in sorted(told.items())]


def fold(lines):
    out, run = [], None

    def flush():
        if run:
            who, key, first, last, n, was = run
            out.append("%s %s %s was %s" % (who, key, first, was) if n == 1 else
                       "%s %s  %d times, %s -> %s (was %s)" % (who, key, n, first, last, was))

    for s in lines:
        m = EV.match(s)
        if m:
            who, key, v, meaning = m.group(1), m.group(2), m.group(3), m.group(4)
            if run and run[0] == who and run[1] == key:
                run[3], run[4] = "%s %s" % (v, meaning), run[4] + 1
                continue
            flush()
            run = [who, key, "%s %s" % (v, meaning), None, 1, m.group(5)]
            run[3] = run[2]
            continue
        flush()
        run = None
        out.append(s)
    flush()
    return out


def remap(st, skip, extra):
    """a log's MARKs renumbered as the procedure's steps: extra (stray pad hits, the log's own numbers) join the
    step before; skip (procedure steps the log left out) are left empty"""
    out, step = {}, 0
    for n in sorted(st):
        if n and n in extra:
            out.setdefault(step, []).extend(st[n])
            continue
        if n:
            step += 1
            while step in skip:
                step += 1
        out[step] = list(st[n])
    return out


def step_text(n):
    try:
        import hostlog_procedure as hp
        return hp.STEPS[n - 1][0] if 1 <= n <= len(hp.STEPS) else ""
    except Exception:
        return ""


def pick(path, idx):
    ss = sessions(path)
    if not ss:
        sys.exit("%s: no session (no \"========\" header)" % path)
    return ss[idx - 1] if idx else ss[-1]


def main():
    a = sys.argv[1:]
    raw, full = "--raw" in a, "--full" in a
    sa = int(a[a.index("--session") + 1]) if "--session" in a else 0
    sb = int(a[a.index("--session-b") + 1]) if "--session-b" in a else sa
    files = [x for i, x in enumerate(a) if not x.startswith("--") and not (i and a[i - 1].startswith(("--session",
                                                                                                    "--skip", "--extra")))]

    def nums(opt):
        return sorted(int(n) for n in a[a.index(opt) + 1].split(",")) if opt in a else []
    if not files or len(files) > 2:
        sys.exit(__doc__)
    logs = [pick(f, sa if i == 0 else sb) for i, f in enumerate(files)]
    for f, (head, _) in zip(files, logs):
        print("== %s" % f)
        for h in head[1:6]:
            print("   " + h)
    st = [remap(steps(body, raw, full), nums("--skip-" + w), nums("--extra-" + w))
          for (_, body), w in zip(logs, "ab")]
    marks = sorted(set().union(*[s.keys() for s in st]))
    same = 0
    for n in marks:
        title = "MARK %d  %s" % (n, step_text(n)) if n else "before the first pad hit"
        if len(st) == 1:
            print("\n-- %s" % title)
            for line in st[0].get(n, []):
                print("   " + line)
            continue
        la, lb = st[0].get(n), st[1].get(n)
        if la == lb:
            same += 1
            print("\n-- %s: the same (%d lines)" % (title, len(la)))
            continue
        print("\n-- %s: differs%s" % (title, "" if la is not None and lb is not None else
                                         " (only in %s)" % (files[0] if lb is None else files[1])))
        for d in difflib.unified_diff(la or [], lb or [], files[0], files[1], n=2, lineterm=""):
            if d.startswith(("---", "+++")):
                continue
            print("   " + d)
    if len(st) == 2:
        print("\n%d of %d steps the same" % (same, len(marks)))


if __name__ == "__main__":
    signal.signal(signal.SIGPIPE, signal.SIG_DFL)
    main()
