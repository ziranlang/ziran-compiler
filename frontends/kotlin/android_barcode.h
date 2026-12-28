/* Resolve ZXing imports locally. Writers and readers share portable ZX image code. */
static Text barcode_type(Parser *p, Text n, Text imported) {
  static const char *const names[] = {"com.google.zxing.MultiFormatWriter",
                                      "com.google.zxing.qrcode.QRCodeWriter",
                                      "com.google.zxing.common.BitMatrix",
                                      "com.google.zxing.LuminanceSource",
                                      "com.google.zxing.PlanarYUVLuminanceSource",
                                      "com.google.zxing.BinaryBitmap",
                                      "com.google.zxing.common.HybridBinarizer",
                                      "com.google.zxing.qrcode.QRCodeReader",
                                      "com.google.zxing.oned.MultiFormatOneDReader",
                                      "com.google.zxing.BarcodeFormat",
                                      "com.google.zxing.DecodeHintType",
                                      NULL};
  if (imported && strncmp(imported, "com.google.zxing.", 17)) {
    return NULL;
  }
  for (int i = 0; names[i]; i++) {
    Text simple = strrchr(names[i], '.') + 1;
    if (imported
            ? !strcmp(names[i], imported)
            : (!strcmp(simple, n) &&
               has(p->wildcards, fmt(p, "%.*s", (int)(simple - names[i]), names[i])))) {
      p->barcode_used = 1;
      return fmt(p, "$KZ%s", simple);
    }
  }
  return NULL;
}

static const char android_barcode_support[] =
#include "barcode_symbols.h"
    ;
