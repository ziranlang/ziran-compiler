#ifndef ZIRAN_ANDROID_FDSAN_H
#define ZIRAN_ANDROID_FDSAN_H
#include <stdint.h>

/* Android descriptor-owner tags are local values. No descriptor is adopted. */
enum android_fdsan_owner_type {
  ANDROID_FDSAN_OWNER_TYPE_GENERIC_00 = 0,
  ANDROID_FDSAN_OWNER_TYPE_FILE,
  ANDROID_FDSAN_OWNER_TYPE_DIR,
  ANDROID_FDSAN_OWNER_TYPE_UNIQUE_FD,
  ANDROID_FDSAN_OWNER_TYPE_SQLITE,
  ANDROID_FDSAN_OWNER_TYPE_FILEINPUTSTREAM,
  ANDROID_FDSAN_OWNER_TYPE_FILEOUTPUTSTREAM,
  ANDROID_FDSAN_OWNER_TYPE_RANDOMACCESSFILE,
  ANDROID_FDSAN_OWNER_TYPE_PARCELFILEDESCRIPTOR,
  ANDROID_FDSAN_OWNER_TYPE_ART_FDFILE,
  ANDROID_FDSAN_OWNER_TYPE_DATAGRAMSOCKETIMPL,
  ANDROID_FDSAN_OWNER_TYPE_SOCKETIMPL,
  ANDROID_FDSAN_OWNER_TYPE_ZIPARCHIVE,
  ANDROID_FDSAN_OWNER_TYPE_NATIVE_HANDLE,
  ANDROID_FDSAN_OWNER_TYPE_PARCEL,
  ANDROID_FDSAN_OWNER_TYPE_GENERIC_FF = 255
};

static inline uint64_t
android_fdsan_create_owner_tag(enum android_fdsan_owner_type type, uint64_t value) {
  if (!value) {
    return 0;
  }
  return ((uint64_t)type << 56) | (value & 0x00ffffffffffffffULL);
}

static inline uint64_t android_fdsan_get_tag_value(uint64_t tag) {
  /* Recover the sign-extended address from its low 56 bits. */
  uint64_t bits = tag & 0x00ffffffffffffffULL;
  if (bits & 0x0080000000000000ULL) {
    bits |= 0xff00000000000000ULL;
  }
  return bits;
}

static inline const char *android_fdsan_get_tag_type(uint64_t tag) {
  static const char *const names[] = {"native object of unknown type",
                                      "FILE*",
                                      "DIR*",
                                      "unique_fd",
                                      "sqlite",
                                      "FileInputStream",
                                      "FileOutputStream",
                                      "RandomAccessFile",
                                      "ParcelFileDescriptor",
                                      "ART FdFile",
                                      "DatagramSocketImpl",
                                      "SocketImpl",
                                      "ZipArchive",
                                      "native_handle_t",
                                      "Parcel"};
  unsigned kind = (unsigned)(tag >> 56);
  if (kind == ANDROID_FDSAN_OWNER_TYPE_GENERIC_FF) {
    return "Java object of unknown type";
  }
  return kind < sizeof(names) / sizeof(names[0]) ? names[kind] : names[0];
}
#endif
