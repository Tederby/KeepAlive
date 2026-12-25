#!/usr/bin/env bash
set -euo pipefail

BINARY_PATH="build-linux/keepalive"
WORKLOAD_OBJ_PATH=""
MAX_SIZE_MB=5
REQUIRE_STATIC_STDLIB=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        --binary)
            BINARY_PATH="$2"
            shift 2
            ;;
        --workload-obj)
            WORKLOAD_OBJ_PATH="$2"
            shift 2
            ;;
        --max-size-mb)
            MAX_SIZE_MB="$2"
            shift 2
            ;;
        --require-static-stdlib)
            REQUIRE_STATIC_STDLIB=1
            shift
            ;;
        *)
            echo "[FAIL] Unknown argument: $1" >&2
            exit 2
            ;;
    esac
done

if [[ ! -f "$BINARY_PATH" ]]; then
    echo "[FAIL] Binary not found: $BINARY_PATH" >&2
    exit 1
fi

SIZE_BYTES=$(stat -c%s "$BINARY_PATH")
MAX_BYTES=$((MAX_SIZE_MB * 1024 * 1024))
SIZE_MB=$(awk -v b="$SIZE_BYTES" 'BEGIN { printf "%.3f", b / (1024 * 1024) }')

echo "[INFO] Binary: $BINARY_PATH"
echo "[INFO] Size: $SIZE_BYTES bytes ($SIZE_MB MB)"

if (( SIZE_BYTES >= MAX_BYTES )); then
    echo "[FAIL] Binary size ($SIZE_MB MB) exceeds limit ($MAX_SIZE_MB MB)." >&2
    exit 1
fi
echo "[PASS] Size is under $MAX_SIZE_MB MB."

MAGIC=$(od -An -tx1 -N4 "$BINARY_PATH" | tr -d ' \n')
if [[ "$MAGIC" != "7f454c46" ]]; then
    echo "[FAIL] Invalid ELF header magic: $MAGIC" >&2
    exit 1
fi
echo "[PASS] Valid ELF binary header."

if command -v readelf >/dev/null 2>&1; then
    NEEDED_LIBS=$(readelf -d "$BINARY_PATH" | awk '/\(NEEDED\)/ { gsub(/\[|\]/, "", $5); print $5 }')
    NEEDED_CSV=$(echo "$NEEDED_LIBS" | paste -sd ',' - | sed 's/,/, /g')
    echo "[INFO] Shared library dependencies: ${NEEDED_CSV:-none}"

    if (( REQUIRE_STATIC_STDLIB == 1 )); then
        if echo "$NEEDED_LIBS" | grep -qE 'libstdc\+\+|libgcc_s'; then
            echo "[FAIL] Non-static C++/GCC runtime dependency detected in portable release build." >&2
            exit 1
        fi
        echo "[PASS] libstdc++ and libgcc are statically linked."
    fi
else
    echo "[WARN] readelf not found; skipped ELF NEEDED audit."
fi

if [[ -n "$WORKLOAD_OBJ_PATH" ]]; then
    if [[ ! -f "$WORKLOAD_OBJ_PATH" ]]; then
        echo "[FAIL] Workload object not found: $WORKLOAD_OBJ_PATH" >&2
        exit 1
    fi
    if command -v objdump >/dev/null 2>&1; then
        if objdump -d "$WORKLOAD_OBJ_PATH" | grep -qiE 'ymm|zmm|vfmadd|vpxor'; then
            echo "[FAIL] Vectorized AVX/FMA instructions detected in workload object." >&2
            exit 1
        fi
        echo "[PASS] Zero AVX/FMA instructions in workload object."
    else
        echo "[WARN] objdump not found; skipped workload codegen audit."
    fi
fi

echo "[PASS] All Linux binary checks succeeded."
