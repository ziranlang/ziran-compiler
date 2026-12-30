/* What the primitives share. A workgroup handles one block of consecutive items.
 *
 * Vulkan does not say which local index an invocation of a subgroup has, so an item's
 * place is counted from the subgroup's number and the invocation's place in it. The device
 * runs these shaders in full subgroups, which makes `lane` 0 to LANES - 1, each once. */
#extension GL_KHR_shader_subgroup_basic : require
#extension GL_KHR_shader_subgroup_arithmetic : require
#extension GL_KHR_shader_subgroup_ballot : require

#define LANES 256u
#define EACH 4u /* items of one lane */
#define BLOCK (LANES * EACH)
#define SUBGROUPS 64u /* most in a workgroup, with subgroups of four */
#define NO_BUFFER 0xffffffffu

layout(local_size_x = 256) in;

uint lane() {
  return gl_SubgroupID * gl_SubgroupSize + gl_SubgroupInvocationID;
}
