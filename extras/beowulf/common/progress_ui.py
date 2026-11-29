"""Live htop-style per-worker + overall progress display, built on the ``textual`` package.

Used by extras/beowulf/data/generate_replays.py and generate_dataset.py, which both run several
game / replay-data-extraction processes in parallel and want a live overview: one progress bar per worker
slot (like htop's per-core CPU meters), plus one overall progress bar across all jobs.

The textual App runs in its own background thread with its own asyncio event loop; worker
threads only ever touch widgets via ``App.call_from_thread``, which is the officially supported
way to update a running textual app from another thread.
"""
from __future__ import annotations

import sys
import threading
import time
from typing import Callable

from textual.app import App, ComposeResult
from textual.containers import Horizontal, Vertical
from textual.widgets import Footer, Label, ProgressBar


class _ProgressApp(App):
    """Minimal textual app: one row per worker slot, plus an "Overall" row on top."""

    CSS = """
    Screen {
        layout: vertical;
    }
    .row {
        height: 1;
        margin: 0 1;
    }
    .row-label {
        width: 14;
    }
    .row-status {
        width: 20;
        padding-left: 1;
    }
    #overall-row {
        margin-bottom: 1;
        text-style: bold;
    }
    """

    def __init__(self, num_slots: int, total_jobs: int):
        super().__init__()
        self.num_slots = num_slots
        self.total_jobs = total_jobs
        self.ready = threading.Event()

    def compose(self) -> ComposeResult:
        with Vertical():
            with Horizontal(classes="row", id="overall-row"):
                yield Label("Overall", classes="row-label")
                yield ProgressBar(total=max(self.total_jobs, 1), show_eta=False, id="overall-bar")
                yield Label("0/%d" % self.total_jobs, classes="row-status", id="overall-status")
            for i in range(self.num_slots):
                with Horizontal(classes="row", id=f"row-{i}"):
                    yield Label(f"worker {i:>2}", classes="row-label", id=f"label-{i}")
                    yield ProgressBar(total=100, show_eta=False, id=f"bar-{i}")
                    yield Label("idle", classes="row-status", id=f"status-{i}")
        yield Footer()

    def on_mount(self) -> None:
        self.ready.set()


class ProgressUI:
    """Thread-safe live display: one progress bar per worker slot, plus an overall progress bar
    across all jobs, rendered with ``textual``. Because textual installs signal handlers, its
    app must run on the *main* thread; use :meth:`run` to drive the UI there while your actual
    work (which may call start_slot/update_slot/finish_slot from any number of worker threads)
    runs in a background thread. Updates are marshalled onto the app's event loop via
    ``call_from_thread``."""

    def __init__(self, num_slots: int, total_jobs: int, bar_width: int = 30, interval: float = 0.2):
        # bar_width/interval are kept for backwards-compatible call sites but are no longer used
        # directly; textual redraws reactively whenever a widget changes.
        del bar_width, interval
        self._total_jobs = total_jobs
        self._app = _ProgressApp(num_slots, total_jobs)
        self._lock = threading.Lock()
        self._completed = 0
        self._failed = 0
        # Without a terminal (nohup, `| tee`, CI) textual can't render: print one line per finished job.
        self._plain = not sys.stdout.isatty()
        self._labels: dict = {}
        self._t0 = time.time()

    def run(self, work_fn: Callable[[], None]) -> None:
        """Run the textual UI on the calling (main) thread while executing ``work_fn`` in a
        background thread. Blocks until ``work_fn`` returns, then tears down the UI and prints a
        final one-line summary. Re-raises any exception raised by ``work_fn``."""
        if self._plain:
            work_fn()
            print(f"Completed {self._completed}/{self._total_jobs} (failed={self._failed})", flush=True)
            return

        error: list[BaseException] = []

        def _worker() -> None:
            self._app.ready.wait(timeout=10)
            try:
                work_fn()
            except BaseException as exc:  # noqa: BLE001 - re-raised on the calling thread below
                error.append(exc)
            finally:
                if self._app.is_running:
                    try:
                        self._app.call_from_thread(self._app.exit)
                    except Exception:
                        pass

        thread = threading.Thread(target=_worker, daemon=True)
        thread.start()
        self._app.run()
        thread.join()
        print(f"Completed {self._completed}/{self._total_jobs} (failed={self._failed})")
        if error:
            raise error[0]

    def start_slot(self, slot: int, label: str) -> None:
        if self._plain:
            with self._lock:
                self._labels[slot] = label
            return

        def _update() -> None:
            self._app.query_one(f"#label-{slot}", Label).update(f"worker {slot:>2}")
            self._app.query_one(f"#status-{slot}", Label).update(label)
            self._app.query_one(f"#bar-{slot}", ProgressBar).update(total=100, progress=0)

        self._safe_call(_update)

    def update_slot(self, slot: int, fraction: float) -> None:
        fraction = 0.0 if fraction is None else max(0.0, min(1.0, fraction))

        def _update() -> None:
            self._app.query_one(f"#bar-{slot}", ProgressBar).update(progress=fraction * 100)

        self._safe_call(_update)

    def finish_slot(self, slot: int, success: bool) -> None:
        with self._lock:
            self._completed += 1
            if not success:
                self._failed += 1
            completed, failed = self._completed, self._failed
            label = self._labels.pop(slot, "")
        if self._plain:
            print(f"[{completed}/{self._total_jobs}, failed={failed}, {time.time() - self._t0:.0f}s] "
                  f"{'done' if success else 'FAILED'}: {label}", flush=True)
            return

        def _update() -> None:
            self._app.query_one(f"#bar-{slot}", ProgressBar).update(total=100, progress=0)
            self._app.query_one(f"#status-{slot}", Label).update("idle")
            self._app.query_one("#overall-bar", ProgressBar).update(progress=completed)
            self._app.query_one("#overall-status", Label).update(
                f"{completed}/{self._total_jobs}  failed={failed}"
            )

        self._safe_call(_update)

    def _safe_call(self, fn) -> None:
        if not self._app.is_running:
            return
        try:
            self._app.call_from_thread(fn)
        except Exception:
            # Best-effort UI update; never let display glitches break the actual work.
            pass
