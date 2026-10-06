# Sourced by setup.sh/run.sh: environment shared by all training scripts.
# shellcheck shell=bash

# s25py (the in-process game bridge used by train_ppo.py) only loads into the CPython version it
# was compiled for -- pick that interpreter for every `uv run --script`.
_s25py_so="$(ls "$BUILD_DIR"/lib/s25py.cpython-*.so 2>/dev/null | head -n1 || true)"
if [[ -z "$_s25py_so" ]]; then
    echo "No s25py module in $BUILD_DIR/lib -- run full_training/setup.sh first" >&2
    return 1 2>/dev/null || exit 1
fi
_tag="$(basename "$_s25py_so" | sed -E 's/^s25py\.cpython-([0-9])([0-9]+)-.*/\1.\2/')"
export UV_PYTHON="$(command -v "python$_tag" || echo "$_tag")"
export PYTHONUNBUFFERED=1   # live, ordered logs when stdout is a file
export PATH="$HOME/.local/bin:$PATH"
unset _s25py_so _tag
