#!/bin/sh
command -v python3 >/dev/null || { echo "The editor needs Python 3 with Tk. Install Python 3 and python3-tk first." >&2; exit 1; }
exec python3 "$(dirname "$0")/open_arena.py" "$@"
