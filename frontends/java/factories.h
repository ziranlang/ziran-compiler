/* The List, Set and Map factories reject nulls and duplicate keys before
 * publishing the immutable value. Bulk algorithms operate on the caller's list. */
static const char *factory_call(Java *j) {
  if (token_is(&j->l, "new")) {
    Lexer look = j->l;
    lex_next(&look);
    Name *import =
        look.token.kind == TOK_NAME ? lookup(j->declared_types, look.token.text) : NULL;
    if (import && import->type && !strcmp(import->type, "java.util.Properties")) {
      lex_next(&look);
    } else if (!token_take(&look, "java") || !token_take(&look, ".") ||
               !token_take(&look, "util") || !token_take(&look, ".") ||
               !token_take(&look, "Properties")) {
      return NULL;
    }
    if (!token_is(&look, "(")) {
      return NULL;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->maps = 1;
    write_word(j, "new $StringMap");
    argument_list(j, "'Properties'");
    return "java.util.Properties";
  }
  if (j->l.token.kind != TOK_NAME ||
      (!token_is(&j->l, "java") && !lookup(j->declared_types, j->l.token.text))) {
    return NULL;
  }

  Lexer member;
  const char *entry = sdk_call(j, "java.util.Map.Entry", &member);
  if (entry && (!strcmp(entry, "comparingByKey") ||
                !strcmp(entry, "comparingByValue") || !strcmp(entry, "copyOf"))) {
    while (j->l.token.start < member.token.start) {
      next(j);
    }
    j->maps = 1;
    if (!strcmp(entry, "copyOf")) {
      write_word(j, "$copyEntry");
      arguments(j);
      return "java.util.Map.Entry";
    }
    j->entry_order = j->builders = j->functions = 1;
    write_word(j, "$entryOrder");
    argument_list(j, !strcmp(entry, "comparingByKey") ? "true" : "false");
    return "java.util.Comparator";
  }

  static const struct {
    const char *owner, *method, *storage;
  } sized[] = {
      {"java.util.HashMap", "newHashMap", "HashMap"},
      {"java.util.LinkedHashMap", "newLinkedHashMap", "LinkedHashMap"},
      {"java.util.HashSet", "newHashSet", "HashSet"},
      {"java.util.LinkedHashSet", "newLinkedHashSet", "LinkedHashSet"},
      {"java.util.concurrent.ConcurrentHashMap", "newKeySet", "ConcurrentKeySet"}};

  for (size_t i = 0; i < sizeof sized / sizeof *sized; i++) {
    Lexer look;
    const char *method = sdk_call(j, sized[i].owner, &look);
    if (!method || strcmp(method, sized[i].method)) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->maps = 1;
    write_word(j,
               strstr(sized[i].storage, "Map") ? "new $StringMap" : "new $StringSet");
    argument_list(j, format(j, "'%s'", sized[i].storage));
    return !strcmp(method, "newKeySet")
               ? "java.util.concurrent.ConcurrentHashMap.KeySetView"
               : sized[i].owner;
  }
  static const char *types[] = {"java.util.List", "java.util.Set", "java.util.Map",
                                "java.util.Collections"};
  for (int i = 0; i < 4; i++) {
    Lexer look;
    const char *m = sdk_member(j, types[i], &look);
    if (!m) {
      continue;
    }
    const int field = i == 3 && (!strcmp(m, "EMPTY_LIST") || !strcmp(m, "EMPTY_MAP") ||
                                 !strcmp(m, "EMPTY_SET"));
    if (!field && !token_is(&look, "(")) {
      return NULL;
    }
    if (i < 3 && strcmp(m, "of") && strcmp(m, "copyOf") &&
        (i != 2 || (strcmp(m, "entry") && strcmp(m, "ofEntries")))) {
      return NULL;
    }
    if (i == 3 && !field) {
      static const char *ops[] = {"singleton",
                                  "singletonList",
                                  "singletonMap",
                                  "emptyList",
                                  "emptySet",
                                  "emptyMap",
                                  "emptySortedSet",
                                  "emptySortedMap",
                                  "emptyNavigableSet",
                                  "emptyNavigableMap",
                                  "emptyIterator",
                                  "emptyListIterator",
                                  "emptyEnumeration",
                                  "nCopies",
                                  "addAll",
                                  "binarySearch",
                                  "copy",
                                  "disjoint",
                                  "enumeration",
                                  "fill",
                                  "frequency",
                                  "indexOfSubList",
                                  "lastIndexOfSubList",
                                  "list",
                                  "max",
                                  "min",
                                  "replaceAll",
                                  "reverse",
                                  "rotate",
                                  "sort",
                                  "swap",
                                  NULL};
      int k = 0;
      while (ops[k] && strcmp(m, ops[k])) {
        k++;
      }
      if (!ops[k]) {
        return NULL;
      }
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->factories = j->maps = j->sequences = 1;
    if (field) {
      write_word(j, format(j, "$collections('%s')", m));
    } else {
      write_word(j, i == 3 ? "$collections" : "$factory");
      argument_list(j, i == 3 ? format(j, "'%s'", m)
                              : format(j, "'%s','%s'", types[i] + 10, m));
    }
    return "Object";
  }
  return NULL;
}

static const char factory_support[] =
    "function $factory(type:string,op:string,...args:any[]):any{ "
    "const map=type==='Map';const set=type==='Set';const copying=op==='copyOf'; "
    "if(op==='entry'){if(args[0]===null||args[1]===null)throw new "
    "Error('NullPointerException');return new $Pair(args[0],args[1]);} "
    "const "
    "data=copying?(map?args[0].ordered():args[0].toArray()):args.length===1&&Array."
    "isArray("
    "args[0])?args[0]:args; "
    "if(map){const m=new $StringMap('HashMap');const "
    "pairs=copying||op==='ofEntries';for(let "
    "i=0;i<data.length;i+=pairs?1:2){if(data[i]===null)throw new "
    "Error('NullPointerException');const k=pairs?data[i].getKey():data[i];const "
    "v=pairs?data[i].getValue():data[i+1];if(k===null||v===null)throw new "
    "Error('NullPointerException');if(m.containsKey(k))throw new "
    "Error('IllegalArgumentException');m.put(k,v);}m.frozen=true;return m;} "
    "const result:any=set?new $StringSet('HashSet'):new $Sequence('ArrayList');for(let "
    "i=0;i<data.length;i++){const x=data[i];if(x===null)throw new "
    "Error('NullPointerException');if(!result.add(x)&&!copying)throw new "
    "Error('IllegalArgumentException');}if(set)result.m.frozen=true;else "
    "result.frozen=true;return result;} "
    "function $order(x:any,y:any,c:any):number{if(c!=null)return "
    "c.compare(x,y);if(x===null||y===null)throw new "
    "Error('NullPointerException');return x<y?-1:x>y?1:0;} "
    "function $collections(op:string,...args:any[]):any{ "
    "const a=args[0];const b=args[1];const c=args[2]; "
    "if(op==='emptyEnumeration'||op==='emptyListIterator'||op==='emptyIterator')return "
    "new $SeqIterator([],0,1); "
    "if(op==='enumeration')return a.iterator();if(op==='list'){const l=new "
    "$Sequence('ArrayList');while(a.hasMoreElements())l.add(a.nextElement());return "
    "l;} "
    "if(op==='EMPTY_LIST'||op==='emptyList'||op==='singletonList'||op==='nCopies'){"
    "const l=new "
    "$Sequence('ArrayList');if(op==='singletonList')l.add(a);if(op==='nCopies'){if(a<0)"
    "throw new Error('IllegalArgumentException');for(let "
    "i=0;i<a;i++)l.add(b);}l.frozen=true;return l;} "
    "if(op==='EMPTY_MAP'||op==='emptyMap'||op==='emptySortedMap'||op==='"
    "emptyNavigableMap'||op==='singletonMap'){const m=new "
    "$StringMap(op==='emptySortedMap'||op==='emptyNavigableMap'?'TreeMap':'HashMap');"
    "if(op==='singletonMap')m.put(a,b);m.frozen=true;return m;} "
    "if(op==='EMPTY_SET'||op==='emptySet'||op==='emptySortedSet'||op==='"
    "emptyNavigableSet'||op==='singleton'){const s=new "
    "$StringSet(op==='emptySortedSet'||op==='emptyNavigableSet'?'TreeSet':'HashSet');"
    "if(op==='singleton')s.add(a);s.m.frozen=true;return s;} "
    "if(op==='addAll'){const "
    "data=args.length===2&&Array.isArray(b)?b:args.slice(1);let changed=false;for(let "
    "i=0;i<data.length;i++)if(a.add(data[i]))changed=true;return changed;} "
    "const n=a.size();if(op==='sort'){a.sort(b==null?null:b);return;} "
    "if(op==='copy'){if(b.size()>n)throw new "
    "Error('IndexOutOfBoundsException');for(let "
    "i=0;i<b.size();i++)a.set(i,b.get(i));return;} "
    "if(op==='swap'){const x=a.get(b);a.set(b,a.get(c));a.set(c,x);return;} "
    "if(op==='reverse'||op==='rotate'){const data=a.toArray();for(let "
    "i=0;i<n;i++)a.set(i,data[op==='reverse'?n-1-i:((i-b)%n+n)%n]);return;} "
    "if(op==='fill'||op==='replaceAll'){let changed=false;for(let "
    "i=0;i<n;i++)if(op==='fill'||a.get(i)===b){a.set(i,op==='fill'?b:c);changed=true;}"
    "return changed;} "
    "if(op==='binarySearch'){let lo=0;let hi=n-1;while(lo<=hi){const "
    "mid=(lo+hi)>>>1;const d=$order(a.get(mid),b,c);if(d===0)return "
    "mid;if(d<0)lo=mid+1;else hi=mid-1;}return -lo-1;} "
    "if(op==='indexOfSubList'||op==='lastIndexOfSubList'){const "
    "last=n-b.size();for(let k=0;k<=last;k++){const "
    "i=op==='indexOfSubList'?k:last-k;let "
    "j=0;while(j<b.size()&&a.get(i+j)===b.get(j))j++;if(j===b.size())return i;}return "
    "-1;} "
    "const values=a.toArray();if(op==='frequency'){let count=0;for(let "
    "i=0;i<n;i++)if(values[i]===b)count++;return count;} "
    "if(op==='disjoint'){for(let i=0;i<n;i++)if(b.contains(values[i]))return "
    "false;return true;} "
    "if(n===0)throw new Error('NoSuchElementException');let best=values[0];for(let "
    "i=1;i<n;i++){const "
    "d=$order(values[i],best,b);if(op==='max'?d>0:d<0)best=values[i];}return best;} ";
