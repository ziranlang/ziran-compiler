/* The memory that the shaders for the machine code of C share. machine/rules_gpu.c binds
 * the buffers in this order. machine/rules.c has the same names for the processor. */
#extension GL_GOOGLE_include_directive : require
#include "machine_layout.glsl"

layout(local_size_x = 64) in;
layout(push_constant) uniform Push { uint first, count, mode; } push;
layout(set = 0, binding = 0) readonly buffer Items { uint items[]; };
layout(set = 0, binding = 1) readonly buffer Sizes { uint sizes[]; };
layout(set = 0, binding = 2) buffer NewSizes { uint new_sizes[]; };
layout(set = 0, binding = 3) buffer Notes { uint notes[]; };
layout(set = 0, binding = 4) buffer Relocations { uint relocations[]; };
layout(set = 0, binding = 5) buffer Code { uint code[]; };
layout(set = 0, binding = 6) buffer Wrong { uint wrong; }; /* the first item without rules */

#define mode push.mode
#include "machine_rules.glsl"
