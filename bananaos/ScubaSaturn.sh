#!/bin/sh
# ScubaSaturn: dual-screen Sega Saturn emulator for BananaOS (Anbernic RG DS).
# Starts the installed version (/data/banana/scubasaturn/current).
R=/data/banana/scubasaturn
V=$(cat "$R/current" 2>/dev/null)
[ -f "$R/runtime/$V/run.py" ] || V=$(cat "$R/previous" 2>/dev/null)
exec python3 "$R/runtime/$V/run.py" "$@"
