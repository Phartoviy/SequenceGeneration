#!/usr/bin/env bash
set -euo pipefail

APP="./app"
THREADS=10
MAX_LEN=6
MODE_MAX=63

# размеры блоков алфавита (как в коде)
DIGITS=10
EN_LOWER=26
EN_UPPER=26
RU_LOWER=33
RU_UPPER=33
SPECIALS=30  # "!@#$%^&*()_+-=[]{}|;:',.<>?/`~"

# Если хотите ограничить время на 1 запуск (например 60s), раскомментируйте:
# TIMEOUT="timeout 60s"
TIMEOUT=""

mkdir -p logs

calc_base() {
  local mode="$1"
  local base=0
  (( (mode & 1)  != 0 )) && base=$((base + DIGITS))
  (( (mode & 2)  != 0 )) && base=$((base + EN_LOWER))
  (( (mode & 4)  != 0 )) && base=$((base + EN_UPPER))
  (( (mode & 8)  != 0 )) && base=$((base + RU_LOWER))
  (( (mode & 16) != 0 )) && base=$((base + RU_UPPER))
  (( (mode & 32) != 0 )) && base=$((base + SPECIALS))
  echo "$base"
}

tmpfile="$(mktemp)"
trap 'rm -f "$tmpfile"' EXIT

for mode in $(seq 1 "$MODE_MAX"); do
  base="$(calc_base "$mode")"
  [[ "$base" -le 0 ]] && continue

  for len in $(seq 1 "$MAX_LEN"); do
    echo "$base $len $mode" >> "$tmpfile"
  done
done

# сортировка: сначала меньший алфавит (base), затем меньшая длина (len)
sort -n -k1,1 -k2,2 "$tmpfile" | while read -r base len mode; do
  stamp="$(date +%Y%m%d_%H%M%S)"
  logfile="logs/m${mode}_b${base}_l${len}_t${THREADS}_${stamp}.log"

  echo "=== RUN (sequential) mode=$mode base=$base len=$len threads=$THREADS ==="
  echo "LOG: $logfile"

  start_epoch="$(date +%s)"

  # ВАЖНО: НЕТ '&' — значит запуск строго ПОСЛЕДОВАТЕЛЬНЫЙ.
  # Скрипт остановится здесь, пока программа не завершится.
  set +e
  {
    echo "START: $(date)"
    echo "CMD: $APP $mode $len $THREADS"
    if [[ -n "$TIMEOUT" ]]; then
      $TIMEOUT "$APP" "$mode" "$len" "$THREADS"
    else
      "$APP" "$mode" "$len" "$THREADS"
    fi
    rc=$?
    echo "RC: $rc"
    echo "END: $(date)"
    exit "$rc"
  } >"$logfile" 2>&1
  rc=$?
  set -e

  end_epoch="$(date +%s)"
  dur=$((end_epoch - start_epoch))

  if [[ $rc -ne 0 ]]; then
    echo "!!! FAIL rc=$rc (duration ${dur}s). Смотри лог: $logfile"
    # если хотите продолжать даже при ошибках — закомментируйте следующую строку:
    exit $rc
  else
    echo "OK (duration ${dur}s)"
  fi

done

echo "Готово. Все запуски выполнены последовательно. Логи в ./logs"
