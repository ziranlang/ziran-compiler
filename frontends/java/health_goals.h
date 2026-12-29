/* API 37 Health Connect goals have one or two immutable components, or a
 * single shared marker. Keep the two unrelated UnknownGoal classes distinct. */
static const char goal_package[] = "android.health.connect.datatypes";
static const char *const goal_bases[] = {
    "android.health.connect.datatypes.ExerciseCompletionGoal",
    "android.health.connect.datatypes.ExercisePerformanceGoal"};

typedef struct {
  int base;
  const char *name, *getter[2], *type[2];
} ExerciseGoal;

static const ExerciseGoal exercise_goals[] = {
    {0, "DistanceGoal", {"getDistance"}, {"Length"}},
    {0,
     "DistanceWithVariableRestGoal",
     {"getDistance", "getDuration"},
     {"Length", "Duration"}},
    {0, "StepsGoal", {"getSteps"}, {"int"}},
    {0, "DurationGoal", {"getDuration"}, {"Duration"}},
    {0, "RepetitionsGoal", {"getRepetitions"}, {"int"}},
    {0, "TotalCaloriesBurnedGoal", {"getTotalCalories"}, {"Energy"}},
    {0, "ActiveCaloriesBurnedGoal", {"getActiveCalories"}, {"Energy"}},
    {0, "UnknownGoal", {NULL}, {NULL}},
    {0, "UnspecifiedGoal", {NULL}, {NULL}},
    {1, "PowerGoal", {"getMinPower", "getMaxPower"}, {"Power", "Power"}},
    {1, "SpeedGoal", {"getMinSpeed", "getMaxSpeed"}, {"Velocity", "Velocity"}},
    {1, "CadenceGoal", {"getMinRpm", "getMaxRpm"}, {"double", "double"}},
    {1, "HeartRateGoal", {"getMinBpm", "getMaxBpm"}, {"int", "int"}},
    {1, "WeightGoal", {"getMass"}, {"Mass"}},
    {1, "RateOfPerceivedExertionGoal", {"getRpe"}, {"int"}},
    {1, "AmrapGoal", {NULL}, {NULL}},
    {1, "UnknownGoal", {NULL}, {NULL}},
};

static int goal_base(const char *owner) {
  if (owner && java_profile() != JAVA_JDK) {
    for (int i = 0; i < 2; i++) {
      if (!strcmp(owner, goal_bases[i])) {
        return i;
      }
    }
  }
  return -1;
}

static void goal_imports(Java *j, Name **types, const char *owner) {
  if (java_profile() == JAVA_JDK) {
    return;
  }
  if (!strcmp(owner, goal_package)) {
    for (int i = 0; i < 2; i++) {
      const char *simple = strrchr(goal_bases[i], '.') + 1;
      if (!lookup(*types, simple)) {
        declare(j, types, simple, goal_bases[i], 0);
        goal_imports(j, &(*types)->nested, goal_bases[i]);
      }
    }
    return;
  }
  int base = goal_base(owner);
  for (size_t i = 0; base >= 0 && i < sizeof exercise_goals / sizeof *exercise_goals;
       i++) {
    const ExerciseGoal *g = exercise_goals + i;
    if (g->base == base && !lookup(*types, g->name)) {
      declare(j, types, g->name, format(j, "%s.%s", owner, g->name), 0);
    }
  }
}

static const ExerciseGoal *exercise_goal(const char *owner) {
  if (!owner || java_profile() == JAVA_JDK ||
      strncmp(owner, goal_package, sizeof goal_package - 1)) {
    return NULL;
  }
  const char *member = strrchr(owner, '.');
  for (size_t i = 0; i < sizeof exercise_goals / sizeof *exercise_goals; i++) {
    const ExerciseGoal *g = exercise_goals + i;
    const char *base = goal_bases[g->base];
    if (!strcmp(member + 1, g->name) && (size_t)(member - owner) == strlen(base) &&
        !strncmp(owner, base, member - owner)) {
      return g;
    }
  }
  return NULL;
}

static const char *goal_base_type(Java *j, int base) {
  j->goal_bases |= 1 << base;
  return base ? "$ExercisePerformanceGoal" : "$ExerciseCompletionGoal";
}

static const char *goal_name(Java *j, const ExerciseGoal *g) {
  return format(j, "$%s%s", g->base ? "Performance" : "Completion", g->name);
}

static const char *goal_parameter(Java *j, const char *type) {
  if (!strcmp(type, "int") || !strcmp(type, "double")) {
    return type;
  }
  if (!strcmp(type, "Duration")) {
    return "java.time.Duration";
  }
  return format(j, "%s.%s", health_package, type);
}

static const char *goal_type(Java *j, const ExerciseGoal *g) {
  unsigned flag = 1u << (g - exercise_goals);
  if (j->health_goals & flag) {
    return goal_name(j, g);
  }
  j->health_goals |= flag;
  for (int i = 0; i < 2 && g->type[i]; i++) {
    const char *type = g->type[i];
    if (!strcmp(type, "double")) {
      j->wrappers = j->builders = j->math_calls = 1;
      j->numeric |= 3;
    } else if (!strcmp(type, "Duration")) {
      j->calendar |= 1;
      j->amounts = j->throwables = 1;
    } else if (strcmp(type, "int")) {
      health_unit_type(j, health_unit(j, goal_parameter(j, type)));
      j->throwables = 1;
    }
  }
  if (!strcmp(g->name, "RateOfPerceivedExertionGoal")) {
    j->throwables = 1;
  }
  return goal_name(j, g);
}

static void goal_constructor(Java *j, const ExerciseGoal *g, Lexer look) {
  if (!g->type[0]) {
    error(j, "exercise marker has a private constructor");
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  expect(j, "(");
  write_word(j, format(j, "new %s(", goal_type(j, g)));
  for (int i = 0; i < 2 && g->type[i]; i++) {
    if (i) {
      expect(j, ",");
      write_word(j, ",");
    }
    int null = token_is(&j->l, "null");
    const char *actual = operation(j, 2);
    const char *type = g->type[i];
    if (!strcmp(type, "int") || !strcmp(type, "double")) {
      int wider = !strcmp(actual, "long") || !strcmp(actual, "float") ||
                  !strcmp(actual, "double");
      if (null || !(integral(actual) || (wider && !strcmp(type, "double")))) {
        error(j, "invalid numeric exercise goal argument");
      }
    } else if (!null) {
      Name *declared = lookup(j->declared_types, actual);
      const char *owner = declared && declared->type ? declared->type : actual;
      const char *expected = goal_parameter(j, type);
      const HealthUnit *unit = health_unit(j, expected);
      if (strcmp(owner, expected) && (!unit || health_unit(j, owner) != unit)) {
        error(j, "wrong exercise goal value type");
      }
    }
  }
  expect(j, ")");
  write_word(j, ")");
}

static const char *goal_getter(Java *j, const ExerciseGoal *g, const char *member) {
  for (int i = 0; i < 2 && g->getter[i]; i++) {
    if (!strcmp(g->getter[i], member)) {
      expect(j, "(");
      expect(j, ")");
      write_word(j, format(j, ".$%c", 'a' + i));
      return goal_parameter(j, g->type[i]);
    }
  }
  return NULL;
}

/* Inline the one- or two-element Objects.hash fold. No temporary array or
 * boxed primitive is required, and reference fields use their own hashCode. */
static void emit_health_goals(Java *j) {
  for (size_t i = 0; i < sizeof exercise_goals / sizeof *exercise_goals; i++) {
    if (!(j->health_goals & (1u << i))) {
      continue;
    }
    const ExerciseGoal *g = exercise_goals + i;
    const char *name = goal_name(j, g);
    /* A caller using only concrete goals needs no base-class scaffolding. */
    int derived = j->goal_bases & (1 << g->base);
    const char *extends =
        derived ? format(j, " extends %s", goal_base_type(j, g->base)) : "";
    if (!g->type[0]) {
      wrap(j, 0,
           format(j,
                  "class %s%s{equals(o:any):boolean{return this===o;}}const "
                  "%sInstance=new %s();",
                  name, extends, name, name),
           "");
      continue;
    }
    const char *fields = "", *params = "", *init = "", *eq = "", *hash = "1";
    for (int k = 0; k < 2 && g->type[k]; k++) {
      char c = 'a' + k;
      const char *type = g->type[k];
      int integer = !strcmp(type, "int"), decimal = !strcmp(type, "double");
      int ref = !integer && !decimal;
      const char *storage = !ref                        ? "number"
                            : !strcmp(type, "Duration") ? "$Duration"
                                                        : format(j, "$Health%s", type);
      fields = format(j, "%sreadonly $%c:%s;", fields, c, storage);
      params = format(j, "%s%s%c:%s%s", params, k ? "," : "", c, storage,
                      ref ? "|null" : "");
      if (ref) {
        init = format(j,
                      "%sif(%c===null)throw new "
                      "$JavaThrowable('java.lang.NullPointerException',null,null);",
                      init, c);
      }
      if (!strcmp(g->name, "RateOfPerceivedExertionGoal")) {
        init = "if(a<0||a>10)throw new "
               "$JavaThrowable('java.lang.IllegalArgumentException','RPE value must be "
               "between 0 and 10, inclusive.',null);";
      }
      init = format(j, "%sthis.$%c=%c;", init, c, c);
      eq = format(j, ref ? "%s&&this.$%c.equals(o.$%c)" : "%s&&this.$%c===o.$%c", eq, c,
                  c);
      const char *value = format(j,
                                 integer   ? "this.$%c"
                                 : decimal ? "$boxHash('Double',this.$%c)"
                                           : "this.$%c.hashCode()",
                                 c);
      hash = format(j, "(%s*31+%s)", hash, value);
    }
    wrap(j, 0,
         format(j,
                "class %s%s{%sconstructor(%s){%s%s}equals(o:any):boolean{return "
                "this===o||(o instanceof %s%s);}hashCode():number{return %s|0;}}",
                name, extends, fields, params, derived ? "super();" : "", init, name,
                eq, hash),
         "");
  }
  for (int base = 0; base < 2; base++) {
    if (j->goal_bases & (1 << base)) {
      wrap(j, 0,
           format(j, "class %s{equals(o:any):boolean{return this===o;}}",
                  goal_base_type(j, base)),
           "");
    }
  }
}
