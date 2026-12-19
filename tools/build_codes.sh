#!/bin/sh
# Rebuilds firmware/src/codes.h and firmware/src/tv_codes.h from their sources, pinned to the
# commits they were built from, so the output matches the files in the repo.
#
#   sh tools/build_codes.sh
set -e
TVBG=1e4e4296ed6a503d153348c1060f478d977cfef8      # shirriff/Arduino-TV-B-Gone
IRDB=677dcea60a8bcfb4071062bbb6bf518768505628      # Lucaslhm/Flipper-IRDB
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

curl -sfo "$work/WORLD_IR_CODES.h" "https://raw.githubusercontent.com/shirriff/Arduino-TV-B-Gone/$TVBG/WORLD_IR_CODES.h"
git clone -q --filter=blob:none --no-checkout https://github.com/Lucaslhm/Flipper-IRDB.git "$work/irdb"
git -C "$work/irdb" sparse-checkout set TVs
git -C "$work/irdb" checkout -q "$IRDB"

python3 tools/convert_codes.py "$work/WORLD_IR_CODES.h" firmware/src/codes.h
python3 tools/label_codes.py "$work/WORLD_IR_CODES.h" "$work/irdb/TVs" > firmware/src/tv_codes.h
