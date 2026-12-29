/* SegmentFinder itself uses the SDK abstract callback contract. The nested
 * implementation also supports callers importing only the concrete class. */
static const char segment_finder[] = "android.text.SegmentFinder";
static const char prescribed_finder[] =
    "android.text.SegmentFinder.PrescribedSegmentFinder";

static void segment_nested_type(Java *j, Name **types) {
  const char *name = prescribed_finder + sizeof segment_finder;
  if (!lookup(*types, name)) {
    declare(j, types, name, prescribed_finder, 0);
  }
}

/* A package wildcard makes the enclosing class available, not its members.
 * Leave explicit imports and application declarations in control. */
static int uses_segment_wildcard(Java *j) {
  if (!lookup(j->imports, "android.text") ||
      lookup(j->declared_types, "SegmentFinder")) {
    return 0;
  }
  Lexer scan = j->l;
  int used = 0;
  while (scan.token.kind != TOK_END) {
    int declaration = token_is(&scan, "class") || token_is(&scan, "interface") ||
                      token_is(&scan, "record") || token_is(&scan, "enum");
    lex_next(&scan);
    if (token_is(&scan, "SegmentFinder")) {
      if (declaration) {
        return 0;
      }
      used = 1;
    }
  }
  return used;
}

static int prescribed_type(const char *owner) {
  return owner && !strcmp(owner, prescribed_finder) && java_profile() != JAVA_JDK;
}

static const char *enable_segments(Java *j) {
  j->segments = j->throwables = 1;
  return "$PrescribedSegmentFinder";
}

/* The array is caller-owned. Validate once, then search the selected parity
 * of the live array. Each subsequence is strictly increasing even where one
 * segment ends at the next start. Previous uses lower_bound - 1 and next
 * uses upper_bound, so neither returns the offset itself. */
static const char segment_support[] =
    "class $PrescribedSegmentFinder{"
    "'[[java:android.text.SegmentFinder]]'=true;"
    "'[[java:android.text.SegmentFinder.PrescribedSegmentFinder]]'=true;"
    "private ranges:number[];constructor(a:number[]|null){"
    "if(a===null)throw new $JavaThrowable('java.lang.NullPointerException',null,null);"
    "if(a.length%2!==0)throw new $JavaThrowable('java.lang.IllegalArgumentException',"
    "'the length of segments must be even',null);"
    "for(let i=0;i<a.length;i+=2){"
    "if(i>0&&a[i]<a[i-1])throw new $JavaThrowable('java.lang.IllegalArgumentException',"
    "\"segments can't overlap\",null);"
    "if(a[i]>=a[i+1])throw new $JavaThrowable('java.lang.IllegalArgumentException',"
    "\"the segment range can't be empty\",null);}this.ranges=a;}"
    "private boundary(offset:number,part:number,next:boolean):number{"
    "if(next&&offset<0)return -1;const a=this.ranges;let low=0;let high=a.length>>>1;"
    "while(low<high){const mid=(low+high)>>>1;const edge=a[2*mid+part];"
    "if(edge<offset||(next&&edge===offset))low=mid+1;else high=mid;}"
    "const index=2*(next?low:low-1)+part;return index<0||index>=a.length?-1:a[index];}"
    "previousStartBoundary(i:number){return this.boundary(i,0,false);}"
    "previousEndBoundary(i:number){return this.boundary(i,1,false);}"
    "nextStartBoundary(i:number){return this.boundary(i,0,true);}"
    "nextEndBoundary(i:number){return this.boundary(i,1,true);}}";
