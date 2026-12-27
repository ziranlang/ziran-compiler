#ifndef ZIRAN_RESOLVER_PRINT_H
#define ZIRAN_RESOLVER_PRINT_H

/* Text diagnostics for local wire messages. The fixed-size interfaces are
 * historical Bionic exports and always require a full DNS packet buffer. */
static inline void __c_dns_header(FILE *out, ns_msg *msg) {
  static const char *opcodes[] = {
      "QUERY", "IQUERY", "CQUERYM", "CQUERYU", "NOTIFY", "UPDATE",   "6",      "7", "8",
      "9",     "10",     "11",      "12",      "13",     "ZONEINIT", "ZONEREF"};
  static const char *flags[] = {" qr", "",    " aa", " tc", " rd",
                                " ra", " ??", " ad", " cd"};
  int opcode = ns_msg_getflag(*msg, ns_f_opcode);
  fprintf(out,
          ";; ->>HEADER<<- opcode: %s, status: %s, id: %d\n;; flags:", opcodes[opcode],
          __p_rcode(ns_msg_getflag(*msg, ns_f_rcode)), ns_msg_id(*msg));
  for (int i = ns_f_qr; i <= ns_f_cd; i++) {
    if (ns_msg_getflag(*msg, i)) {
      fputs(flags[i], out);
    }
  }
  int update = opcode == ns_o_update;
  fprintf(out, "; %s: %d, %s: %d, %s: %d, ADDITIONAL: %d\n", update ? "ZONE" : "QUERY",
          ns_msg_count(*msg, ns_s_qd), update ? "PREREQUISITE" : "ANSWER",
          ns_msg_count(*msg, ns_s_an), update ? "UPDATE" : "AUTHORITY",
          ns_msg_count(*msg, ns_s_ns), ns_msg_count(*msg, ns_s_ar));
}

static inline void __c_dns_edns(FILE *out, ns_rr *rr) {
  unsigned ttl = ns_rr_ttl(*rr);
  fprintf(out, "; EDNS: version: %u, udp=%u, flags=%04x\n", (ttl >> 16) & 255,
          (unsigned)ns_rr_class(*rr), ttl & 65535);
  const unsigned char *p = ns_rr_rdata(*rr);
  size_t remaining = ns_rr_rdlen(*rr);
  while (remaining >= 4) {
    unsigned code = ns_get16(p), n = ns_get16(p + 2);
    p += 4;
    remaining -= 4;
    if (n > remaining) {
      break;
    }
    if (code == 3) {
      fputs("; NSID: ; NSID", out);
    } else {
      fprintf(out, "; OPT=%u", code);
    }
    if (n) {
      fputs(": ", out);
      for (unsigned i = 0; i < n; i++) {
        fprintf(out, "%02x ", (unsigned)p[i]);
      }
      fputs(" (", out);
      for (unsigned i = 0; i < n; i++) {
        fputc(isprint(p[i]) ? p[i] : '.', out);
      }
      fputc(')', out);
    }
    fputc('\n', out);
    p += n;
    remaining -= n;
  }
}

static inline void __c_dns_answer(FILE *out, ns_msg *msg, ns_rr *rr) {
  size_t size = 2048;
  for (;;) {
    char *text = malloc(size);
    if (!text) {
      fprintf(out, ";; malloc: %s\n", strerror(errno));
      return;
    }
    int n = ns_sprintrr(msg, rr, NULL, NULL, text, size);
    int error = errno;
    if (n >= 0) {
      fprintf(out, "%s\n", text);
    }
    free(text);
    if (n >= 0) {
      return;
    }
    if (error != ENOSPC || size >= 524288) {
      fprintf(out, ";; ns_sprintrr: %s\n", strerror(error));
      return;
    }
    size *= 2;
  }
}

static inline void __fp_nquery(const unsigned char *packet, int length, FILE *out) {
  ns_msg msg;
  if (ns_initparse(packet, length, &msg) < 0) {
    fprintf(out, ";; ns_initparse: %s\n", strerror(errno));
    return;
  }
  __c_dns_header(out, &msg);
  int empty = 1;
  for (int section = ns_s_qd; section < ns_s_max; section++) {
    ns_rr rr;
    while (ns_parserr(&msg, section, -1, &rr) == 0) {
      empty = 0;
      if (section == ns_s_qd) {
        fprintf(out, ";;\t%s, type = %s, class = %s\n", ns_rr_name(rr),
                __p_type(ns_rr_type(rr)), __p_class(ns_rr_class(rr)));
      } else if (section == ns_s_ar && ns_rr_type(rr) == ns_t_opt) {
        __c_dns_edns(out, &rr);
      } else {
        __c_dns_answer(out, &msg, &rr);
      }
    }
    if (errno != ENODEV) {
      empty = 0;
      fprintf(out, ";; ns_parserr: %s\n", strerror(errno));
    }
  }
  if (empty) {
    fputc('\n', out);
  }
}

static inline void __fp_query(const unsigned char *packet, FILE *out) {
  __fp_nquery(packet, NS_PACKETSZ, out);
}

static inline void __p_query(const unsigned char *packet) {
  __fp_query(packet, stdout);
}
#endif
