# QR fixtures

`symbols.txt` holds ten whole QR symbols written by **libqrencode** (`qrencode` 4.1.1), an encoder
independent of `lib/graphics/qr.zm`. `tests/stdlib/qr_test.zm` encodes the same input at the same
level and version and requires every module to match -- which also pins the mask each symbol
chooses, because the mask is part of the matrix and the penalty score is what picks it.

`generate.sh` writes the file and is the record of how: `./generate.sh > symbols.txt`.

| case | what it covers |
|---|---|
| `01234567`, 1-M, numeric | ISO/IEC 18004's own worked example |
| `HELLO WORLD`, 1-Q, alphanumeric | the example every tutorial works through |
| two `otpauth://` links, 6-M and 7-L | authenticator provisioning; version 7 is the first with version information |
| Turkish, Russian and Chinese text, 3-M | byte mode carrying UTF-8 |
| 174 alphanumerics, 10-H | the first version with a wider character count |
| 501 digits, 14-Q | numeric mode across many blocks |
| 1125 bytes, 27-M | the second widening of the count, filled to the last byte |
| 1500 bytes, 32-L | the version whose alignment spacing is the exception in the formula |
| 1273 bytes, 40-H | the largest symbol, full, 81 blocks |

**Why libqrencode and not ZXing, for the mask.** Encoders differ in how they score the third
penalty rule (finder look-alikes), so two correct encoders can choose different masks for the same
data, and both symbols read. ZXing disregards the quiet zone and patterns wider than one module per
unit; libqrencode reads the rule as the standard words it, which is what `qr.zm` does. With the
mask forced to ZXing's choice, the two agree module for module as well.
