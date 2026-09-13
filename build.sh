#!/usr/bin/env bash
# Biên dịch mọi thứ vào build/ với CÙNG một bộ cờ. Chạy từ thư mục bot-cpp (Git Bash).
#   ./build.sh            client + arena
#   ./build.sh tests      tám bộ test, rồi chạy luôn
#   ./build.sh tools      selfplay_setup, fuel_trace, do_nhan, kiem_doihinh, tls_probe, ws_probe, ws_echo
#   ./build.sh all
set -euo pipefail
cd "$(dirname "$0")"
CXX=${CXX:-g++}
FLAGS="-std=c++17 -O3 -Wall -Wextra -Isrc -static-libgcc -static-libstdc++"
NET="-lws2_32 -lsecur32 -lcrypt32"   # bắt buộc cho net/ws.hpp (RFC 6455) và net/tls.hpp (Schannel)
mkdir -p build/tests build/tools
what=${1:-main}
build_main() {
  echo "[client]"; $CXX $FLAGS -o build/client.exe src/client/main.cpp $NET
  echo "[arena]";  $CXX $FLAGS -o build/arena.exe  src/arena/arena.cpp
}
build_tests() {
  for t in tests/test_*.cpp; do
    n=$(basename "$t" .cpp); echo "[$n]"
    $CXX $FLAGS -o "build/tests/$n.exe" "$t"
  done
  for e in build/tests/test_*.exe; do echo "--- $e"; "$e" | tail -1; done
}
build_tools() {
  for t in selfplay_setup fuel_trace do_nhan kiem_doihinh; do
    [ -f tools/$t.cpp ] || continue; echo "[$t]"; $CXX $FLAGS -o build/tools/$t.exe tools/$t.cpp
  done
  for t in tls_probe ws_probe ws_echo; do
    [ -f tools/$t.cpp ] || continue; echo "[$t]"; $CXX $FLAGS -o build/tools/$t.exe tools/$t.cpp $NET
  done
}
case "$what" in
  main)  build_main ;;
  tests) build_tests ;;
  tools) build_tools ;;
  all)   build_main; build_tests; build_tools ;;
  *) echo "usage: ./build.sh [main|tests|tools|all]"; exit 1 ;;
esac
