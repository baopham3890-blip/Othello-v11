#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
g++ -O3 -std=c++17 -DNDEBUG arena_selfplay.cpp -lpthread -o arena_selfplay
echo "Running V10 Reproducible Arena (d5 vs d3, 2 threads, book ON)..."
./arena_selfplay --mode-a 5 --ms-a 120 --mode-b 3 --ms-b 40 --threads 2 --pairs 5 --book 1
