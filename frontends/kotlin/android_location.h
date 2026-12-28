/* Location status is independent of Bluetooth permission and scan state. */
static void use_location(Parser *p) {
  p->location_used = p->android_context = p->map_used = 1;
}

static Text location_compat(Parser *p, Text n, Text owner) {
  Parser look = *p;
  if (!owner && !strcmp(n, "androidx") && take(&look, ".") && take(&look, "core") &&
      take(&look, ".") && take(&look, "location") && take(&look, ".") &&
      take(&look, "LocationManagerCompat")) {
    *p = look;
  } else if (!(owner &&
               !strcmp(owner, "androidx.core.location.LocationManagerCompat")) &&
             !(!owner && !strcmp(n, "LocationManagerCompat") &&
               has(p->wildcards, "androidx.core.location."))) {
    return NULL;
  }
  use_location(p);
  look = *p;
  if (take(&look, ".") && take(&look, "isLocationEnabled") && at(&look, "(")) {
    *p = look;
    Text manager = arguments(p);
    Text enabled = fmt(p, "$KLocationManagerCompat.isLocationEnabled(%s)", manager);
    look = *p;
    if (take(&look, ".") && take(&look, "not") && take(&look, "(") &&
        take(&look, ")")) {
      *p = look;
      return fmt(p, "(!%s)", enabled);
    }
    return enabled;
  }
  return "$KLocationManagerCompat";
}

static const char location_support[] =
    "const $locationHost=$kService('location-settings');\n"
    "function $locationQuery(op:string):boolean{const value=$locationHost(op);"
    "if(value==='true'||value==='false')return value==='true';"
    "throw {$exception:value==='SecurityException'?value:'IllegalStateException',"
    "message:'Cannot query Android location settings'};}\n"
    "class $KLocationManager{get isLocationEnabled():boolean{return "
    "$locationQuery('enabled');}}\n"
    "const $locationManager=new $KLocationManager();\n"
    "class $KLocationManagerCompat{static "
    "isLocationEnabled(manager:$KLocationManager):boolean{"
    "return manager.isLocationEnabled;}}\n";
