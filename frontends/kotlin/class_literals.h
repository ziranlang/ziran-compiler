#include "../java/parser.h"
#include "health_records.h"

/* Resolve after all declarations are known, including later package files. */
struct ClassLiteral {
  Source *source;
  size_t position;
  Text type, key;
  struct ClassLiteral *next;
  Name *wildcards;
  Text health_permission;
};

static Text class_literal(Parser *p, Text first, size_t position) {
  Parser look = *p;
  Text type = lookup(p->type_imports, first);
  if (!type) {
    type = first;
  }
  while (take(&look, ".")) {
    if (!letter(*look.token)) {
      return NULL;
    }
    type = fmt(p, "%s.%s", type, next(&look));
  }
  if (!take(&look, ":") || !take(&look, ":") || !take(&look, "class")) {
    return NULL;
  }
  Parser java = look;
  int is_java = take(&java, ".") && take(&java, "java");
  if (is_java) {
    look = java;
  }
  *p = look;
  struct ClassLiteral *item = source_alloc(p->src->arena, sizeof *item);
  *item = (struct ClassLiteral){
      p->src,      position,     type, fmt(p, "$class%u", ++p->serial),
      p->literals, p->wildcards, NULL};
  p->literals = item;
  return is_java ? item->key : fmt(p, "%s.kotlin", item->key);
}

static Text class_binary_name(Parser *p, Text type) {
  Text local = lookup(p->source_types, type);
  if (local) {
    return local;
  }

  static const struct {
    Text kotlin, java;
  } types[] = {{"Any", "java.lang.Object"},
               {"String", "java.lang.String"},
               {"Unit", "kotlin.Unit"},
               {"Number", "java.lang.Number"},
               {"CharSequence", "java.lang.CharSequence"},
               {"Throwable", "java.lang.Throwable"},
               {"IllegalArgumentException", "java.lang.IllegalArgumentException"},
               {"IllegalStateException", "java.lang.IllegalStateException"},
               {"Exception", "java.lang.Exception"},
               {"RuntimeException", "java.lang.RuntimeException"},
               {"Nothing", "java.lang.Void"},
               {"Int", "int"},
               {"Long", "long"},
               {"Double", "double"},
               {"Float", "float"},
               {"Byte", "byte"},
               {"Short", "short"},
               {"Boolean", "boolean"},
               {"Char", "char"},
               {"IntArray", "[I"},
               {"LongArray", "[J"},
               {"DoubleArray", "[D"},
               {"FloatArray", "[F"},
               {"ByteArray", "[B"},
               {"ShortArray", "[S"},
               {"BooleanArray", "[Z"},
               {"CharArray", "[C"}};

  Text simple = !strncmp(type, "kotlin.", 7) ? type + 7 : type;
  for (size_t i = 0; i < sizeof types / sizeof *types; i++) {
    if (!strcmp(simple, types[i].kotlin)) {
      return types[i].java;
    }
  }
  for (size_t i = 0; i < sizeof kotlin_health_records / sizeof *kotlin_health_records;
       i++) {
    if (!strcmp(type, kotlin_health_records[i])) {
      return type;
    }
  }
  return java_sdk_binary_name(p->src->arena, p->compiler_root, type);
}

/* HealthPermission in the same connect-client AAR as health_records.h.
 * Records may share a permission or use a different name than their class. */
static Text record_permission(Text binary) {
  static const struct {
    Text record, suffix;
  } names[] = {
      {"ActiveCaloriesBurnedRecord", "ACTIVE_CALORIES_BURNED"},
      {"BasalBodyTemperatureRecord", "BASAL_BODY_TEMPERATURE"},
      {"BasalMetabolicRateRecord", "BASAL_METABOLIC_RATE"},
      {"BloodGlucoseRecord", "BLOOD_GLUCOSE"},
      {"BloodPressureRecord", "BLOOD_PRESSURE"},
      {"BodyFatRecord", "BODY_FAT"},
      {"BodyTemperatureRecord", "BODY_TEMPERATURE"},
      {"BodyWaterMassRecord", "BODY_WATER_MASS"},
      {"BoneMassRecord", "BONE_MASS"},
      {"CervicalMucusRecord", "CERVICAL_MUCUS"},
      {"CyclingPedalingCadenceRecord", "EXERCISE"},
      {"DistanceRecord", "DISTANCE"},
      {"ElevationGainedRecord", "ELEVATION_GAINED"},
      {"ExerciseSessionRecord", "EXERCISE"},
      {"FloorsClimbedRecord", "FLOORS_CLIMBED"},
      {"HeartRateRecord", "HEART_RATE"},
      {"HeartRateVariabilityRmssdRecord", "HEART_RATE_VARIABILITY"},
      {"HeightRecord", "HEIGHT"},
      {"HydrationRecord", "HYDRATION"},
      {"IntermenstrualBleedingRecord", "INTERMENSTRUAL_BLEEDING"},
      {"LeanBodyMassRecord", "LEAN_BODY_MASS"},
      {"MenstruationFlowRecord", "MENSTRUATION"},
      {"MenstruationPeriodRecord", "MENSTRUATION"},
      {"MindfulnessSessionRecord", "MINDFULNESS"},
      {"NutritionRecord", "NUTRITION"},
      {"OvulationTestRecord", "OVULATION_TEST"},
      {"OxygenSaturationRecord", "OXYGEN_SATURATION"},
      {"PlannedExerciseSessionRecord", "PLANNED_EXERCISE"},
      {"PowerRecord", "POWER"},
      {"RespiratoryRateRecord", "RESPIRATORY_RATE"},
      {"RestingHeartRateRecord", "RESTING_HEART_RATE"},
      {"SexualActivityRecord", "SEXUAL_ACTIVITY"},
      {"SkinTemperatureRecord", "SKIN_TEMPERATURE"},
      {"SleepSessionRecord", "SLEEP"},
      {"SpeedRecord", "SPEED"},
      {"StepsCadenceRecord", "STEPS"},
      {"StepsRecord", "STEPS"},
      {"TotalCaloriesBurnedRecord", "TOTAL_CALORIES_BURNED"},
      {"Vo2MaxRecord", "VO2_MAX"},
      {"WeightRecord", "WEIGHT"},
      {"WheelchairPushesRecord", "WHEELCHAIR_PUSHES"},
  };

  static const char prefix[] = "androidx.health.connect.client.records.";
  if (strncmp(binary, prefix, sizeof(prefix) - 1)) {
    return NULL;
  }
  for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
    if (!strcmp(binary + sizeof(prefix) - 1, names[i].record)) {
      return names[i].suffix;
    }
  }
  return NULL;
}

static Text class_descriptors(Parser *p) {
  Binding *keys = NULL;
  Text declarations =
      "class $KClass {$java:$JavaClass;$qualified:string;"
      "constructor(j:$JavaClass,n:string){this.$java=j;this.$qualified=n;}get "
      "java():$JavaClass{return this.$java;}get qualifiedName():string{return "
      "this.$qualified;}"
      "get simpleName():string{return "
      "this.qualifiedName.slice(this.qualifiedName.lastIndexOf('.')+1);}"
      "toString():string{return 'class '+this.qualifiedName;}}"
      "class $JavaClass { $name:string;$kotlin:$KClass; "
      "constructor(name:string,qualified:string){this.$name=name;this.$kotlin=new "
      "$KClass(this,qualified);}get name():string{return this.$name;}get "
      "kotlin():$KClass{return this.$kotlin;} "
      "getName():string{return this.name;} }\n";
  Text aliases = "";
  for (struct ClassLiteral *item = p->literals; item; item = item->next) {
    Text binary = class_binary_name(p, item->type);
    if (!binary && !strchr(item->type, '.')) {
      for (Name *star = item->wildcards; star; star = star->next) {
        Text candidate = fmt(p, "%s%s", star->name, item->type);
        Text found = class_binary_name(p, candidate);
        if (!found) {
          continue;
        }
        if (binary && strcmp(binary, found)) {
          source_error(item->source, item->position, "ambiguous Kotlin class '%s'",
                       item->type);
        }
        binary = found;
      }
    }
    if (!binary) {
      source_error(item->source, item->position, "unresolved Kotlin class '%s'",
                   item->type);
    }
    if (item->health_permission) {
      Text suffix = record_permission(binary);
      if (!suffix) {
        source_error(item->source, item->position,
                     "expected a Health Connect record class");
      }
      aliases = fmt(p, "%sconst %s='android.permission.health.%s_%s';\n", aliases,
                    item->key, item->health_permission, suffix);
      continue;
    }
    Text key = lookup(keys, binary);
    if (key) {
      aliases = fmt(p, "%sconst %s=%s;\n", aliases, item->key, key);
    } else {
      associate(p, &keys, binary, item->key);
      Text qualified = binary;

      static const struct {
        Text java, kotlin;
      } names[] = {{"java.lang.String", "String"},
                   {"java.lang.Object", "Any"},
                   {"java.lang.Number", "Number"},
                   {"java.lang.CharSequence", "CharSequence"},
                   {"java.lang.Throwable", "Throwable"},
                   {"java.lang.Void", "Nothing"},
                   {"int", "Int"},
                   {"long", "Long"},
                   {"double", "Double"},
                   {"float", "Float"},
                   {"boolean", "Boolean"},
                   {"byte", "Byte"},
                   {"short", "Short"},
                   {"char", "Char"},
                   {"[I", "IntArray"},
                   {"[J", "LongArray"},
                   {"[D", "DoubleArray"},
                   {"[F", "FloatArray"},
                   {"[Z", "BooleanArray"},
                   {"[B", "ByteArray"},
                   {"[S", "ShortArray"},
                   {"[C", "CharArray"}};

      for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        if (!strcmp(binary, names[i].java)) {
          qualified = fmt(p, "kotlin.%s", names[i].kotlin);
        }
      }
      if (strchr(binary, '$')) {
        char *dotted = source_text(p->src->arena, binary, strlen(binary));
        for (char *s = dotted; *s; s++) {
          if (*s == '$') {
            *s = '.';
          }
        }
        qualified = dotted;
      }
      declarations = fmt(p, "%sconst %s=new $JavaClass(\"%s\",\"%s\");\n", declarations,
                         item->key, binary, qualified);
    }
  }
  return fmt(p, "%s%s", declarations, aliases);
}
