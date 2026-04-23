#!/bin/sh
set -eu

URL_DEFAULT="http://www.ipdeny.com/ipblocks/data/countries/ru.zone"
DEST_DEFAULT="/etc/vpn-router/ru-cidrs.txt"

URL="${1:-$URL_DEFAULT}"
DEST="${2:-$DEST_DEFAULT}"

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT INT TERM

RAW="$TMP_DIR/ru.zone"
CLEAN="$TMP_DIR/ru-cidrs.txt"

if command -v curl >/dev/null 2>&1; then
  curl -fsSL --connect-timeout 10 --max-time 60 "$URL" -o "$RAW"
elif command -v wget >/dev/null 2>&1; then
  wget -qO "$RAW" "$URL"
else
  echo "need curl or wget to download: $URL" >&2
  exit 2
fi

# Keep only IPv4 CIDR lines. This intentionally ignores any headers/comments.
awk '
  $0 ~ /^[0-9]{1,3}(\.[0-9]{1,3}){3}\/[0-9]{1,2}$/ { print $0 }
' "$RAW" > "$CLEAN"

COUNT="$(wc -l < "$CLEAN" | tr -d " ")"
if [ "$COUNT" -lt 100 ]; then
  echo "downloaded list looks too small ($COUNT lines), refusing to update: $URL" >&2
  exit 3
fi

install -d "$(dirname "$DEST")"
install -m 0644 "$CLEAN" "$DEST"
echo "updated $DEST ($COUNT CIDRs) from $URL" >&2
