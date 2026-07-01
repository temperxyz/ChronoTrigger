#!/usr/bin/env bash

set -e

pkill -f "/bin/arbiter" 2>/dev/null || true
pkill -f "/bin/hip" 2>/dev/null || true
pkill -f "/bin/asp" 2>/dev/null || true

echo "Chrono Rift processes stopped."
