/* Predefined Android ICU units are immutable. Emit one value per referenced
 * field, shared by MeasureUnit, its TimeUnit subclass and each values() array. */
#include "android_units.h"

static const char measure_owner[] = "android.icu.util.MeasureUnit";
static const char time_unit_owner[] = "android.icu.util.TimeUnit";

static int icu_unit_type(const char *name) {
  return name && (!strcmp(name, measure_owner) || !strcmp(name, time_unit_owner));
}

static const char *icu_unit_field(Java *j, const char *name) {
  size_t lo = 0, hi = sizeof android_units / sizeof *android_units;
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    int order = strcmp(name, android_units[mid].name);
    if (order < 0) {
      hi = mid;
    } else if (order > 0) {
      lo = mid + 1;
    } else {
      name = android_units[mid].canonical;
      if (!lookup(j->icu_units, name)) {
        declare(j, &j->icu_units, name,
                format(j, "new $IcuUnit('%s','%s')", android_units[mid].type,
                       android_units[mid].identifier),
                1);
      }
      return format(j, "$icuUnit_%s", name);
    }
  }
  return NULL;
}

static const char *icu_unit_member(Java *j, const char *owner, const char *member,
                                   Lexer look) {
  int values = !strcmp(owner, time_unit_owner) && !strcmp(member, "values") &&
               token_is(&look, "(");
  const char *field = values ? NULL : icu_unit_field(j, member);
  if (!values && !field) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  if (values) {
    static const char *const order[] = {"SECOND", "MINUTE", "HOUR", "DAY",
                                        "WEEK",   "MONTH",  "YEAR"};
    next(j);
    if (!token_is(&j->l, ")")) {
      error(j, "TimeUnit.values takes no arguments");
    }
    next(j);
    write_word(j, "[");
    for (size_t i = 0; i < sizeof order / sizeof *order; i++) {
      if (i) {
        write_word(j, ",");
      }
      write_word(j, icu_unit_field(j, order[i]));
    }
    write_word(j, "]");
    return "android.icu.util.TimeUnit[]";
  }
  write_word(j, field);
  return measure_owner;
}

static void emit_icu_units(Java *j) {
  if (!j->icu_units && !j->icu_unit_type) {
    return;
  }
  j->objects = 1;
  for (Name *n = j->icu_units; n; n = n->next) {
    wrap(j, 0, format(j, "const $icuUnit_%s=%s;", n->name, n->type), "");
  }
  /* Aliases such as METRIC_TON and TONNE share one canonical object. No other
   * constructors or factories are exposed here, so identity also implements equality.
   */
  wrap(j, 0,
       "class $IcuUnit {category:string;identifier:string;"
       "constructor(t:string,id:string){this.category=t;this.identifier=id;}"
       "getType(){return this.category;}getSubtype(){return this.identifier;}"
       "getIdentifier(){return this.identifier;}equals(rhs:unknown){return this===rhs;}"
       "cachedHash:number|undefined=undefined;"
       "hashCode(){const h=this.cachedHash;if(h!==undefined)return h;"
       "const value=(31*$objectHash(this.category)+$objectHash(this.identifier))|0;"
       "this.cachedHash=value;return value;}"
       "toString(){return this.category+'-'+this.identifier;}}",
       "");
}
