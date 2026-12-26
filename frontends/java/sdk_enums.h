#include "jdk_enums.h"

static const char *sdk_enum(const char *owner) {
  size_t lo = 0, hi = sizeof jdk_enums / sizeof *jdk_enums;
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    int order = strcmp(owner, jdk_enums[mid]);
    if (!order) {
      return jdk_enums[mid] + strlen(owner) + 1;
    }
    if (order < 0) {
      hi = mid;
    } else {
      lo = mid + 1;
    }
  }
  return NULL;
}

static const char *sdk_enum_member(Java *j, const char *owner, const char *field) {
  const char *names = sdk_enum(owner);
  if (!names) {
    return NULL;
  }
  Name *type = lookup(j->sdk_enums, owner);
  if (!type) {
    declare(j, &j->sdk_enums, owner, format(j, "$jdkEnum%u", j->serial++), 1);
    type = j->sdk_enums;
    for (const char *p = names; *p;) {
      size_t n = strcspn(p, ",");
      const char *name = source_text(j->l.source->arena, p, n);
      declare(j, &type->members, name, NULL, 1);
      type->members->steps = type->steps++;
      p += n;
      if (*p) {
        p++;
      }
    }
  }
  Name *member = lookup(type->members, field);
  if (member) {
    return format(j, "%s[%d]", type->type, member->steps);
  }
  if (!strcmp(field, "values") || !strcmp(field, "valueOf")) {
    return format(j, "%s_%s", type->type, field);
  }
  return NULL;
}

static void emit_sdk_enums(Java *j) {
  if (!j->sdk_enums) {
    return;
  }
  Java out = {.l = j->l};
  write_word(&out, "class $JdkEnum { $n: string; $i: number; constructor(n: string, i: "
                   "number) { this.$n=n; this.$i=i; } name(): string { return this.$n; "
                   "} ordinal(): number { return this.$i; } }");
  for (Name *type = j->sdk_enums; type; type = type->next) {
    const char *id = type->type;
    write_word(&out, format(j, "const %s: $JdkEnum[] = [];", id));
    for (Name *m = type->members; m; m = m->next) {
      write_word(&out, format(j, "%s[%d] = new $JdkEnum('%s', %d);", id, m->steps,
                              m->name, m->steps));
    }
    write_word(
        &out,
        format(j,
               "function %s_values(): $JdkEnum[] { const a: $JdkEnum[] = []; for(let "
               "i=0;i<%s.length;i++) a[i]=%s[i]; return a; } function %s_valueOf(n: "
               "string): $JdkEnum { for(let i=0;i<%s.length;i++) if(%s[i].name()===n) "
               "return %s[i]; throw new Error('No enum constant'); }",
               id, id, id, id, id, id, id));
  }
  wrap(j, 0, out.buffer, "");
}
