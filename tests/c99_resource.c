#include <zx.h>
#include <stdio.h>

int main(void) {
  Value atlas = zx_import("ziran/icons/assets/ui.webp", "default");
  Value catalog = zx_import("ziran/icons/icons.c", "zx_icons_catalog");
  Value lookup = zx_import("ziran/icons/icons.c", "zx_icons_by_name");
  Value rows = zx_call(catalog, atlas);
  Value home = zx_call(lookup, rows, "home");
  if (!zx_equal(zx_get(atlas, "mime"), "image/webp") ||
      !zx_equal(zx_get(home, "image"),
                zx_import("ziran/icons/assets/ui.webp", "default")) ||
      !zx_equal(zx_get(home, "id"), 14)) {
    return 1;
  }
  printf("%d icons, home 14, image/webp\n", (int)zx_length(rows));
  return 0;
}
