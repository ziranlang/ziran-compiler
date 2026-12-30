/* The memory that the machine code shaders share. gpu/x86_gpu.c binds the buffers in
 * this order. See x86_layout.glsl for the words and x86_rules.glsl for the work. */
#extension GL_GOOGLE_include_directive : require
#include "x86_layout.glsl"

layout(local_size_x = 64) in;
layout(push_constant) uniform Push {
  uint first, count, mode, item_count, code_base, data_base;
} push;
layout(set = 0, binding = 0) readonly buffer Items { uint items[]; };
layout(set = 0, binding = 1) readonly buffer Functions { uint functions[]; };
layout(set = 0, binding = 2) buffer Labels { uint labels[]; };
layout(set = 0, binding = 3) buffer Depths { uint depths[]; };
layout(set = 0, binding = 4) buffer Writers { uint writers[]; };
layout(set = 0, binding = 5) buffer Needs { uint needs[]; };
layout(set = 0, binding = 6) buffer RegisterNeeds { uint register_needs[]; };
layout(set = 0, binding = 7) buffer Uses { uint uses[]; };
layout(set = 0, binding = 8) buffer Homes { uint homes[]; };
layout(set = 0, binding = 9) buffer Facts { uint facts[]; };
layout(set = 0, binding = 10) readonly buffer Sizes { uint sizes[]; };
layout(set = 0, binding = 11) buffer NewSizes { uint new_sizes[]; };
layout(set = 0, binding = 12) buffer Code { uint code[]; };

#define mode push.mode
#define item_count push.item_count
#define code_base push.code_base
#define data_base push.data_base
#define COUNT_BITS(x) uint(bitCount(x))
#include "x86_rules.glsl"
