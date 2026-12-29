/* Geometry in android.graphics. Resolve imports before matching names
 * because java.awt also declares Point and Insets. */
enum {
  GRAPH_POINT = 1,
  GRAPH_RECT = 2,
  GRAPH_INSETS = 4,
  GRAPH_PARSE = 8,
  GRAPH_POINT_F = 16,
  GRAPH_RECT_F = 32,
  GRAPH_COLOR_MATRIX = 64,
  GRAPH_GL_MATRIX = 128,
  GRAPH_MATRIX44 = 256,
  GRAPH_FLOAT = GRAPH_POINT_F | GRAPH_RECT_F,
  GRAPH_POINTS = GRAPH_POINT | GRAPH_POINT_F,
  GRAPH_RECTS = GRAPH_RECT | GRAPH_RECT_F
};

static int graphics_kind(Java *j, const char *owner) {
  if (!owner || java_profile() == JAVA_JDK) {
    return 0;
  }
  if (!strchr(owner, '.')) {
    Name *declared = lookup(j->declared_types, owner);
    if (declared) {
      owner = declared->type;
      if (!owner) {
        return 0;
      }
    } else if (!strcmp(owner, "Matrix") && lookup(j->imports, "android.opengl")) {
      return GRAPH_GL_MATRIX;
    } else if (!lookup(j->imports, "android.graphics")) {
      return 0;
    }
  }
  if (strchr(owner, '.')) {
    if (!strcmp(owner, "android.opengl.Matrix")) {
      return GRAPH_GL_MATRIX;
    }
    if (strncmp(owner, "android.graphics.", 17)) {
      return 0;
    }
    owner += 17;
  }
  if (!strcmp(owner, "Point")) {
    return GRAPH_POINT;
  }
  if (!strcmp(owner, "Rect")) {
    return GRAPH_RECT;
  }
  if (!strcmp(owner, "PointF")) {
    return GRAPH_POINT_F;
  }
  if (!strcmp(owner, "RectF")) {
    return GRAPH_RECT_F;
  }
  if (!strcmp(owner, "Matrix44")) {
    return GRAPH_MATRIX44;
  }
  if (!strcmp(owner, "ColorMatrix")) {
    return GRAPH_COLOR_MATRIX;
  }
  return !strcmp(owner, "Insets") ? GRAPH_INSETS : 0;
}

static const char *graphics_type(Java *j, int kind) {
  j->graphics |= kind;
  if (kind == GRAPH_GL_MATRIX) {
    return "$GLMatrix";
  }
  if (kind == GRAPH_MATRIX44) {
    j->numeric |= 2;
    return "$GraphicsMatrix44";
  }
  if (kind == GRAPH_POINT) {
    return "$GraphicsPoint";
  }
  j->numeric |= 1;
  if (kind == GRAPH_COLOR_MATRIX) {
    return "$GraphicsColorMatrix";
  }
  if (kind & GRAPH_FLOAT) {
    j->builders = j->math_calls = 1;
    j->numeric |= 3;
    return kind == GRAPH_POINT_F ? "$GraphicsPointF" : "$GraphicsRectF";
  }
  return kind == GRAPH_RECT ? "$GraphicsRect" : "$GraphicsInsets";
}

/* Convert integral arguments at the call boundary, before comparisons and
 * arithmetic. Copy constructors and object overloads keep their references. */
static int graphics_arguments(Java *j, int kind, const char *method) {
  if (!(kind & (GRAPH_FLOAT | GRAPH_COLOR_MATRIX))) {
    return argument_list(j, NULL);
  }
  expect(j, "(");
  write_word(j, "(");
  int count = 0;
  if (!token_is(&j->l, ")")) {
    do {
      if (count++) {
        write_word(j, ",");
      }
      size_t start = j->length;
      const char *arg = operation(j, 2);
      if (kind == GRAPH_COLOR_MATRIX && count == 1 && !strcmp(method, "setRotate")) {
        if (!integral(arg)) {
          error(j, "rotation axis must be an integer");
        }
        continue;
      }
      if (kind == GRAPH_COLOR_MATRIX && strchr(arg, '[') && strcmp(arg, "float[]")) {
        error(j, "ColorMatrix requires a float array");
      }
      if (integral(arg) || !strcmp(arg, "long")) {
        wrap(j, start, "$javaF32(", ")");
      }
      if (!strcmp(arg, "double")) {
        error(j, "geometry requires float coordinates");
      }
    } while (take(j, ","));
  }
  expect(j, ")");
  write_word(j, ")");
  return count;
}

static void graphics_constructor(Java *j, int kind, Lexer look) {
  if (kind == GRAPH_INSETS) {
    error(j, "use Insets.of to construct insets");
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  size_t start = j->length;
  int count = graphics_arguments(j, kind, "<init>");
  if ((kind == GRAPH_GL_MATRIX || kind == GRAPH_MATRIX44) && count) {
    error(j, "Matrix takes no arguments");
  }
  if (kind == GRAPH_COLOR_MATRIX && count > 1) {
    error(j, "ColorMatrix takes at most one source");
  }
  if (count != 0 && count != 1 && count != (kind & GRAPH_POINTS ? 2 : 4)) {
    error(j, "invalid Android geometry constructor");
  }
  const char *type = graphics_type(j, kind);
  wrap(j, start, count == 1 ? format(j, "%sCopy", type) : format(j, "new %s", type),
       "");
}

#include "android_gl_matrix.h"
#include "android_matrix44.h"

static const struct {
  int kind;
  const char *name, *result;
  int arity;
} graphics_statics[] = {
    {GRAPH_GL_MATRIX, "length", "float", 3},
    {GRAPH_GL_MATRIX, "setIdentityM", "void", 2},
    {GRAPH_GL_MATRIX, "multiplyMM", "void", 6},
    {GRAPH_GL_MATRIX, "multiplyMV", "void", 6},
    {GRAPH_GL_MATRIX, "transposeM", "void", 4},
    {GRAPH_GL_MATRIX, "invertM", "boolean", 4},
    {GRAPH_GL_MATRIX, "scaleM", "void", 5},
    {GRAPH_GL_MATRIX, "translateM", "void", 5},
    {GRAPH_GL_MATRIX, "rotateM", "void", 6},
    {GRAPH_GL_MATRIX, "setRotateM", "void", 6},
    {GRAPH_GL_MATRIX, "setRotateEulerM", "void", 5},
    {GRAPH_GL_MATRIX, "setRotateEulerM2", "void", 5},
    {GRAPH_GL_MATRIX, "setLookAtM", "void", 11},
    {GRAPH_GL_MATRIX, "orthoM", "void", 8},
    {GRAPH_GL_MATRIX, "frustumM", "void", 8},
    {GRAPH_GL_MATRIX, "perspectiveM", "void", 6},
    {GRAPH_POINT_F, "length", "float", 2},
    {GRAPH_RECT_F, "intersects", "boolean", 2},
    {GRAPH_RECT, "intersects", "boolean", 2},
    {GRAPH_RECT, "unflattenFromString", "android.graphics.Rect", 1},
    {GRAPH_INSETS, "NONE", "android.graphics.Insets", -1},
    {GRAPH_INSETS, "of", "android.graphics.Insets", 4},
    {GRAPH_INSETS, "add", "android.graphics.Insets", 2},
    {GRAPH_INSETS, "subtract", "android.graphics.Insets", 2},
    {GRAPH_INSETS, "min", "android.graphics.Insets", 2},
    {GRAPH_INSETS, "max", "android.graphics.Insets", 2},
};

static const char *graphics_static(Java *j, int kind, const char *name, Lexer look) {
  for (size_t i = 0; i < sizeof graphics_statics / sizeof *graphics_statics; i++) {
    if (kind != graphics_statics[i].kind || strcmp(name, graphics_statics[i].name)) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    const char *type = graphics_type(j, kind);
    size_t start = j->length;
    int arity = graphics_statics[i].arity;
    if (kind == GRAPH_GL_MATRIX) {
      gl_matrix_call(j, name, arity);
      return graphics_statics[i].result;
    }
    int count = arity < 0 ? -1 : graphics_arguments(j, kind, name);
    if (!strcmp(name, "of") && count == 1) {
      name = "fromRect";
    } else if (count != arity) {
      error(j, "invalid Android geometry arguments");
    }
    if (!strcmp(name, "unflattenFromString")) {
      j->graphics |= GRAPH_PARSE;
      j->wrappers = j->builders = j->math_calls = 1;
      j->numeric |= 3;
    }
    /* The Java return type is Rect even when parsing produces null. */
    wrap(j, start, format(j, "%s_%s", type, name),
         !strcmp(name, "unflattenFromString") && !token_is(&j->l, ".") ? "!" : "");
    return graphics_statics[i].result;
  }
  return NULL;
}

static const char *graphics_member(Java *j, int kind, const char *name) {
  if (kind == GRAPH_MATRIX44) {
    return matrix44_member(j, name);
  }
  if (!token_is(&j->l, "(")) {
    if (kind == GRAPH_COLOR_MATRIX) {
      return NULL;
    }
    int field = kind & GRAPH_POINTS
                    ? !strcmp(name, "x") || !strcmp(name, "y")
                    : !strcmp(name, "left") || !strcmp(name, "top") ||
                          !strcmp(name, "right") || !strcmp(name, "bottom");
    if (!field) {
      return NULL;
    }
    if (kind == GRAPH_INSETS &&
        ((j->l.token.kind == TOK_OPERATOR && parse_precedence(j->l.token.text) == 2) ||
         token_is(&j->l, "++") || token_is(&j->l, "--"))) {
      error(j, "Insets fields are final");
    }
    write_word(j, format(j, ".%s", name));
    return kind & GRAPH_FLOAT ? "float" : "int";
  }

  /* Java overloads with distinct arities use separate typed implementations. */
  static const struct {
    int kinds;
    const char *name, *arities, *result;
  } methods[] = {
      {GRAPH_COLOR_MATRIX, "getArray", "0", "float[]"},
      {GRAPH_COLOR_MATRIX, "set", "1", "void"},
      {GRAPH_COLOR_MATRIX, "reset", "0", "void"},
      {GRAPH_COLOR_MATRIX, "setScale", "4", "void"},
      {GRAPH_COLOR_MATRIX, "setRotate", "2", "void"},
      {GRAPH_COLOR_MATRIX, "setConcat", "2", "void"},
      {GRAPH_COLOR_MATRIX, "preConcat", "1", "void"},
      {GRAPH_COLOR_MATRIX, "postConcat", "1", "void"},
      {GRAPH_COLOR_MATRIX, "setSaturation", "1", "void"},
      {GRAPH_COLOR_MATRIX, "setRGB2YUV", "0", "void"},
      {GRAPH_COLOR_MATRIX, "setYUV2RGB", "0", "void"},
      {GRAPH_POINTS, "negate", "0", "void"},
      {GRAPH_POINT_F, "length", "0", "float"},
      {GRAPH_POINT_F, "set", "12", "void"},
      {GRAPH_RECT_F, "inset", "2", "void"},
      {GRAPH_RECT_F, "round", "1", "void"},
      {GRAPH_RECT_F, "roundOut", "1", "void"},
      {GRAPH_POINT, "set", "2", "void"},
      {GRAPH_POINTS, "equals", "12", "boolean"},
      {GRAPH_POINTS | GRAPH_RECTS, "offset", "2", "void"},
      {GRAPH_RECTS, "setEmpty", "0", "void"},
      {GRAPH_RECTS, "set", "14", "void"},
      {GRAPH_RECTS, "sort", "0", "void"},
      {GRAPH_RECTS, "offsetTo", "2", "void"},
      {GRAPH_RECT, "inset", "124", "void"},
      {GRAPH_RECTS, "union", "124", "void"},
      {GRAPH_RECTS, "contains", "124", "boolean"},
      {GRAPH_RECTS, "isEmpty", "0", "boolean"},
      {GRAPH_RECTS, "intersect", "14", "boolean"},
      {GRAPH_RECTS, "intersects", "4", "boolean"},
      {GRAPH_RECTS, "setIntersect", "2", "boolean"},
      {GRAPH_RECTS, "width", "0", "int"},
      {GRAPH_RECTS, "height", "0", "int"},
      {GRAPH_RECTS, "centerX", "0", "int"},
      {GRAPH_RECTS, "centerY", "0", "int"},
      {GRAPH_RECT, "exactCenterX", "0", "float"},
      {GRAPH_RECT, "exactCenterY", "0", "float"},
      {GRAPH_RECTS, "toShortString", "0", "String"},
      {GRAPH_RECT, "flattenToString", "0", "String"},
      {GRAPH_POINTS | GRAPH_RECTS | GRAPH_INSETS, "describeContents", "0", "int"},
  };

  for (size_t i = 0; i < sizeof methods / sizeof *methods; i++) {
    if (!(methods[i].kinds & kind) || strcmp(name, methods[i].name)) {
      continue;
    }
    size_t start = j->length;
    int count = graphics_arguments(j, kind, name);
    if (count > 4 || !strchr(methods[i].arities, '0' + count)) {
      error(j, "invalid geometry method arity");
    }
    int suffix = methods[i].arities[1] && (strcmp(name, "equals") || count != 1);
    wrap(j, start, suffix ? format(j, ".%s%d", name, count) : format(j, ".%s", name),
         "");
    if (kind == GRAPH_RECT_F && !strcmp(methods[i].result, "int") &&
        strcmp(name, "describeContents")) {
      return "float";
    }
    return methods[i].result;
  }
  return NULL;
}

static const char graphics_point_support[] =
    "class "
    "$GraphicsPoint{x:number;y:number;constructor(x:number=0,y:number=0){this.x=x;this."
    "y=y;}"
    "set(x:number,y:number){this.x=x;this.y=y;}"
    "offset(x:number,y:number){this.set((this.x+x)|0,(this.y+y)|0);}"
    "negate(){this.set((-this.x)|0,(-this.y)|0);}"
    "equals2(x:number,y:number){return this.x===x&&this.y===y;}"
    "equals(o:any):boolean{return o instanceof $GraphicsPoint&&this.equals2(o.x,o.y);}"
    "hashCode(){return (31*this.x+this.y)|0;}"
    "toString(){return 'Point('+this.x+', '+this.y+')';}describeContents(){return 0;}}"
    "function $GraphicsPointCopy(p:$GraphicsPoint|null):$GraphicsPoint{"
    "if(p===null)throw new Error('NullPointerException');return new "
    "$GraphicsPoint(p.x,p.y);}";

static const char graphics_rect_support[] =
    "class $GraphicsRect{left:number;top:number;right:number;bottom:number;"
    "constructor(l:number=0,t:number=0,r:number=0,b:number=0){this.left=l;this.top=t;"
    "this.right=r;this.bottom=b;}"
    "set4(l:number,t:number,r:number,b:number){this.left=l;this.top=t;this.right=r;"
    "this.bottom=b;}"
    "set1(a:$GraphicsRect){this.set4(a.left,a.top,a.right,a.bottom);}"
    "setEmpty(){this.set4(0,0,0,0);}isEmpty(){return "
    "this.left>=this.right||this.top>=this.bottom;}"
    "width(){return (this.right-this.left)|0;}height(){return "
    "(this.bottom-this.top)|0;}"
    "centerX(){return (this.left+this.right)>>1;}centerY(){return "
    "(this.top+this.bottom)>>1;}"
    "exactCenterX(){return $javaF32((this.left+this.right)|0)*0.5;}"
    "exactCenterY(){return $javaF32((this.top+this.bottom)|0)*0.5;}"
    "offset(x:number,y:number){this.set4((this.left+x)|0,(this.top+y)|0,(this.right+x)|"
    "0,(this.bottom+y)|0);}"
    "offsetTo(x:number,y:number){this.offset(x-this.left,y-this.top);}"
    "inset4(l:number,t:number,r:number,b:number){this.set4((this.left+l)|0,(this.top+t)"
    "|0,(this.right-r)|0,(this.bottom-b)|0);}"
    "inset2(x:number,y:number){this.inset4(x,y,x,y);}"
    "inset1(a:$GraphicsInsets){this.inset4(a.left,a.top,a.right,a.bottom);}"
    "contains2(x:number,y:number){return "
    "this.left<=x&&x<this.right&&this.top<=y&&y<this.bottom;}"
    "contains4(l:number,t:number,r:number,b:number){return "
    "!this.isEmpty()&&this.left<=l&&this.top<=t&&this.right>=r&&this.bottom>=b;}"
    "contains1(a:$GraphicsRect){return "
    "!this.isEmpty()&&this.contains4(a.left,a.top,a.right,a.bottom);}"
    "intersects(l:number,t:number,r:number,b:number){return "
    "this.left<r&&l<this.right&&this.top<b&&t<this.bottom;}"
    "intersect4(l:number,t:number,r:number,b:number){if(!this.intersects(l,t,r,b))"
    "return false;"
    "this.set4(Math.max(this.left,l),Math.max(this.top,t),Math.min(this.right,r),Math."
    "min(this.bottom,b));return true;}"
    "intersect1(a:$GraphicsRect){return "
    "this.intersect4(a.left,a.top,a.right,a.bottom);}"
    "setIntersect(a:$GraphicsRect,b:$GraphicsRect){if(!$GraphicsRect_intersects(a,b))"
    "return false;"
    "this.set4(Math.max(a.left,b.left),Math.max(a.top,b.top),Math.min(a.right,b.right),"
    "Math.min(a.bottom,b.bottom));return true;}"
    "union4(l:number,t:number,r:number,b:number){if(l>=r||t>=b)return;if(this.isEmpty()"
    ")this.set4(l,t,r,b);"
    "else "
    "this.set4(Math.min(this.left,l),Math.min(this.top,t),Math.max(this.right,r),Math."
    "max(this.bottom,b));}"
    "union1(a:$GraphicsRect){this.union4(a.left,a.top,a.right,a.bottom);}"
    "union2(x:number,y:number){if(x<this.left)this.left=x;else "
    "if(x>this.right)this.right=x;"
    "if(y<this.top)this.top=y;else if(y>this.bottom)this.bottom=y;}"
    "sort(){this.set4(Math.min(this.left,this.right),Math.min(this.top,this.bottom),"
    "Math.max(this.left,this.right),Math.max(this.top,this.bottom));}"
    "equals(a:any):boolean{return a instanceof "
    "$GraphicsRect&&a.left===this.left&&a.top===this.top&&a.right===this.right&&a."
    "bottom===this.bottom;}"
    "hashCode(){return (((this.left*31+this.top)*31+this.right)*31+this.bottom)|0;}"
    "toString(){return 'Rect('+this.left+', '+this.top+' - '+this.right+', "
    "'+this.bottom+')';}"
    "toShortString(){return "
    "'['+this.left+','+this.top+']['+this.right+','+this.bottom+']';}"
    "flattenToString(){return ''+this.left+' '+this.top+' '+this.right+' "
    "'+this.bottom;}describeContents(){return 0;}}"
    "function $GraphicsRectCopy(a:$GraphicsRect|null):$GraphicsRect{return "
    "a===null?new $GraphicsRect():new $GraphicsRect(a.left,a.top,a.right,a.bottom);}"
    "function $GraphicsRect_intersects(a:$GraphicsRect,b:$GraphicsRect):boolean{return "
    "a.intersects(b.left,b.top,b.right,b.bottom);}";

static const char graphics_parse_support[] =
    "function $GraphicsRect_unflattenFromString(s:string|null):$GraphicsRect|null{"
    "if(s===null)return null;const parts=s.split(' ');if(parts.length!==4)return null;"
    /* A malformed later field must reject the whole string before parsing an
     * earlier out-of-range integer. Android first matches the full pattern. */
    "for(let i=0;i<4;i++){const part=parts[i];let k=part.charAt(0)==='-'?1:0;"
    "if(k===part.length)return null;for(;k<part.length;k++){const "
    "c=part.charCodeAt(k);if(c<48||c>57)return null;}}"
    "return new "
    "$GraphicsRect($boxInt(parts[0],10,32,false,false),$boxInt(parts[1],10,32,false,"
    "false),"
    "$boxInt(parts[2],10,32,false,false),$boxInt(parts[3],10,32,false,false));}";

static const char graphics_insets_support[] =
    "class $GraphicsInsets{left:number;top:number;right:number;bottom:number;"
    "constructor(l:number,t:number,r:number,b:number){this.left=l;this.top=t;this."
    "right=r;this.bottom=b;}"
    "equals(a:any):boolean{return a instanceof "
    "$GraphicsInsets&&a.left===this.left&&a.top===this.top&&a.right===this.right&&a."
    "bottom===this.bottom;}"
    "hashCode(){return (((this.left*31+this.top)*31+this.right)*31+this.bottom)|0;}"
    "toString(){return 'Insets{left='+this.left+', top='+this.top+', "
    "right='+this.right+', bottom='+this.bottom+'}';}"
    "describeContents(){return 0;}}"
    "const $GraphicsInsets_NONE=new $GraphicsInsets(0,0,0,0);"
    "function $GraphicsInsets_of(l:number,t:number,r:number,b:number):$GraphicsInsets{"
    "if(l===0&&t===0&&r===0&&b===0)return $GraphicsInsets_NONE;return new "
    "$GraphicsInsets(l,t,r,b);}"
    "function $GraphicsInsets_fromRect(a:$GraphicsRect|null):$GraphicsInsets{return "
    "a===null?$GraphicsInsets_NONE:$GraphicsInsets_of(a.left,a.top,a.right,a.bottom);}"
    "function $GraphicsInsets_add(a:$GraphicsInsets,b:$GraphicsInsets):$GraphicsInsets{"
    "return "
    "$GraphicsInsets_of((a.left+b.left)|0,(a.top+b.top)|0,(a.right+b.right)|0,(a."
    "bottom+b.bottom)|0);}"
    "function "
    "$GraphicsInsets_subtract(a:$GraphicsInsets,b:$GraphicsInsets):$GraphicsInsets{"
    "return "
    "$GraphicsInsets_of((a.left-b.left)|0,(a.top-b.top)|0,(a.right-b.right)|0,(a."
    "bottom-b.bottom)|0);}"
    "function $GraphicsInsets_min(a:$GraphicsInsets,b:$GraphicsInsets):$GraphicsInsets{"
    "return "
    "$GraphicsInsets_of(Math.min(a.left,b.left),Math.min(a.top,b.top),Math.min(a.right,"
    "b.right),Math.min(a.bottom,b.bottom));}"
    "function $GraphicsInsets_max(a:$GraphicsInsets,b:$GraphicsInsets):$GraphicsInsets{"
    "return "
    "$GraphicsInsets_of(Math.max(a.left,b.left),Math.max(a.top,b.top),Math.max(a.right,"
    "b.right),Math.max(a.bottom,b.bottom));}";

#include "android_float_geometry.h"
#include "android_color_matrix.h"

static void emit_graphics(Java *j) {
  if (j->graphics & (GRAPH_GL_MATRIX | GRAPH_MATRIX44)) {
    wrap(j, 0, graphics_product_support, "");
  }
  if (j->graphics & GRAPH_MATRIX44) {
    wrap(j, 0, graphics_matrix44_support, "");
  }
  if (j->graphics & GRAPH_GL_MATRIX) {
    emit_gl_matrix(j);
  }
  if (j->graphics & GRAPH_COLOR_MATRIX) {
    wrap(j, 0, graphics_color_matrix_support, "");
  }
  if (j->graphics & GRAPH_FLOAT) {
    wrap(j, 0, graphics_float_support, "");
  }
  if (j->graphics & GRAPH_POINT_F) {
    wrap(j, 0, graphics_point_f_support, "");
  }
  if (j->graphics & GRAPH_RECT_F) {
    wrap(j, 0, graphics_rect_f_support, "");
  }
  if (j->graphics & GRAPH_POINTS) {
    wrap(j, 0, graphics_point_support, "");
  }
  if (j->graphics & GRAPH_PARSE) {
    wrap(j, 0, graphics_parse_support, "");
  }
  if (j->graphics & (GRAPH_RECTS | GRAPH_INSETS)) {
    wrap(j, 0, graphics_rect_support, "");
    wrap(j, 0, graphics_insets_support, "");
  }
}
