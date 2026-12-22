#!/bin/sh
# Regenerate re/capman_decomp.c from capman/Capman.exe with the names in docs/symbols.tsv.
# Usage: tools/ghidra/export.sh [--fresh]   (--fresh re-imports and re-analyses from scratch)
set -e
cd "$(dirname "$0")/../.."
AH=${GHIDRA_HEADLESS:-/opt/ghidra/support/analyzeHeadless}
mkdir -p ghidra re
if [ "$1" = "--fresh" ] || [ ! -d ghidra/capman.rep ]; then
    rm -rf ghidra/capman.gpr ghidra/capman.rep
    "$AH" ghidra capman -import capman/Capman.exe -scriptPath tools/ghidra \
        -postScript FixFtol.java -postScript TypeFloatConsts.java >/dev/null
fi
"$AH" ghidra capman -process Capman.exe -noanalysis -scriptPath tools/ghidra \
    -postScript ApplySymbols.java "$PWD/docs/symbols.tsv" \
    -postScript ExportDecompiled.java "$PWD/re/capman_decomp.c" 400000 500000 2>&1 |
    grep -E "ApplySymbols.java>|ExportDecompiled.java>|ERROR" || true
python3 -I tools/ghidra/inline_consts.py capman/Capman.exe re/capman_decomp.c
