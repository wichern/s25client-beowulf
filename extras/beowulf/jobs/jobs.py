#!/usr/bin/env python3
"""Shutdown-safe job runner for long Beowulf runs (benchmarks, datasets, training).

The training PC is shared and may be shut down at any time, so every long-running step goes
through this runner:

    ./jobs/jobs.py run <name> [--workers N] [-e KEY=VAL ...] -- <command> [args...]
    ./jobs/jobs.py status                 # table of all jobs
    ./jobs/jobs.py stop [<name> ...]      # graceful stop (SIGINT, then SIGTERM), default: all running
    ./jobs/jobs.py resume [<name> ...]    # re-run every job that isn't done, default: all
    ./jobs/jobs.py log <name>             # print the job's log path

Each job lives in `.tmp/jobs/<name>/`: `job.json` (command, cwd, env; written once), `status.json`
(state, pid, timestamps, heartbeat, exit code; rewritten atomically) and `log` (appended across
resumes). The command runs detached (own session, survives the shell or a closed terminal) at low
priority (`nice 19`, idle I/O class), so the PC stays usable for other people.

**The command itself must be resumable.** Re-running it after a stop or power-off has to continue
where it left off instead of starting over (`benchmark.py --skip-existing`, `train_ppo.py
--resume`, `full_training/run.sh` stage markers, ...). A job that was `running` when the machine
went down shows up as `interrupted` (stale heartbeat, dead pid) and `resume` restarts it.

After every job ends, `analysis/progress_dashboard.py` is run (best effort) to refresh the
progress page.

Exit codes of the command: 0 -> done, otherwise failed. A requested stop -> stopped. Only the
Python standard library is used, so this works without `uv`.
"""
from __future__ import annotations

import argparse
import json
import os
import signal
import shutil
import subprocess
import sys
import threading
import time
from datetime import datetime, timezone
from pathlib import Path

BEOWULF_DIR = Path(__file__).resolve().parent.parent
JOBS_DIR = BEOWULF_DIR / ".tmp" / "jobs"
DASHBOARD = BEOWULF_DIR / "analysis" / "progress_dashboard.py"
HEARTBEAT_S = 30
STALE_S = 3 * HEARTBEAT_S
STOP_GRACE_S = 600
DASHBOARD_EVERY_S = 60  # give PPO time to finish its iteration and write the checkpoint


# Default memory cap per job (WSL has ~15 GB; leave room for the desktop and other jobs).
DEFAULT_MEM_MAX = "10G"

def now() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


def write_json_atomic(path: Path, data: dict) -> None:
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(json.dumps(data, indent=2) + "\n")
    os.replace(tmp, path)


def read_json(path: Path) -> dict:
    try:
        return json.loads(path.read_text())
    except (OSError, ValueError):
        return {}


def pid_alive(pid: int | None) -> bool:
    if not pid:
        return False
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    return True


def effective_state(status: dict) -> str:
    """The recorded state, except that a 'running' job whose supervisor is gone is 'interrupted'."""
    state = status.get("state", "unknown")
    if state == "starting":
        return state
    if state in ("running", "stopping") and not pid_alive(status.get("supervisor_pid")):
        return "interrupted"
    return state


def job_dirs(names: list[str] | None) -> list[Path]:
    if names:
        dirs = [JOBS_DIR / n for n in names]
        for d in dirs:
            if not (d / "job.json").exists():
                sys.exit(f"unknown job: {d.name}")
        return dirs
    return sorted(d for d in JOBS_DIR.glob("*") if (d / "job.json").exists())


def refresh_dashboard() -> None:
    if DASHBOARD.exists():
        subprocess.run([sys.executable, str(DASHBOARD)], cwd=BEOWULF_DIR,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)


# --- supervisor (runs detached, one per job) ----------------------------------------------------

def supervise(job_dir: Path) -> int:
    job = read_json(job_dir / "job.json")
    status_path = job_dir / "status.json"
    status = read_json(status_path)
    status.update(state="running", supervisor_pid=os.getpid(), started=now(), heartbeat=now(),
                  ended=None, exit_code=None)
    status["runs"] = status.get("runs", 0) + 1
    write_json_atomic(status_path, status)

    # Unbuffered Python output, so the log (and the dashboard's "last log line") stays current.
    env = dict(os.environ, PYTHONUNBUFFERED="1", **job.get("env", {}))
    if job.get("workers"):
        env.setdefault("JOBS", str(job["workers"]))
    def lower_priority() -> None:
        os.setpgrp()  # own process group so stop() can signal the whole tree
        os.nice(19)

    cmd = job["cmd"]
    if subprocess.run(["which", "ionice"], stdout=subprocess.DEVNULL, check=False).returncode == 0:
        cmd = ["ionice", "-c3"] + cmd
    # Memory cap for the whole job (all its processes), so it can't push the shared PC / WSL into
    # swapping or the OOM killer: the job's own processes get killed instead. Older job.json files
    # have no "mem_max" and get the default.
    mem_max = job.get("mem_max", DEFAULT_MEM_MAX)
    if mem_max and mem_max != "0" and shutil.which("systemd-run"):
        probe = subprocess.run(["systemd-run", "--user", "--scope", "-q", "true"],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)
        if probe.returncode == 0:
            cmd = ["systemd-run", "--user", "--scope", "-q", "-p", f"MemoryMax={mem_max}",
                   "-p", "MemorySwapMax=0"] + cmd
    with open(job_dir / "log", "ab") as log:
        log.write(f"\n===== [{now()}] run {status['runs']}: {' '.join(job['cmd'])}\n".encode())
        log.flush()
        child = subprocess.Popen(cmd, cwd=job["cwd"], env=env, stdout=log, stderr=subprocess.STDOUT,
                                 stdin=subprocess.DEVNULL, preexec_fn=lower_priority)
    status.update(child_pid=child.pid)
    write_json_atomic(status_path, status)

    done = threading.Event()
    lock = threading.Lock()

    def heartbeat() -> None:
        beats = 0
        while not done.wait(HEARTBEAT_S):
            with lock:
                if done.is_set():
                    return
                st = read_json(status_path)
                st["heartbeat"] = now()
                write_json_atomic(status_path, st)
            beats += 1
            # Keep the progress page current while the job runs (every DASHBOARD_EVERY_S).
            if beats % max(1, DASHBOARD_EVERY_S // HEARTBEAT_S) == 0:
                refresh_dashboard()

    threading.Thread(target=heartbeat, daemon=True).start()
    # The supervisor ignores SIGINT/SIGTERM itself: stop() signals the child's process group and
    # the supervisor records the outcome once the child has exited.
    signal.signal(signal.SIGINT, signal.SIG_IGN)
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    rc = child.wait()
    with lock:
        done.set()

    st = read_json(status_path)
    stop_requested = (job_dir / "stop_requested").exists()
    st.update(state="stopped" if stop_requested else ("done" if rc == 0 else "failed"),
              exit_code=rc, ended=now(), heartbeat=now(), child_pid=None)
    write_json_atomic(status_path, st)
    (job_dir / "stop_requested").unlink(missing_ok=True)
    refresh_dashboard()
    return rc


def launch(job_dir: Path) -> None:
    (job_dir / "stop_requested").unlink(missing_ok=True)
    # The supervisor owns status.json from here on (it records its own pid), so don't write it
    # again after starting it; wait briefly until it has taken over.
    status = read_json(job_dir / "status.json")
    status.update(state="starting", supervisor_pid=None, heartbeat=now())
    write_json_atomic(job_dir / "status.json", status)
    sup = subprocess.Popen([sys.executable, str(Path(__file__).resolve()), "_supervise", str(job_dir)],
                           stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                           stderr=open(job_dir / "supervisor.log", "ab"), start_new_session=True)
    for _ in range(50):
        if read_json(job_dir / "status.json").get("supervisor_pid") == sup.pid:
            break
        time.sleep(0.1)
    print(f"started {job_dir.name} (supervisor pid {sup.pid}), log: {job_dir / 'log'}")


# --- commands -----------------------------------------------------------------------------------

def cmd_run(args: argparse.Namespace) -> None:
    if not args.cmd:
        sys.exit("missing command after --")
    job_dir = JOBS_DIR / args.name
    if (job_dir / "job.json").exists():
        state = effective_state(read_json(job_dir / "status.json"))
        if state in ("running", "stopping"):
            sys.exit(f"{args.name} is already running")
        if not args.replace:
            sys.exit(f"{args.name} exists ({state}); use 'resume {args.name}', or --replace to "
                     f"redefine its command")
    job_dir.mkdir(parents=True, exist_ok=True)
    env = dict(kv.split("=", 1) for kv in args.env)
    write_json_atomic(job_dir / "job.json", {"name": args.name, "cmd": args.cmd, "cwd": os.getcwd(),
                                             "env": env, "workers": args.workers, "mem_max": args.mem_max,
                                             "created": now()})
    launch(job_dir)


def cmd_resume(args: argparse.Namespace) -> None:
    started = 0
    for d in job_dirs(args.names):
        state = effective_state(read_json(d / "status.json"))
        if state == "done" and not args.names:
            continue
        if state in ("running", "stopping"):
            print(f"{d.name}: already running")
            continue
        if state == "failed" and not args.names and not args.failed:
            print(f"{d.name}: failed, not resumed (name it explicitly or pass --failed)")
            continue
        launch(d)
        started += 1
    if not started:
        print("nothing to resume")


def cmd_stop(args: argparse.Namespace) -> None:
    targets = []
    for d in job_dirs(args.names):
        st = read_json(d / "status.json")
        if effective_state(st) in ("running", "stopping") and st.get("child_pid"):
            (d / "stop_requested").touch()
            st["state"] = "stopping"
            write_json_atomic(d / "status.json", st)
            try:
                os.killpg(st["child_pid"], signal.SIGINT)
                print(f"{d.name}: SIGINT sent, waiting for a clean checkpoint ...")
                targets.append(d)
            except ProcessLookupError:
                pass
    deadline = time.time() + args.timeout
    while targets and time.time() < deadline:
        targets = [d for d in targets if effective_state(read_json(d / "status.json")) == "stopping"]
        time.sleep(2)
    for d in targets:
        st = read_json(d / "status.json")
        print(f"{d.name}: still running after {args.timeout}s, sending SIGTERM")
        try:
            os.killpg(st["child_pid"], signal.SIGTERM)
        except (ProcessLookupError, TypeError):
            pass
    if not args.names and not targets:
        print("all jobs stopped")


def cmd_serve(args: argparse.Namespace) -> None:
    """Serve .tmp/progress/ (the dashboard) on localhost; from Windows: http://localhost:PORT
    (WSL forwards localhost). Runs as the job 'dashboard', so `resume` restarts it after a reboot."""
    refresh_dashboard()
    job_dir = JOBS_DIR / "dashboard"
    state = effective_state(read_json(job_dir / "status.json")) if (job_dir / "job.json").exists() else "none"
    if state in ("running", "starting") and not args.restart:
        print(f"already serving: http://localhost:{args.port}/ (--restart to restart)")
        return
    if state in ("running", "starting"):
        st = read_json(job_dir / "status.json")
        try:
            os.killpg(st["child_pid"], signal.SIGTERM)
        except (ProcessLookupError, TypeError, KeyError):
            pass
        time.sleep(2)
    job_dir.mkdir(parents=True, exist_ok=True)
    write_json_atomic(job_dir / "job.json", {
        "name": "dashboard", "cwd": str(BEOWULF_DIR), "env": {}, "workers": None, "created": now(),
        "cmd": [sys.executable, str(BEOWULF_DIR / "analysis" / "serve_dashboard.py"), "--host", args.host,
                "--port", str(args.port)]})
    launch(job_dir)
    print(f"progress page: http://localhost:{args.port}/")


def cmd_status(_args: argparse.Namespace) -> None:
    rows = []
    for d in job_dirs(None):
        st = read_json(d / "status.json")
        rows.append((d.name, effective_state(st), str(st.get("runs", 0)), st.get("started") or "",
                     st.get("heartbeat") or "", "" if st.get("exit_code") is None else str(st["exit_code"])))
    if not rows:
        print("no jobs")
        return
    head = ("job", "state", "runs", "started (UTC)", "heartbeat (UTC)", "exit")
    widths = [max(len(r[i]) for r in rows + [head]) for i in range(len(head))]
    for r in [head] + rows:
        print("  ".join(c.ljust(w) for c, w in zip(r, widths)))


def main() -> None:
    if len(sys.argv) == 3 and sys.argv[1] == "_supervise":
        sys.exit(supervise(Path(sys.argv[2])))
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)
    p = sub.add_parser("run", help="define and start a job")
    p.add_argument("name")
    p.add_argument("--workers", type=int, default=None, help="exported as JOBS for the command")
    p.add_argument("-e", "--env", action="append", default=[], metavar="KEY=VAL")
    p.add_argument("--replace", action="store_true", help="overwrite an existing job's definition")
    p.add_argument("--mem-max", default=DEFAULT_MEM_MAX,
                   help=f"memory cap of the whole job, systemd syntax (default {DEFAULT_MEM_MAX}; 0 = none)")
    p.set_defaults(func=cmd_run)
    p = sub.add_parser("resume", help="restart jobs that aren't done")
    p.add_argument("names", nargs="*")
    p.add_argument("--failed", action="store_true", help="also restart failed jobs")
    p.set_defaults(func=cmd_resume)
    p = sub.add_parser("stop", help="gracefully stop running jobs")
    p.add_argument("names", nargs="*")
    p.add_argument("--timeout", type=int, default=STOP_GRACE_S)
    p.set_defaults(func=cmd_stop)
    p = sub.add_parser("status", help="list jobs")
    p.set_defaults(func=cmd_status)
    p = sub.add_parser("serve", help="serve the progress page on http://localhost:PORT (as a job, survives the shell)")
    p.add_argument("--port", type=int, default=8765)
    p.add_argument("--host", default="0.0.0.0", help="0.0.0.0 = also reachable from the LAN (phone), see README")
    p.add_argument("--restart", action="store_true")
    p.set_defaults(func=cmd_serve)
    p = sub.add_parser("log", help="print a job's log path")
    p.add_argument("name")
    p.set_defaults(func=lambda a: print(JOBS_DIR / a.name / "log"))
    # Everything after the first "--" is the job's command, verbatim (argparse.REMAINDER would also
    # swallow the runner's own options).
    argv = sys.argv[1:]
    cmd = []
    if "--" in argv:
        split = argv.index("--")
        argv, cmd = argv[:split], argv[split + 1:]
    args = ap.parse_args(argv)
    args.cmd = cmd
    JOBS_DIR.mkdir(parents=True, exist_ok=True)
    args.func(args)


if __name__ == "__main__":
    main()
