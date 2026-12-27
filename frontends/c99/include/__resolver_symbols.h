#ifndef ZIRAN_RESOLVER_SYMBOLS_H
#define ZIRAN_RESOLVER_SYMBOLS_H
#include <stdio.h>
#include <strings.h>

/* The exported tables are ordered, including aliases and the code returned
 * on a failed lookup. Keep the labels and spellings observed in API 35. */
struct res_sym {
  int number;
  const char *name, *humanname;
};
static const struct res_sym __p_class_syms[] = {
    {1, "IN", NULL},     {3, "CH", NULL},    {3, "CHAOS", NULL},  {4, "HS", NULL},
    {4, "HESIOD", NULL}, {255, "ANY", NULL}, {254, "NONE", NULL}, {1, NULL, NULL},
};
static const struct res_sym __p_type_syms[] = {
    {1, "A", "address"},
    {2, "NS", "name server"},
    {3, "MD", "mail destination (deprecated)"},
    {4, "MF", "mail forwarder (deprecated)"},
    {5, "CNAME", "canonical name"},
    {6, "SOA", "start of authority"},
    {7, "MB", "mailbox"},
    {8, "MG", "mail group member"},
    {9, "MR", "mail rename"},
    {10, "NULL", "null"},
    {11, "WKS", "well-known service (deprecated)"},
    {12, "PTR", "domain name pointer"},
    {13, "HINFO", "host information"},
    {14, "MINFO", "mailbox information"},
    {15, "MX", "mail exchanger"},
    {16, "TXT", "text"},
    {17, "RP", "responsible person"},
    {18, "AFSDB", "DCE or AFS server"},
    {19, "X25", "X25 address"},
    {20, "ISDN", "ISDN address"},
    {21, "RT", "router"},
    {22, "NSAP", "nsap address"},
    {23, "NSAP_PTR", "domain name pointer"},
    {24, "SIG", "signature"},
    {25, "KEY", "key"},
    {26, "PX", "mapping information"},
    {27, "GPOS", "geographical position (withdrawn)"},
    {28, "AAAA", "IPv6 address"},
    {29, "LOC", "location"},
    {30, "NXT", "next valid name (unimplemented)"},
    {31, "EID", "endpoint identifier (unimplemented)"},
    {32, "NIMLOC", "NIMROD locator (unimplemented)"},
    {33, "SRV", "server selection"},
    {34, "ATMA", "ATM address (unimplemented)"},
    {35, "NAPTR", "naptr"},
    {36, "KX", "key exchange"},
    {37, "CERT", "certificate"},
    {38, "A", "IPv6 address (experminental)"},
    {39, "DNAME", "non-terminal redirection"},
    {41, "OPT", "opt"},
    {42, "apl", "apl"},
    {43, "DS", "delegation signer"},
    {44, "SSFP", "SSH fingerprint"},
    {45, "IPSECKEY", "IPSEC key"},
    {46, "RRSIG", "rrsig"},
    {47, "NSEC", "nsec"},
    {48, "DNSKEY", "DNS key"},
    {49, "DHCID", "dynamic host configuration identifier"},
    {50, "NSEC3", "nsec3"},
    {51, "NSEC3PARAM", "NSEC3 parameters"},
    {55, "HIP", "host identity protocol"},
    {99, "SPF", "sender policy framework"},
    {249, "TKEY", "tkey"},
    {250, "TSIG", "transaction signature"},
    {251, "IXFR", "incremental zone transfer"},
    {252, "AXFR", "zone transfer"},
    {256, "ZXFR", "compressed zone transfer"},
    {253, "MAILB", "mailbox-related data (deprecated)"},
    {254, "MAILA", "mail agent (deprecated)"},
    {35, "NAPTR", "URN Naming Authority"},
    {36, "KX", "Key Exchange"},
    {37, "CERT", "Certificate"},
    {38, "A6", "IPv6 Address"},
    {39, "DNAME", "dname"},
    {40, "SINK", "Kitchen Sink (experimental)"},
    {41, "OPT", "EDNS Options"},
    {255, "ANY", "\"any\""},
    {32769, "DLV", "DNSSEC look-aside validation"},
    {0, NULL, NULL},
};

static inline int __sym_ston(const struct res_sym *rows, const char *name, int *found) {
  while (rows->name && strcasecmp(name, rows->name)) {
    rows++;
  }
  if (found) {
    *found = rows->name != NULL;
  }
  return rows->number;
}

static inline const struct res_sym *__c_resolver_symbol(const struct res_sym *rows,
                                                        int code) {
  while (rows->name && rows->number != code) {
    rows++;
  }
  return rows->name ? rows : NULL;
}

static inline const char *__c_symbol_text(const struct res_sym *rows, int code,
                                          int *found, int human) {
  const struct res_sym *row = __c_resolver_symbol(rows, code);
  if (found) {
    *found = row != NULL;
  }
  if (row) {
    return human ? row->humanname : row->name;
  }
  static char numeric[2][12];
  snprintf(numeric[human], sizeof numeric[human], "%d", code);
  return numeric[human];
}

static inline const char *__sym_ntos(const struct res_sym *rows, int code, int *found) {
  return __c_symbol_text(rows, code, found, 0);
}

static inline const char *__sym_ntop(const struct res_sym *rows, int code, int *found) {
  return __c_symbol_text(rows, code, found, 1);
}

#define p_type __p_type
#define p_class __p_class

static inline const char *__p_type(int type) {
  if (type < 0 || type > 65535) {
    return "BADTYPE";
  }
  const struct res_sym *row = __c_resolver_symbol(__p_type_syms, type);
  if (row) {
    return row->name;
  }
  static char name[10];
  snprintf(name, sizeof name, "TYPE%d", type);
  return name;
}

static inline const char *__p_class(int code) {
  if (code < 0 || code > 65535) {
    return "BADCLASS";
  }
  const struct res_sym *row = __c_resolver_symbol(__p_class_syms, code);
  if (row) {
    return row->name;
  }
  static char name[11];
  snprintf(name, sizeof name, "CLASS%d", code);
  return name;
}

static inline const char *__p_rcode(int code) {
  static const char *names[] = {"NOERROR", "FORMERR", "SERVFAIL", "NXDOMAIN",
                                "NOTIMP",  "REFUSED", "YXDOMAIN", "YXRRSET",
                                "NXRRSET", "NOTAUTH", "NOTZONE",  ""};
  if (code >= 0 && code <= 11) {
    return names[code];
  }
  switch (code) {
  case 16:
    return "BADSIG";
  case 17:
    return "BADKEY";
  case 18:
    return "BADTIME";
  }
  static char numeric[12];
  snprintf(numeric, sizeof numeric, "%d", code);
  return numeric;
}

static inline const char *__p_option(unsigned long option) {
  switch (option) {
  case 1:
    return "init";
  case 2:
    return "debug";
  case 4:
    return "aaonly(unimpl)";
  case 8:
    return "usevc";
  case 16:
    return "primry(unimpl)";
  case 32:
    return "igntc";
  case 64:
    return "recurs";
  case 128:
    return "defnam";
  case 256:
    return "styopn";
  case 512:
    return "dnsrch";
  case 1024:
    return "insecure1";
  case 2048:
    return "insecure2";
  case 4096:
    return "noaliases";
  case 8192:
    return "inet6";
  case 1UL << 20:
    return "no-tld-query";
  case 1UL << 21:
    return "dnssec";
  case 1UL << 28:
    return "dname";
  case 1UL << 30:
    return "edns0";
  case 1UL << 31:
    return "no-nibble2";
  }
  static char numeric[21];
  snprintf(numeric, sizeof numeric, "?0x%lx?", option);
  return numeric;
}
#endif
