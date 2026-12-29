/* Health Connect scalar types are distinct even when they use the same scale
 * and label (Temperature and TemperatureDelta). Emit only referenced types. */
typedef struct {
  const char *name, *factory, *getter, *suffix;
} HealthUnit;

static const char health_package[] = "android.health.connect.datatypes.units";
static const HealthUnit health_units[] = {
    {"BloodGlucose", "fromMillimolesPerLiter", "getInMillimolesPerLiter", " mmol/L"},
    {"Energy", "fromCalories", "getInCalories", " cal"},
    {"Length", "fromMeters", "getInMeters", " meters"},
    {"Mass", "fromGrams", "getInGrams", " grams"},
    {"Percentage", "fromValue", "getValue", "%"},
    {"Power", "fromWatts", "getInWatts", " watts"},
    {"Pressure", "fromMillimetersOfMercury", "getInMillimetersOfMercury", " mmHg"},
    {"Temperature", "fromCelsius", "getInCelsius", " celsius"},
    {"TemperatureDelta", "fromCelsius", "getInCelsius", " celsius"},
    {"Velocity", "fromMetersPerSecond", "getInMetersPerSecond", " meters/sec"},
    {"Volume", "fromLiters", "getInLiters", " L"},
};

static const HealthUnit *health_unit(Java *j, const char *owner) {
  if (!owner || java_profile() == JAVA_JDK) {
    return NULL;
  }
  if (!strchr(owner, '.')) {
    Name *import = lookup(j->declared_types, owner);
    if (import) {
      if (!import->type) {
        return NULL;
      }
      owner = import->type;
    } else if (!lookup(j->imports, health_package)) {
      return NULL;
    }
  }
  if (strchr(owner, '.')) {
    size_t prefix = sizeof health_package - 1;
    if (strncmp(owner, health_package, prefix) || owner[prefix] != '.') {
      return NULL;
    }
    owner += sizeof health_package;
  }
  for (size_t i = 0; i < sizeof health_units / sizeof *health_units; i++) {
    if (!strcmp(owner, health_units[i].name)) {
      return health_units + i;
    }
  }
  return NULL;
}

static const char *health_unit_type(Java *j, const HealthUnit *unit) {
  j->health_units |= 1u << (unit - health_units);
  j->wrappers = j->builders = j->math_calls = 1;
  j->numeric |= 3;
  return format(j, "$Health%s", unit->name);
}

static const char *health_factory(Java *j, const HealthUnit *unit, const char *member,
                                  Lexer look) {
  if (strcmp(member, unit->factory) || !token_is(&look, "(")) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  write_word(j, format(j, "new %s", health_unit_type(j, unit)));
  if (argument_list(j, NULL) != 1) {
    error(j, "unit factory requires one value");
  }
  return format(j, "%s.%s", health_package, unit->name);
}

static const char *health_method(Java *j, const HealthUnit *unit, const char *name) {
  if (!strcmp(name, "compareTo")) {
    /* Temperature and TemperatureDelta have identical method signatures,
     * so structural typing alone cannot enforce the Java parameter type. */
    expect(j, "(");
    write_word(j, ".compareTo(");
    const HealthUnit *other = health_unit(j, operation(j, 2));
    if (other && other != unit) {
      error(j, "compareTo requires the same Health Connect unit");
    }
    expect(j, ")");
    write_word(j, ")");
    return "int";
  }
  if (!strcmp(name, unit->getter)) {
    expect(j, "(");
    expect(j, ")");
    /* The scalar classes are final and the SDK getters return the stored value. */
    write_word(j, ".v");
    return "double";
  }
  return NULL;
}

static void emit_health_units(Java *j) {
  for (size_t i = 0; i < sizeof health_units / sizeof *health_units; i++) {
    if (!(j->health_units & (1u << i))) {
      continue;
    }
    const HealthUnit *unit = health_units + i;
    /* Android uses primitive equality after the identity check, but uses
     * Double.compare for ordering and Objects.hash for the hash code. */
    wrap(j, 0,
         format(j,
                "class $Health%s {v:number;constructor(v:number){this.v=v;}"
                "%s(){return this.v;}"
                "compareTo(other:$Health%s|null):number{if(other===null)throw new "
                "Error('NullPointerException');"
                "return $boxCompare('Double',this.v,other.v);}"
                "equals(other:any):boolean{return this===other||(other instanceof "
                "$Health%s&&this.v===other.v);}"
                "hashCode(){return (31+$boxHash('Double',this.v))|0;}"
                "toString(){return $builderDecimal(this.v)+'%s';}}",
                unit->name, unit->getter, unit->name, unit->name, unit->suffix),
         "");
  }
}
