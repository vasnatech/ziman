#ifndef ZIMAN_NATIVE_IMAGE_H
#define ZIMAN_NATIVE_IMAGE_H

/* Registers the codec natives behind lib/graphics/image.zm: the CRC PNG checks every chunk with,
 * PNG's row filtering in both directions (with every colour type, bit depth and Adam7), and a JPEG
 * decoder (baseline, extended and progressive Huffman; grey, YCbCr, RGB, CMYK and YCCK) and
 * baseline encoder. Called once from main() before interpret() runs.
 *
 * Pure C with nothing but libc and libm under it, so it builds everywhere the interpreter does,
 * wasm32 included. src/native_image.c says why these are natives at all. */
void native_image_register(void);

#endif
