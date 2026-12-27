#ifndef ZIRAN_C99_ACCOUNTS_H
#define ZIRAN_C99_ACCOUNTS_H
#include <__identity.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Android's built-in database precedes the generated OEM, app and isolated
 * ranges. The order is observable via getpwent and getgrent. These records
 * agree across the pinned API 35 i686 and x86_64 Bionic archives. */
struct __c_aid {
  unsigned id;
  const char *name;
};
static const struct __c_aid __c_aids[] = {
    {0, "root"},
    {1, "daemon"},
    {2, "bin"},
    {3, "sys"},
    {1000, "system"},
    {1001, "radio"},
    {1002, "bluetooth"},
    {1003, "graphics"},
    {1004, "input"},
    {1005, "audio"},
    {1006, "camera"},
    {1007, "log"},
    {1008, "compass"},
    {1009, "mount"},
    {1010, "wifi"},
    {1011, "adb"},
    {1012, "install"},
    {1013, "media"},
    {1014, "dhcp"},
    {1015, "sdcard_rw"},
    {1016, "vpn"},
    {1017, "keystore"},
    {1018, "usb"},
    {1019, "drm"},
    {1020, "mdnsr"},
    {1021, "gps"},
    {1023, "media_rw"},
    {1024, "mtp"},
    {1026, "drmrpc"},
    {1027, "nfc"},
    {1028, "sdcard_r"},
    {1029, "clat"},
    {1030, "loop_radio"},
    {1031, "mediadrm"},
    {1032, "package_info"},
    {1033, "sdcard_pics"},
    {1034, "sdcard_av"},
    {1035, "sdcard_all"},
    {1036, "logd"},
    {1037, "shared_relro"},
    {1038, "dbus"},
    {1039, "tlsdate"},
    {1040, "mediaex"},
    {1041, "audioserver"},
    {1042, "metrics_coll"},
    {1043, "metricsd"},
    {1044, "webserv"},
    {1045, "debuggerd"},
    {1046, "mediacodec"},
    {1047, "cameraserver"},
    {1048, "firewall"},
    {1049, "trunks"},
    {1050, "nvram"},
    {1051, "dns"},
    {1052, "dns_tether"},
    {1053, "webview_zygote"},
    {1054, "vehicle_network"},
    {1055, "media_audio"},
    {1056, "media_video"},
    {1057, "media_image"},
    {1058, "tombstoned"},
    {1059, "media_obb"},
    {1060, "ese"},
    {1061, "ota_update"},
    {1062, "automotive_evs"},
    {1063, "lowpan"},
    {1064, "hsm"},
    {1065, "reserved_disk"},
    {1066, "statsd"},
    {1067, "incidentd"},
    {1068, "secure_element"},
    {1069, "lmkd"},
    {1070, "llkd"},
    {1071, "iorapd"},
    {1072, "gpu_service"},
    {1073, "network_stack"},
    {1074, "gsid"},
    {1075, "fsverity_cert"},
    {1076, "credstore"},
    {1077, "external_storage"},
    {1078, "ext_data_rw"},
    {1079, "ext_obb_rw"},
    {1080, "context_hub"},
    {1081, "virtualizationservice"},
    {1082, "artd"},
    {1083, "uwb"},
    {1084, "thread_network"},
    {1085, "diced"},
    {1086, "dmesgd"},
    {1087, "jc_weaver"},
    {1088, "jc_strongbox"},
    {1089, "jc_identitycred"},
    {1090, "sdk_sandbox"},
    {1091, "security_log_writer"},
    {1092, "prng_seeder"},
    {1093, "uprobestats"},
    {1094, "cros_ec"},
    {1095, "mmd"},
    {2000, "shell"},
    {2001, "cache"},
    {2002, "diag"},
    {3001, "net_bt_admin"},
    {3002, "net_bt"},
    {3003, "inet"},
    {3004, "net_raw"},
    {3005, "net_admin"},
    {3006, "net_bw_stats"},
    {3007, "net_bw_acct"},
    {3009, "readproc"},
    {3010, "wakelock"},
    {3011, "uhid"},
    {3012, "readtracefs"},
    {3013, "virtualmachine"},
    {9997, "everybody"},
    {9998, "misc"},
    {9999, "nobody"},
    {65534, "overflowuid"},
};
#define __C_AID_COUNT (sizeof __c_aids / sizeof __c_aids[0])

/* Only selected system services have a corresponding per-user ID. */
static inline int __c_secondary_aid(unsigned id) {
  return id == 1000 || id == 1001 || id == 1002 || id == 1007 || id == 1027 ||
         id == 1068 || id == 1073 || id == 2000;
}

static inline int __c_oem_aid(unsigned id) {
  return (id >= 2900 && id < 3000) || (id >= 5000 && id < 6000);
}

/* 100000 IDs per user. Each app has a matching primary group, three
 * storage groups and a shared group independent of the user number. */
static inline int __c_aid_name(unsigned id, int group, char *name) {
  unsigned user = id / 100000, local = id % 100000, number = local % 10000;
  if (local < 10000 || local == 65534) {
    if (user && !__c_secondary_aid(local)) {
      return ENOENT;
    }
    if (__c_oem_aid(id)) {
      snprintf(name, 32, "oem_%u", id);
      return 0;
    }
    for (size_t i = 0; i < __C_AID_COUNT; i++) {
      if (__c_aids[i].id == local) {
        if (user) {
          snprintf(name, 32, "u%u_%s", user, __c_aids[i].name);
        } else {
          strcpy(name, __c_aids[i].name);
        }
        return 0;
      }
    }
    return ENOENT;
  }
  if (local < 20000) {
    snprintf(name, 32, "u%u_a%u", user, number);
  } else if (local >= 90000) {
    snprintf(name, 32, "u%u_i%u", user, number);
  } else if (group && local < 50000) {
    const char *suffix = local < 30000 ? "cache" : local < 40000 ? "ext" : "ext_cache";
    snprintf(name, 32, "u%u_a%u_%s", user, number, suffix);
  } else if (group && !user && local < 60000) {
    snprintf(name, 32, "all_a%u", number);
  } else {
    return ENOENT;
  }
  return 0;
}

static inline int __c_aid_decimal(const char **text, unsigned *value) {
  const char *p = *text;
  if (*p < '0' || *p > '9') {
    return ENOENT;
  }
  unsigned v = 0;
  do {
    v = 10 * v + (*p++ - '0');
    if (v >= 100000) {
      return ENOENT;
    }
  } while (*p >= '0' && *p <= '9');
  *text = p;
  *value = v;
  return 0;
}

static inline int __c_aid_number(const char *p, int group, unsigned *result) {
  unsigned user = 0, number = 0;
  for (size_t i = 0; i < __C_AID_COUNT; i++) {
    if (!strcmp(p, __c_aids[i].name)) {
      *result = __c_aids[i].id;
      return 0;
    }
  }
  if (!strncmp(p, "oem_", 4)) {
    p += 4;
    if (__c_aid_decimal(&p, &number) || *p || !__c_oem_aid(number)) {
      return ENOENT;
    }
  } else if (group && !strncmp(p, "all_a", 5)) {
    p += 5;
    if (__c_aid_decimal(&p, &number) || *p || number >= 10000) {
      return ENOENT;
    }
    number += 50000;
  } else {
    if (*p++ != 'u' || __c_aid_decimal(&p, &user) || *p++ != '_') {
      return ENOENT;
    }
    if ((*p == 'a' || *p == 'i') && p[1] >= '0' && p[1] <= '9') {
      int isolated = *p++ == 'i';
      if (__c_aid_decimal(&p, &number)) {
        return ENOENT;
      }
      if (!*p) {
        number += isolated ? 90000 : 10000;
      } else if (group && !isolated && !strcmp(p, "_cache")) {
        number += 20000;
      } else if (group && !isolated && !strcmp(p, "_ext")) {
        number += 30000;
      } else if (group && !isolated && !strcmp(p, "_ext_cache")) {
        number += 40000;
      } else {
        return ENOENT;
      }
      if (number >= 100000) {
        return ENOENT;
      }
    } else {
      if (!user) {
        return ENOENT;
      }
      for (size_t i = 0; i < __C_AID_COUNT; i++) {
        if (__c_secondary_aid(__c_aids[i].id) && !strcmp(p, __c_aids[i].name)) {
          number = __c_aids[i].id;
          break;
        }
      }
      if (!number) {
        return ENOENT;
      }
    }
  }
  uint64_t full = (uint64_t)user * 100000 + number;
  if (full > UINT32_MAX) {
    return ENOENT;
  }
  *result = (unsigned)full;
  return 0;
}

/* Enumeration walks the built-ins, the two OEM ranges, app records and
 * isolated records. Additional storage groups are absent from passwd. */
static inline unsigned __c_aid_next(unsigned index, int group) {
  if (index < __C_AID_COUNT) {
    return __c_aids[index].id;
  }
  index -= __C_AID_COUNT;
  if (index < 100) {
    return 2900 + index;
  }
  if (index < 1100) {
    return 5000 + index - 100;
  }
  index -= 1100;
  unsigned ordinary = group ? 50000 : 10000;
  return index < ordinary ? 10000 + index : 90000 + index - ordinary;
}
#endif
