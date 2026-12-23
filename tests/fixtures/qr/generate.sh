#!/bin/bash
# Regenerates symbols.txt from libqrencode's command-line encoder, the independent reference
# tests/stdlib/qr_test.zm compares lib/graphics/qr.zm against. Written with qrencode 4.1.1.
#
#     tests/fixtures/qr/generate.sh > tests/fixtures/qr/symbols.txt
#
# Each case is `== <level> <version> <mode>`, the text on the next line, then the symbol's rows
# with no quiet zone, `#` dark and `.` light. `byte` passes `-8` (one byte-mode segment); `auto`
# lets qrencode choose, which is used only for input that is all digits or all alphanumeric, where
# its choice is a single segment of that mode.
set -euo pipefail
command -v qrencode >/dev/null || { echo "generate.sh: needs qrencode" >&2; exit 1; }

# The filler text: deterministic, so a regeneration reproduces the file byte for byte.
filler() { # <length> <alphabet>
    awk -v n="$1" -v a="$2" 'BEGIN { s = 7; for (i = 0; i < n; i++) { s = (s * 1103515245 + 12345) % 2147483648; printf "%s", substr(a, int(s / 65536) % length(a) + 1, 1) } }'
}

case_() { # <level> <version> <mode> <text>
    local flag=()
    [ "$3" = byte ] && flag=(-8)
    echo "== $1 $2 $3"
    printf '%s\n' "$4"
    qrencode "${flag[@]}" -t ASCII -m 0 -l "$1" -v "$2" -- "$4" | sed 's/##/#/g; s/  /./g'
}

lower='abcdefghijklmnopqrstuvwxyz0123456789:/?&=.'
upper='ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 $%*+-./:'

# ISO/IEC 18004's own worked example, and the alphanumeric one every tutorial uses.
case_ M 1 auto "01234567"
case_ Q 1 auto "HELLO WORLD"
# Authenticator provisioning links: version 6, and version 7, the first with version information.
case_ M 6 byte "otpauth://totp/Example:alice@google.com?secret=JBSWY3DPEHPK3PXP&issuer=Example"
case_ L 7 byte "otpauth://totp/Example%20Health:ada%40example.com?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ&issuer=Example%20Health&algorithm=SHA1&digits=6&period=30"
# Text beyond ASCII, carried as its UTF-8 bytes.
case_ M 3 byte "şeker İstanbul — Привет 你好"
# The character count widens at versions 10 and 27; version 32 is the one whose alignment step is
# not the formula's usual rounding; version 40 is the largest, filled to the last byte.
case_ H 10 auto "$(filler 174 "$upper" | sed 's/^ /A/; s/ $/Z/')"
case_ Q 14 auto "1$(filler 500 0123456789)"
case_ M 27 byte "$(filler 1125 "$lower")"
case_ L 32 byte "$(filler 1500 "$lower")"
case_ H 40 byte "$(filler 1273 "$lower")"
