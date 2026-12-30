/* The text and its files, for the shaders that read characters. */
#ifndef ZIRAN_GPU_C99_TEXT
#define ZIRAN_GPU_C99_TEXT
#include "c99_layout.glsl"

layout(constant_id = 0) const uint CHUNK = C99_CHUNK;

layout(std430, set = 0, binding = 0) readonly buffer Text {
  uint text[];
};

/* Where each file starts and ends, and the file of each chunk. */
layout(std430, set = 0, binding = 1) readonly buffer Files {
  uvec2 files[];
};

layout(std430, set = 0, binding = 2) readonly buffer Chunks {
  uint chunk_files[];
};

uint loaded_at = 0xffffffffu, loaded = 0u;

uint character(uint at) {
  uint word = at >> 2;
  if (word != loaded_at) {
    loaded = text[word];
    loaded_at = word;
  }
  return bitfieldExtract(loaded, int(at & 3u) * 8, 8);
}
#endif
