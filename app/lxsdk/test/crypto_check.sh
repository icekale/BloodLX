#!/bin/bash
# Differential test of lx_crypto.c against openssl (AES) and md5sum (MD5). Prints one line per check, then a summary.
# usage: test/crypto_check.sh   (run from app/lxsdk, after: clang -std=c17 -O2 -o /tmp/crypto_tool test/crypto_tool.c native/lx_crypto.c -lm)
set -euo pipefail
cd "$(dirname "$0")/.."
tool=${CRYPTO_TOOL:-/tmp/crypto_tool}
fail=0
pass=0
check() {
  if [ "$1" = "$2" ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL $3"; echo "  want $2"; echo "  got  $1"; fi
}
hexof() { head -c "$1" /dev/urandom | xxd -p | tr -d '\n'; }

# MD5 over lengths that cross the padding boundaries (55, 56, 63, 64, 119, 120, 128).
for n in $(seq 0 130); do
  d=$(hexof "$n")
  want=$(printf '%s' "$d" | xxd -r -p | md5sum | cut -d' ' -f1)
  check "$("$tool" md5 "$d")" "$want" "md5 len=$n"
done

# SHA-1 over the same lengths, against openssl.
for n in $(seq 0 130); do
  d=$(hexof "$n")
  want=$(printf '%s' "$d" | xxd -r -p | openssl dgst -sha1 | awk '{print $NF}')
  check "$("$tool" sha1 "$d")" "$want" "sha1 len=$n"
done

# AES encrypt and decrypt against openssl, for 128, 192 and 256 bit keys, ECB and CBC, several lengths.
for bits in 128 192 256; do
  kl=$((bits / 8))
  for mode in ecb cbc; do
    for n in 0 1 15 16 17 31 32 33 100; do
      key=$(hexof "$kl")
      iv=$(hexof 16)
      d=$(hexof "$n")
      if [ "$mode" = cbc ]; then
        ivarg=$iv
        want=$(printf '%s' "$d" | xxd -r -p | openssl enc -aes-$bits-cbc -K "$key" -iv "$iv" | xxd -p | tr -d '\n')
      else
        ivarg=-
        want=$(printf '%s' "$d" | xxd -r -p | openssl enc -aes-$bits-ecb -K "$key" | xxd -p | tr -d '\n')
      fi
      check "$("$tool" enc "$mode" "$key" "$ivarg" "$d")" "$want" "aes-$bits-$mode enc len=$n"
      ct=$want
      check "$("$tool" dec "$mode" "$key" "$ivarg" "$ct")" "$d" "aes-$bits-$mode dec len=$n"
    done
  done
done

# A wrong padding byte must be refused, not decrypted into garbage.
bad=$("$tool" dec ecb 00000000000000000000000000000000 - 00000000000000000000000000000000)
check "$bad" "ERR" "dec refuses bad padding"

echo "passed $pass, failed $fail"
[ "$fail" -eq 0 ]
