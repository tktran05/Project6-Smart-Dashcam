#!/usr/bin/env bash
# Vẽ tất cả sơ đồ UML (*.puml) ra ảnh PNG và SVG trong thư mục models/uml/out/
# Cần cài trước:  sudo apt install -y plantuml
set -e
cd "$(dirname "$0")"
command -v plantuml >/dev/null || { echo "Chưa có plantuml. Chạy: sudo apt install -y plantuml"; exit 1; }
mkdir -p out
plantuml -charset UTF-8 -tpng -o out ./*.puml
plantuml -charset UTF-8 -tsvg -o out ./*.puml
ls -1 out
