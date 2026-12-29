/* Health Connect immutable exercise values. Each builder creates snapshots,
 * retaining the original Instant and unit objects. */
enum { LAP = 1, LAP_BUILDER, SEGMENT, SEGMENT_BUILDER, LOCATION, LOCATION_BUILDER };

#define EXERCISE_PACKAGE "android.health.connect.datatypes."
static const char *const exercise_types[] = {NULL,
                                             EXERCISE_PACKAGE "ExerciseLap",
                                             EXERCISE_PACKAGE "ExerciseLap.Builder",
                                             EXERCISE_PACKAGE "ExerciseSegment",
                                             EXERCISE_PACKAGE "ExerciseSegment.Builder",
                                             EXERCISE_PACKAGE "ExerciseRoute.Location",
                                             EXERCISE_PACKAGE
                                             "ExerciseRoute.Location.Builder"};

static int exercise_kind(const char *owner) {
  if (owner && java_profile() != JAVA_JDK &&
      !strncmp(owner, EXERCISE_PACKAGE, sizeof EXERCISE_PACKAGE - 1)) {
    for (int i = LAP; i <= LOCATION_BUILDER; ++i) {
      if (!strcmp(owner, exercise_types[i])) {
        return i;
      }
    }
  }
  return 0;
}

static void exercise_imports(Java *j, Name **types, const char *owner) {
  if (java_profile() == JAVA_JDK) {
    return;
  }
  static const char *const names[] = {"ExerciseLap", "ExerciseSegment", "ExerciseRoute",
                                      "Location", "Builder"};
  for (size_t i = 0; i < sizeof names / sizeof *names; ++i) {
    const char *name = names[i];
    if (lookup(*types, name)) {
      continue;
    }
    if ((i < 3 && !strcmp(owner, goal_package)) ||
        (i == 3 && !strcmp(owner, EXERCISE_PACKAGE "ExerciseRoute")) ||
        (i == 4 && (exercise_kind(owner) & 1))) {
      const char *child = format(j, "%s.%s", owner, name);
      declare(j, types, name, child, 0);
      exercise_imports(j, &(*types)->nested, child);
    }
  }
}

#undef EXERCISE_PACKAGE

static const char *exercise_type(Java *j, int kind) {
  static const char *const names[] = {NULL,
                                      "$ExerciseLap",
                                      "$LapBuilder",
                                      "$ExerciseSegment",
                                      "$SegmentBuilder",
                                      "$RouteLocation",
                                      "$LocationBuilder"};
  int value = (kind - 1) / 2;
  j->exercises |= 1 << value;
  j->throwables = 1;
  j->calendar |= 1;
  health_unit_type(j,
                   health_unit(j, goal_parameter(j, value == 1 ? "Mass" : "Length")));
  return names[kind];
}

#include "health_samples.h"

/* T is Instant and J is long. Unit arguments must match the exact class.
 * Numeric arguments may widen
 * according to the SDK signature, including a float conversion for exertion. */
static void exercise_arguments(Java *j, const char *signature) {
  expect(j, "(");
  write_word(j, "(");
  for (int i = 0; signature[i]; ++i) {
    if (i) {
      expect(j, ",");
      write_word(j, ",");
    }
    char code = signature[i];
    int null = token_is(&j->l, "null");
    size_t start = j->length;
    const char *type = operation(j, 2);
    const char *unit = code == 'L'   ? "Length"
                       : code == 'M' ? "Mass"
                       : code == 'P' ? "Power"
                       : code == 'V' ? "Velocity"
                       : code == 'C' ? "TemperatureDelta"
                                     : NULL;
    if (code == 'T' || unit) {
      if (null) {
        continue;
      }
      Name *import = lookup(j->declared_types, type);
      const char *owner = import && import->type ? import->type : type;
      if (code == 'T'
              ? strcmp(owner, "java.time.Instant") && strcmp(owner, "Instant")
              : health_unit(j, owner) != health_unit(j, goal_parameter(j, unit))) {
        error(j, "invalid exercise value type");
      }
    } else {
      if (null || !(integral(type) || (code != 'I' && !strcmp(type, "long")) ||
                    ((code == 'D' || code == 'F') && !strcmp(type, "float")) ||
                    (code == 'D' && !strcmp(type, "double")))) {
        error(j, "invalid numeric exercise argument");
      }
      if (code == 'F') {
        wrap(j, start, "Math.fround(", ")");
      }
      if (code == 'I') {
        wrap(j, start, "(", "|0)");
      }
    }
  }
  expect(j, ")");
  write_word(j, ")");
}

static void exercise_constructor(Java *j, int kind, Lexer look) {
  if (kind & 1) {
    error(j, "exercise values require a builder");
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  write_word(j, format(j, "new %s", exercise_type(j, kind)));
  exercise_arguments(j, kind == LAP_BUILDER       ? "TT"
                        : kind == SEGMENT_BUILDER ? "TTI"
                                                  : "TDD");
}

static const char *exercise_member(Java *j, int kind, const char *name) {
  static const struct {
    int kind;
    const char *name, *args;
  } updates[] = {{LAP_BUILDER, "setLength", "L"},
                 {SEGMENT_BUILDER, "setWeight", "M"},
                 {SEGMENT_BUILDER, "setRepetitionsCount", "I"},
                 {SEGMENT_BUILDER, "setSetIndex", "I"},
                 {SEGMENT_BUILDER, "setRateOfPerceivedExertion", "F"},
                 {SEGMENT_BUILDER, "clearWeight", ""},
                 {SEGMENT_BUILDER, "clearSetIndex", ""},
                 {SEGMENT_BUILDER, "clearRateOfPerceivedExertion", ""},
                 {LOCATION_BUILDER, "setHorizontalAccuracy", "L"},
                 {LOCATION_BUILDER, "setVerticalAccuracy", "L"},
                 {LOCATION_BUILDER, "setAltitude", "L"}};

  static const struct {
    int kind;
    const char *name, *property, *result;
  } reads[] = {
      {LAP, "getLength", "lengthValue!", "Length"},
      {SEGMENT, "getSegmentType", "segmentType", "int"},
      {SEGMENT, "getRepetitionsCount", "reps", "int"},
      {SEGMENT, "getWeight", "weight!", "Mass"},
      {SEGMENT, "getSetIndex", "getSetIndex()", "int"},
      {SEGMENT, "hasSetIndex", "hasSetIndex()", "boolean"},
      {SEGMENT, "getRateOfPerceivedExertion", "getRateOfPerceivedExertion()", "float"},
      {SEGMENT, "hasRateOfPerceivedExertion", "hasRateOfPerceivedExertion()",
       "boolean"},
      {LOCATION, "getTime", "time", "java.time.Instant"},
      {LOCATION, "getLatitude", "lat", "double"},
      {LOCATION, "getLongitude", "lon", "double"},
      {LOCATION, "getHorizontalAccuracy", "horizontal!", "Length"},
      {LOCATION, "getVerticalAccuracy", "vertical!", "Length"},
      {LOCATION, "getAltitude", "altitude!", "Length"},
      {LOCATION, "describeContents", "describeContents()", "int"}};

  if (!(kind & 1)) {
    if (!strcmp(name, "build")) {
      write_word(j, ".build");
      exercise_arguments(j, "");
      return exercise_types[kind - 1];
    }
    for (size_t i = 0; i < sizeof updates / sizeof *updates; ++i) {
      if (kind == updates[i].kind && !strcmp(name, updates[i].name)) {
        write_word(j, format(j, ".%s", name));
        exercise_arguments(j, updates[i].args);
        return exercise_types[kind];
      }
    }
  } else {
    if (kind != LOCATION &&
        (!strcmp(name, "getStartTime") || !strcmp(name, "getEndTime"))) {
      expect(j, "(");
      expect(j, ")");
      write_word(j, !strcmp(name, "getStartTime") ? ".start" : ".end");
      return "java.time.Instant";
    }
    for (size_t i = 0; i < sizeof reads / sizeof *reads; ++i) {
      if (kind == reads[i].kind && !strcmp(name, reads[i].name)) {
        expect(j, "(");
        expect(j, ")");
        write_word(j, format(j, ".%s", reads[i].property));
        const char *result = reads[i].result;
        return !strcmp(result, "Length") || !strcmp(result, "Mass")
                   ? goal_parameter(j, result)
                   : result;
      }
    }
  }
  if ((!strncmp(name, "get", 3) && strcmp(name, "getClass")) ||
      !strncmp(name, "set", 3) || !strncmp(name, "clear", 5) ||
      (!strncmp(name, "has", 3) && name[3] >= 'A' && name[3] <= 'Z') ||
      !strncmp(name, "build", 5)) {
    error(j, "unsupported exercise member");
  }
  return NULL;
}

static const char exercise_common[] =
    "function $healthNull():void{throw new "
    "$JavaThrowable('java.lang.NullPointerException',null,null);}"
    "function $exerciseRequired(v:any):any{if(v==null)$healthNull();return v;}"
    "function $exerciseInvalid(message:string):void{throw new "
    "$JavaThrowable('java.lang.IllegalArgumentException',message,null);}"
    "function $exerciseSame(a:any,b:any):boolean{return a===b||a!=null&&a.equals(b);}"
    "function $exerciseHash(v:any):number{return v==null?0:v.hashCode();}";

/* Android TimeInterval compares epoch milliseconds for equality, but keeps
 * nanosecond precision for ordering and hashing. */
static const char exercise_interval[] =
    "function $exerciseInterval(start:any,end:any):void{"
    "if(start==null||end==null)$healthNull();if(end.compareTo(start)<=0)"
    "$exerciseInvalid('End time must be after start time.');}"
    "function $sameInterval(a:any,b:any):boolean{return "
    "a.start.toEpochMilli()===b.start.toEpochMilli()&&a.end.toEpochMilli()===b.end."
    "toEpochMilli();}"
    "function $intervalHash(a:any):number{return "
    "((31+a.start.hashCode())*31+a.end.hashCode())|0;}";

static const char exercise_lap[] =
    "class $ExerciseLap{start:$Calendar;end:$Calendar;lengthValue:$HealthLength|null;"
    "constructor(b:$LapBuilder){this.start=b.start;this.end=b.end;this.lengthValue=b."
    "lengthValue;}"
    "equals(o:any):boolean{return this===o||o instanceof "
    "$ExerciseLap&&$sameInterval(this,o)&&$exerciseSame(this.lengthValue,o.lengthValue)"
    ";}"
    "hashCode():number{return "
    "((31+$intervalHash(this))*31+$exerciseHash(this.lengthValue))|0;}}"
    "class "
    "$LapBuilder{start:$Calendar;end:$Calendar;lengthValue:$HealthLength|null=null;"
    "constructor(a:any,b:any){$exerciseInterval(a,b);this.start=a;this.end=b;}"
    "setLength(x:any){this.lengthValue=$exerciseRequired(x);return this;}"
    "build(){const x=this.lengthValue;if(x!=null){"
    "if($boxCompare('Double',x.v,0)<0)$exerciseInvalid('length must not be less than "
    "0.0 meters, currently '+x.toString());"
    "if($boxCompare('Double',x.v,1000000)>0)$exerciseInvalid('length must not be more "
    "than 1000000.0 meters, currently '+x.toString());}"
    "return new $ExerciseLap(this);}}";

/* DEFAULT_FLOAT is Float.MIN_VALUE in the pinned Health Connect Constants.
 * An explicit setter with that value restores the absent state. */
static const char exercise_segment[] =
    "class "
    "$ExerciseSegment{start:$Calendar;end:$Calendar;segmentType:number;reps:number;"
    "weight:$HealthMass|null;index:number;rpe:number;"
    "constructor(b:$SegmentBuilder){this.start=b.start;this.end=b.end;this.segmentType="
    "b.segmentType;this.reps=b.reps;this.weight=b.weight;this.index=b.index;this.rpe=b."
    "rpe;}"
    "hasSetIndex(){return this.index!==-1;}getSetIndex(){if(this.index===-1)throw new "
    "$JavaThrowable('java.lang.IllegalStateException',"
    "'Set index is not set. Use `hasSetIndex` to check whether set index exists for "
    "this segment.',null);return this.index;}"
    "hasRateOfPerceivedExertion(){return this.rpe!==1.401298464324817e-45;}"
    "getRateOfPerceivedExertion(){if(!this.hasRateOfPerceivedExertion())throw new "
    "$JavaThrowable('java.lang.IllegalStateException',"
    "'Rate of perceived exertion is not set. Use `hasRateOfPerceivedExertion` to check "
    "whether RPE exists for this segment.',null);return this.rpe;}"
    "equals(o:any):boolean{return this===o||o instanceof "
    "$ExerciseSegment&&this.segmentType===o.segmentType&&this.reps===o.reps&&"
    "$exerciseSame(this.weight,o.weight)&&this.index===o.index&&this.rpe===o.rpe&&$"
    "sameInterval(this,o);}"
    "hashCode():number{let "
    "h=((31+this.segmentType)*31+this.reps)|0;h=(31*h+$exerciseHash(this.weight))|0;h=("
    "31*h+this.index)|0;"
    "h=(31*h+$boxHash('Float',this.rpe))|0;return (31*h+$intervalHash(this))|0;}}"
    "class "
    "$SegmentBuilder{start:$Calendar;end:$Calendar;segmentType:number;reps=0;weight:$"
    "HealthMass|null=null;index=-1;rpe=1.401298464324817e-45;"
    "constructor(a:any,b:any,t:number){$exerciseInterval(a,b);this.start=a;this.end=b;"
    "this.segmentType=t;}"
    "setRepetitionsCount(x:number){if(x<0)$exerciseInvalid('Number of repetitions must "
    "be non negative.');this.reps=x;return this;}"
    "setSetIndex(x:number){if(x<0)$exerciseInvalid('Set index must be "
    "non-negative');this.index=x;return this;}"
    "clearSetIndex(){this.index=-1;return this;}"
    "setRateOfPerceivedExertion(x:number){if(x<0||x>10)$exerciseInvalid('Rate of "
    "perceived exertion must be in the range 0 to 10 inclusive');this.rpe=x;return "
    "this;}"
    "clearRateOfPerceivedExertion(){this.rpe=1.401298464324817e-45;return this;}"
    "setWeight(x:any){$exerciseRequired(x);if(x.v<0)$exerciseInvalid('Weight must be "
    "non negative.');"
    "if(x.v>2500000)$exerciseInvalid('Weight must not exceed "
    "2500kg.');this.weight=x;return this;}"
    "clearWeight(){this.weight=null;return this;}build(){return new "
    "$ExerciseSegment(this);}}";

/* ValidationUtils joins the accuracy name and "must" without a space. */
static const char exercise_location[] =
    "class "
    "$RouteLocation{time:$Calendar;lat:number;lon:number;horizontal:$HealthLength|null;"
    "vertical:$HealthLength|null;altitude:$HealthLength|null;"
    "constructor(b:$LocationBuilder){this.time=b.time;this.lat=b.lat;this.lon=b.lon;"
    "this.horizontal=b.horizontal;this.vertical=b.vertical;this.altitude=b.altitude;}"
    "equals(o:any):boolean{return this===o||o instanceof "
    "$RouteLocation&&this.time.equals(o.time)&&this.lat===o.lat&&this.lon===o.lon&&"
    "$exerciseSame(this.horizontal,o.horizontal)&&$exerciseSame(this.vertical,o."
    "vertical)&&$exerciseSame(this.altitude,o.altitude);}"
    "hashCode():number{let "
    "h=((31+this.time.hashCode())*31+$boxHash('Double',this.lat))|0;h=(31*h+$boxHash('"
    "Double',this.lon))|0;"
    "h=(31*h+$exerciseHash(this.horizontal))|0;h=(31*h+$exerciseHash(this.vertical))|0;"
    "return (31*h+$exerciseHash(this.altitude))|0;}"
    "describeContents(){return 0;}}"
    "function $exerciseCoordinate(v:number,bound:number,name:string):void{"
    "if(v< -bound||v>bound)$exerciseInvalid(name+(v<0?' must not be less than ':' must "
    "not be more than ')+$builderDecimal(v<0?-bound:bound)+', currently "
    "'+$builderDecimal(v));}"
    "class "
    "$LocationBuilder{time:$Calendar;lat:number;lon:number;horizontal:$HealthLength|"
    "null=null;vertical:$HealthLength|null=null;altitude:$HealthLength|null=null;"
    "constructor(time:any,lat:number,lon:number){this.time=$exerciseRequired(time);"
    "this.lat=lat;this.lon=lon;}"
    "setHorizontalAccuracy(x:any){this.horizontal=$exerciseRequired(x);return this;}"
    "setVerticalAccuracy(x:any){this.vertical=$exerciseRequired(x);return this;}"
    "setAltitude(x:any){this.altitude=$exerciseRequired(x);return this;}"
    "build(){$exerciseCoordinate(this.lat,90,'Latitude');$exerciseCoordinate(this.lon,"
    "180,'Longitude');"
    "if(this.horizontal!=null&&this.horizontal.v<0)$exerciseInvalid('Horizontal "
    "accuracymust be non-negative, currently '+$builderDecimal(this.horizontal.v));"
    "if(this.vertical!=null&&this.vertical.v<0)$exerciseInvalid('Vertical accuracymust "
    "be non-negative, currently '+$builderDecimal(this.vertical.v));"
    "return new $RouteLocation(this);}}";

static void emit_exercises(Java *j) {
  if (!j->exercises && !j->health_samples) {
    return;
  }
  if (j->exercises & 1) {
    wrap(j, 0, exercise_lap, "");
  }
  if (j->exercises & 2) {
    wrap(j, 0, exercise_segment, "");
  }
  if (j->exercises & 4) {
    wrap(j, 0, exercise_location, "");
  }
  int interval = emit_health_samples(j);
  if ((j->exercises & 3) || interval) {
    wrap(j, 0, exercise_interval, "");
  }
  wrap(j, 0, exercise_common, "");
}
