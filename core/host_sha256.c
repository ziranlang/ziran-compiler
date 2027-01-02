/* ziran cc cannot yet compile the x86 SHA intrinsics. Build this one entry
 * point with the bootstrap compiler so self-hosted library records use the
 * same runtime CPU dispatch and portable implementation as release builds. */
#include "../../zx/sha256.h"

void compiler_host_sha256(const char *data, size_t length, char digest[65]) {
  zx_sha256_hex(data, length, digest);
}
