/* What a stretch of text does to the mode: a mode for each mode before it, four bits
 * each. */
#ifndef ZIRAN_GPU_C99_MODE
#define ZIRAN_GPU_C99_MODE
#include "c99_layout.glsl"

const uvec2 KEEPS = uvec2(0x76543210u, 0x00000a98u);

uint mode_after(uvec2 change, uint mode) {
  return bitfieldExtract(mode < 8u ? change.x : change.y, int(mode & 7u) * 4, 4);
}

uvec2 join(uvec2 first, uvec2 second) {
  uvec2 result = uvec2(0u);
  for (uint mode = 0u; mode < 8u; mode++) {
    result.x |= mode_after(second, mode_after(first, mode)) << (mode * 4u);
  }
  for (uint mode = 8u; mode < MODES; mode++) {
    result.y |= mode_after(second, mode_after(first, mode)) << (mode * 4u - 32u);
  }
  return result;
}
#endif
