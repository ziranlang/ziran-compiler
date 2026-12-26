/* Java desktop value types. Keep overload selection in the frontend. */
static const char *awt_type(const char *owner) {
  const char *filter = image_filter_type(owner);
  if (filter) {
    return filter;
  }
  if (!strncmp(owner, "java.awt.", 9)) {
    owner += 9;
  } else {
    return NULL;
  }
  if (!strcmp(owner, "Panel") || !strcmp(owner, "Canvas") ||
      !strcmp(owner, "Container")) {
    return "$Swing";
  }
  if (!strcmp(owner, "JobAttributes")) {
    return "$JobAttributes";
  }
  if (!strcmp(owner, "PageAttributes")) {
    return "$PageAttributes";
  }
  if (!strcmp(owner, "image.renderable.ParameterBlock")) {
    return "$ParameterBlock";
  }
  if (!strcmp(owner, "print.Paper")) {
    return "$Paper";
  }
  if (!strcmp(owner, "print.PageFormat")) {
    return "$PageFormat";
  }
  if (!strcmp(owner, "print.Book") || !strcmp(owner, "print.Pageable")) {
    return "$Book";
  }
  if (!strcmp(owner, "GridBagConstraints")) {
    return "$GridConstraints";
  }
  if (!strcmp(owner, "ComponentOrientation")) {
    return "$Orientation";
  }
  if (!strcmp(owner, "GridLayout") || !strcmp(owner, "FlowLayout") ||
      !strcmp(owner, "CardLayout") || !strcmp(owner, "BorderLayout") ||
      !strcmp(owner, "LayoutManager") || !strcmp(owner, "LayoutManager2")) {
    return "$Layout";
  }
  if (!strcmp(owner, "Polygon")) {
    return "$Polygon";
  }
  if (!strcmp(owner, "GradientPaint")) {
    return "$Gradient";
  }
  if (!strcmp(owner, "Graphics") || !strcmp(owner, "Graphics2D")) {
    return "$AGraphics";
  }
  if (!strcmp(owner, "Color")) {
    return "$AColor";
  }
  if (!strcmp(owner, "Font")) {
    return "$AFont";
  }
  if (!strcmp(owner, "BasicStroke")) {
    return "$AStroke";
  }
  if (!strcmp(owner, "geom.AffineTransform")) {
    return "$Affine";
  }
  if (!strcmp(owner, "Insets")) {
    return "$Insets";
  }
  if (!strcmp(owner, "Point") || !strcmp(owner, "Dimension") ||
      !strcmp(owner, "Rectangle")) {
    return "$Box";
  }
  return NULL;
}

static const char *awt_constructor(Java *j, const char *owner, Lexer look) {
  if ((!strcmp(owner, "java.awt.Panel") || !strcmp(owner, "java.awt.Canvas") ||
       !strcmp(owner, "java.awt.Container")) &&
      token_is(&look, "(")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->swing = 1;
    write_word(j, "new $Swing");
    argument_list(j, format(j, "'%s'", owner + 9));
    return owner;
  }
  const char *type = awt_type(owner);
  if (!type || !token_is(&look, "(")) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->geometry = 1;
  j->awt = 1;
  j->numeric |= 1;
  if (!strcmp(type, "$ParameterBlock")) {
    j->sequences = 1;
    write_word(j, "new $ParameterBlock");
    argument_list(j, "new $Sequence('Vector')");
    return owner;
  }
  if (!strcmp(type, "$PageAttributes") || !strcmp(type, "$JobAttributes")) {
    static const char *page[] = {"ColorType.MONOCHROME",
                                 "MediaType.NA_LETTER",
                                 "MediaType.ISO_A4",
                                 "OrientationRequestedType.PORTRAIT",
                                 "OrientationRequestedType.LANDSCAPE",
                                 "OriginType.PHYSICAL",
                                 "PrintQualityType.DRAFT",
                                 "PrintQualityType.NORMAL",
                                 "PrintQualityType.HIGH",
                                 NULL};
    static const char *job[] = {
        "DefaultSelectionType.ALL",
        "DestinationType.PRINTER",
        "DialogType.NATIVE",
        "MultipleDocumentHandlingType.SEPARATE_DOCUMENTS_UNCOLLATED_COPIES",
        "SidesType.ONE_SIDED",
        NULL};
    const char **fields = !strcmp(type, "$PageAttributes") ? page : job;
    const char *defaults = "[";
    for (int i = 0; fields[i]; i++) {
      Name *entry = sdk_descriptor(j, format(j, "%s.%s", owner, fields[i]));
      defaults = format(j, "%s%s%s", defaults, i ? "," : "", entry->type);
    }
    if (fields == page) {
      j->locales = 1;
    }
    write_word(j, format(j, "new %s", type));
    argument_list(j, format(j, "%s%s]", defaults, fields == page ? ",$locales" : ""));
    return owner;
  }
  if (image_filter_type(owner)) {
    enable_images(j);
    write_word(j, format(j, "new %s", type));
    int tagged = !strcmp(type, "$Lookup") || !strcmp(type, "$Filter");
    argument_list(j, tagged ? format(j, "'%s'", owner + 15) : NULL);
    return owner;
  }
  if (!strcmp(type, "$AColor")) {
    // Preserve the overload even if a floating channel is exactly zero or one.
    expect(j, "(");
    size_t start = j->length;
    int normalized = 0;
    do {
      const char *kind = operation(j, 2);
      if (!strcmp(kind, "float")) {
        normalized = 1;
      }
      if (!token_is(&j->l, ",")) {
        break;
      }
      write_word(j, ",");
      next(j);
    } while (1);
    expect(j, ")");
    wrap(j, start, normalized ? "$normalizedColor(" : "new $AColor(", ")");
    return owner;
  }
  write_word(j, format(j, "new %s", type));
  argument_list(j, (!strcmp(type, "$Box") || !strcmp(type, "$Layout"))
                       ? format(j, "'%s'", owner + 9)
                       : NULL);
  return owner;
}

/* Hint tokens also originate inside image operations. Generate their labels
 * from the same JDK descriptors as the public fields, preserving identity. */
static void emit_hint_labels(Java *j) {
  static const char prefix[] = "java.awt.RenderingHints.";
  Java out = {.l = j->l};
  write_word(&out, "function $hintLabel(name:string):string{");
  for (size_t i = 0; i < sizeof jdk_descriptors / sizeof *jdk_descriptors; i++) {
    const JdkDescriptor *row = &jdk_descriptors[i];
    if (!strncmp(row->field, prefix, sizeof prefix - 1)) {
      write_word(&out, format(j, "if(name==='%s')return %s;",
                              row->field + sizeof prefix - 1, row->arguments));
    }
  }
  write_word(&out, "throw new Error('Unknown rendering hint');}");
  wrap(j, 0, out.buffer, "");
}

static const char *rendering_hint(Java *j) {
  Lexer look;
  const char *field = sdk_member(j, "java.awt.RenderingHints", &look);
  if (field) {
    static const struct {
      const char *group, *prefix, *values;
    } keys[] = {
        {"INTERPOLATION", "INTERPOLATION", "NEAREST_NEIGHBOR BILINEAR BICUBIC"},
        {"RENDERING", "RENDER", "DEFAULT SPEED QUALITY"},
        {"ANTIALIASING", "ANTIALIAS", "DEFAULT ON OFF"},
        {"ALPHA_INTERPOLATION", "ALPHA_INTERPOLATION", "DEFAULT SPEED QUALITY"},
        {"COLOR_RENDERING", "COLOR_RENDER", "DEFAULT SPEED QUALITY"},
        {"DITHERING", "DITHER", "DEFAULT ENABLE DISABLE"},
        {"FRACTIONALMETRICS", "FRACTIONALMETRICS", "DEFAULT ON OFF"},
        {"STROKE_CONTROL", "STROKE", "DEFAULT NORMALIZE PURE"},
        {"RESOLUTION_VARIANT", "RESOLUTION_VARIANT", "BASE DEFAULT DPI_FIT SIZE_FIT"},
        {"TEXT_ANTIALIASING", "TEXT_ANTIALIAS",
         "DEFAULT GASP LCD_HBGR LCD_HRGB LCD_VBGR LCD_VRGB OFF ON"},
        {"TEXT_LCD_CONTRAST", "TEXT_LCD_CONTRAST", ""}};

    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
      const char *group = keys[i].group;
      int key = !strcmp(field, format(j, "KEY_%s", group));
      if (!key) {
        const char *value_group = keys[i].prefix;
        const char *prefix = format(j, "VALUE_%s_", value_group);
        if (strncmp(field, prefix, strlen(prefix))) {
          continue;
        }
        const char *value = field + strlen(prefix);
        const char *list = keys[i].values;
        int match = 0;
        while (*list) {
          size_t n = strcspn(list, " ");
          if (n == strlen(value) && !strncmp(list, value, n)) {
            match = 1;
            break;
          }
          list += n;
          if (*list) {
            list++;
          }
        }
        if (!match) {
          continue;
        }
      }
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      enable_images(j);
      write_word(
          j, format(j, "$hint('%s','%s',%s)", group, field, key ? "true" : "false"));
      return key ? "java.awt.RenderingHints.Key" : "Object";
    }
  }
  return NULL;
}

static const char *affine_factory(Java *j) {
  Lexer orientation;
  const char *field = sdk_member(j, "java.awt.ComponentOrientation", &orientation);
  if (field && (!strcmp(field, "LEFT_TO_RIGHT") || !strcmp(field, "RIGHT_TO_LEFT") ||
                !strcmp(field, "UNKNOWN"))) {
    while (j->l.token.start < orientation.token.start) {
      next(j);
    }
    j->awt = j->geometry = 1;
    j->numeric |= 1;
    write_word(j, !strcmp(field, "UNKNOWN")         ? "$unknownOrientation"
                  : !strcmp(field, "LEFT_TO_RIGHT") ? "$leftOrientation"
                                                    : "$rightOrientation");
    return "java.awt.ComponentOrientation";
  }
  const char *hint = rendering_hint(j);
  if (hint) {
    return hint;
  }
  Lexer look;
  const char *owner = "java.awt.geom.AffineTransform";
  const char *method = sdk_call(j, owner, &look);
  if (!method ||
      (strcmp(method, "getRotateInstance") &&
       strcmp(method, "getQuadrantRotateInstance") &&
       strcmp(method, "getShearInstance") && strcmp(method, "getScaleInstance") &&
       strcmp(method, "getTranslateInstance"))) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->awt = j->geometry = 1;
  j->numeric |= 1;
  write_word(j, format(j, "$Affine.%s", method));
  arguments(j);
  return owner;
}

static const char awt_support[] =
    "class $Box { "
    "kind:string;x:number=0;y:number=0;width:number=0;height:number=0; "
    "constructor(k:string,...p:any[]){this.kind=k;if(p.length>0){ "
    "if(k==='Point')this.setLocation(p[0],p[1]);else "
    "if(k==='Dimension')this.setSize(p[0],p[1]); "
    "else if(p.length===4)this.setBounds(p[0],p[1],p[2],p[3]);else if(typeof "
    "p[0]==='number')this.resize(p[0],p[1]);else{ "
    "if(p[0].kind!=='Dimension')this.move(p[0].x,p[0].y);if(p.length===2)this.setSize("
    "p[1]);else if(p[0].kind!=='Point')this.setSize(p[0]);}}} "
    "getX():number{return this.x;}getY():number{return "
    "this.y;}getWidth():number{return this.width;}getHeight():number{return "
    "this.height;} "
    "getLocation():$Box{return new $Box('Point',this.x,this.y);}getSize():$Box{return "
    "new $Box('Dimension',this.width,this.height);} "
    "getBounds():$Box{return new $Box('Rectangle',this);}getBounds2D():$Box{return "
    "this.getBounds();} "
    "move(x:number,y:number):void{this.x=x;this.y=y;}resize(w:number,h:number):void{"
    "this.width=w;this.height=h;} "
    "floor(v:number):number{const i=v|0;return i>v?i-1:i;} "
    "setSize(a:any,b:number=0):void{if(typeof "
    "a==='number')this.resize(-this.floor(-a),-this.floor(-b));else "
    "this.resize(a.width,a.height);} "
    "setLocation(a:any,b:number=0):void{if(typeof "
    "a==='number')this.move(this.floor(a+0.5),this.floor(b+0.5));else "
    "this.move(a.x,a.y);} "
    "translate(x:number,y:number):void{this.move((this.x+x)|0,(this.y+y)|0);} "
    "grow(x:number,y:number):void{this.translate(-x,-y);this.resize(this.width+2*x,"
    "this.height+2*y);} "
    "reshape(x:number,y:number,w:number,h:number):void{this.move(x,y);this.resize(w,h);"
    "} "
    "setBounds(a:any,b:number=0,w:number=0,h:number=0):void{if(typeof "
    "a==='number')this.reshape(a,b,w,h);else this.reshape(a.x,a.y,a.width,a.height);} "
    "setRect(x:number,y:number,w:number,h:number):void{const u=this.floor(x);const "
    "v=this.floor(y);this.reshape(u,v,w<0?this.floor(w):-this.floor(-x-w)-u,h<0?this."
    "floor(h):-this.floor(-y-h)-v);} "
    "isEmpty():boolean{return this.width<=0||this.height<=0;} "
    "inside(x:number,y:number):boolean{return "
    "x>=this.x&&y>=this.y&&x<this.x+this.width&&y<this.y+this.height;} "
    "contains(...p:any[]):boolean{if(p.length===2)return "
    "this.inside(p[0],p[1]);if(p.length===1&&p[0].kind==='Point')return "
    "this.inside(p[0].x,p[0].y); "
    "const r=p.length===1?p[0]:new $Box('Rectangle',p[0],p[1],p[2],p[3]);return "
    "r.width>=0&&r.height>=0&&this.inside(r.x,r.y)&&r.x+r.width<=this.x+this.width&&r."
    "y+r.height<=this.y+this.height;} "
    "outcode(x:number,y:number):number{return "
    "(this.width<=0?5:x<this.x?1:x>this.x+this.width?4:0)|(this.height<=0?10:y<this.y?"
    "2:y>this.y+this.height?8:0);} "
    "combine(r:$Box,u:boolean):$Box{if(u&&(this.width<0||this.height<0))return "
    "r.getBounds();if(u&&(r.width<0||r.height<0))return this.getBounds(); "
    "const x=(this.x<r.x)===u?this.x:r.x;const y=(this.y<r.y)===u?this.y:r.y;const "
    "a=this.x+this.width;const b=this.y+this.height;const c=r.x+r.width;const "
    "d=r.y+r.height; "
    "return new $Box('Rectangle',x,y,((a>c)===u?a:c)-x,((b>d)===u?b:d)-y);} "
    "intersection(r:$Box):$Box{return this.combine(r,false);}union(r:$Box):$Box{return "
    "this.combine(r,true);}intersects(r:$Box):boolean{return "
    "!this.intersection(r).isEmpty();} "
    "add(a:any,b:number=0):void{const r=typeof a==='number'?new "
    "$Box('Rectangle',a,b,0,0):new $Box('Rectangle',a);this.setBounds(this.union(r));} "
    "equals(r:any):boolean{return r instanceof "
    "$Box&&this.kind===r.kind&&this.x===r.x&&this.y===r.y&&this.width===r.width&&this."
    "height===r.height;} "
    "toString():string{const p='x='+this.x+',y='+this.y;const "
    "s='width='+this.width+',height='+this.height;return "
    "'java.awt.'+this.kind+'['+(this.kind==='Point'?p:this.kind==='Dimension'?s:p+','+"
    "s)+']';}} "
    "class $Insets{top:number=0;left:number=0;bottom:number=0;right:number=0; "
    "constructor(t:number,l:number,b:number,r:number){this.set(t,l,b,r);}set(t:number,"
    "l:number,b:number,r:number):void{this.top=t;this.left=l;this.bottom=b;this.right="
    "r;} "
    "clone():$Insets{return new "
    "$Insets(this.top,this.left,this.bottom,this.right);}equals(v:any):boolean{return "
    "v instanceof "
    "$Insets&&v.top===this.top&&v.left===this.left&&v.bottom===this.bottom&&v.right==="
    "this.right;} "
    "toString():string{return "
    "'java.awt.Insets[top='+this.top+',left='+this.left+',bottom='+this.bottom+',right="
    "'+this.right+']';}} "
    "function "
    "$normalizedColor(r:number,g:number,b:number,a:number=1):$AColor{if(r<0||r>1||g<0||"
    "g>1||b<0||b>1||a<0||a>1)throw new Error('IllegalArgumentException');const c=new "
    "$AColor(($javaF32(r*255)+0.5)|0,($javaF32(g*255)+0.5)|0,($javaF32(b*255)+0.5)|0,($"
    "javaF32(a*255)+0.5)|0);c.channels=[$javaF32(r),$javaF32(g),$javaF32(b),$javaF32(a)"
    "];return c;} "
    "class $AColor{rgb:number;channels:any=null; "
    "constructor(r:number,g?:any,b?:number,a:number=255){if(b===undefined)this.rgb=g==="
    "true?r|0:r|(-16777216);else{if(r<0||r>255||g<0||g>255||b<0||b>255||a<0||a>255)"
    "throw new Error('IllegalArgumentException');this.rgb=(a<<24)|(r<<16)|(g<<8)|b;}} "
    "getRGB():number{return this.rgb;}getRed():number{return "
    "(this.rgb>>>16)&255;}getGreen():number{return "
    "(this.rgb>>>8)&255;}getBlue():number{return "
    "this.rgb&255;}getAlpha():number{return this.rgb>>>24;} "
    "getTransparency():number{return "
    "this.getAlpha()===255?1:this.getAlpha()===0?2:3;}hashCode():number{return "
    "this.rgb;}equals(v:any):boolean{return v instanceof $AColor&&v.rgb===this.rgb;} "
    "toString():string{return "
    "'java.awt.Color[r='+this.getRed()+',g='+this.getGreen()+',b='+this.getBlue()+']';}"
    " "
    "light(v:number):number{return v===0?0:v<3?4:v>=179?255:(v/0.7)|0;} "
    "brighter():$AColor{if((this.rgb&16777215)===0)return new "
    "$AColor(3,3,3,this.getAlpha());return new "
    "$AColor(this.light(this.getRed()),this.light(this.getGreen()),this.light(this."
    "getBlue()),this.getAlpha());} "
    "darker():$AColor{return new "
    "$AColor(this.getRed()*0.7|0,this.getGreen()*0.7|0,this.getBlue()*0.7|0,this."
    "getAlpha());} "
    "getRGBColorComponents(out:any):number[]{const "
    "v=out===null?[]:out;if(this.channels!==null){for(let "
    "i=0;i<3;i++)v[i]=this.channels[i];return "
    "v;}v[0]=$javaF32(this.getRed()/255);v[1]=$javaF32(this.getGreen()/"
    "255);v[2]=$javaF32(this.getBlue()/255);return v;} "
    "getRGBComponents(out:any):number[]{const "
    "v=this.getRGBColorComponents(out);v[3]=this.channels===null?$javaF32(this."
    "getAlpha()/255):this.channels[3];return v;}getComponents(out:any):number[]{return "
    "this.getRGBComponents(out);}getColorComponents(out:any):number[]{return "
    "this.getRGBColorComponents(out);}} "
    "class $AFont{name:string;style:number;size:number;tx:$Affine=new $Affine(); "
    "constructor(n:string,s:number,z:number){this.name=n===null?'Default':n;this.style="
    "s>=0&&s<=3?s:0;this.size=z;} "
    "getName():string{return this.name;}getSize():number{return "
    "(this.size+0.5)|0;}getSize2D():number{return this.size;}getStyle():number{return "
    "this.style;} "
    "isBold():boolean{return (this.style&1)!==0;}isItalic():boolean{return "
    "(this.style&2)!==0;}isPlain():boolean{return this.style===0;} "
    "getTransform():$Affine{return this.tx.clone();}isTransformed():boolean{return "
    "!this.tx.isIdentity();} "
    "deriveFont(s:any,z?:any):$AFont{const f=new $AFont(this.name,s instanceof "
    "$Affine?this.style:s,typeof z==='number'?z:this.size);f.tx=s instanceof "
    "$Affine?s.clone():z instanceof $Affine?z.clone():this.tx.clone();return f;} "
    "equals(v:any):boolean{return v instanceof "
    "$AFont&&v.style===this.style&&v.name===this.name&&v.size===this.size&&this.tx."
    "equals(v.tx);}} "
    "class $AStroke{w:number;c:number;j:number;m:number;d:any;p:number; "
    "constructor(w:number=1,c:number=2,j:number=0,m:number=10,d:any=null,p:number=0){"
    "if(w<0||c<0||c>2||j<0||j>2||(j===0&&m<1))throw new "
    "Error('IllegalArgumentException'); "
    "if(d!==null){let positive=false;for(let i=0;i<d.length;i++){if(d[i]<0)throw new "
    "Error('IllegalArgumentException');if(d[i]>0)positive=true;}if(!positive||p<0)"
    "throw new Error('IllegalArgumentException');} "
    "this.w=w;this.c=c;this.j=j;this.m=m;this.d=d===null?null:d.slice();this.p=p;} "
    "equals(s:any):boolean{if(!(s instanceof "
    "$AStroke)||this.w!==s.w||this.c!==s.c||this.j!==s.j||this.m!==s.m)return "
    "false;if(this.d===null||s.d===null)return "
    "this.d===s.d;if(this.d.length!==s.d.length||this.p!==s.p)return false;for(let "
    "i=0;i<this.d.length;i++)if(this.d[i]!==s.d[i])return false;return true;} "
    "getLineWidth():number{return this.w;}getEndCap():number{return "
    "this.c;}getLineJoin():number{return this.j;}getMiterLimit():number{return "
    "this.m;}getDashArray():any{return "
    "this.d===null?null:this.d.slice();}getDashPhase():number{return this.p;}} "
    "class $Affine { "
    "a:number=1;b:number=0;c:number=0;d:number=1;x:number=0;y:number=0; "
    "constructor(...p:any[]){if(p.length===6)this.setTransform(p[0],p[1],p[2],p[3],p[4]"
    ",p[5]);else if(p.length===1){const v=p[0];if(v instanceof "
    "$Affine)this.setTransform(v);else "
    "this.setTransform(v[0],v[1],v[2],v[3],v.length>=6?v[4]:0,v.length>=6?v[5]:0);}} "
    "setTransform(a:any,b:number=0,c:number=0,d:number=0,x:number=0,y:number=0):void{"
    "if(typeof "
    "a==='number'){this.a=a;this.b=b;this.c=c;this.d=d;this.x=x;this.y=y;}else "
    "this.setTransform(a.a,a.b,a.c,a.d,a.x,a.y);} "
    "getScaleX():number{return this.a;}getScaleY():number{return "
    "this.d;}getShearX():number{return this.c;}getShearY():number{return this.b;} "
    "getTranslateX():number{return this.x;}getTranslateY():number{return "
    "this.y;}getDeterminant():number{return this.a*this.d-this.c*this.b;} "
    "getMatrix(v:number[]):void{v[0]=this.a;v[1]=this.b;v[2]=this.c;v[3]=this.d;if(v."
    "length>=6){v[4]=this.x;v[5]=this.y;}} "
    "equals(t:any):boolean{return t instanceof "
    "$Affine&&this.a===t.a&&this.b===t.b&&this.c===t.c&&this.d===t.d&&this.x===t.x&&"
    "this.y===t.y;} "
    "clone():$Affine{return new $Affine(this);}isIdentity():boolean{return "
    "this.equals(new $Affine());} "
    "setToIdentity():void{this.setTransform(1,0,0,1,0,0);}setToTranslation(x:number,y:"
    "number):void{this.setTransform(1,0,0,1,x,y);} "
    "setToScale(x:number,y:number):void{this.setTransform(x,0,0,y,0,0);}setToShear(x:"
    "number,y:number):void{this.setTransform(1,y,x,1,0,0);} "
    "static getTranslateInstance(x:number,y:number):$Affine{return new "
    "$Affine(1,0,0,1,x,y);} "
    "static getScaleInstance(x:number,y:number):$Affine{return new "
    "$Affine(x,0,0,y,0,0);} "
    "static getShearInstance(x:number,y:number):$Affine{return new "
    "$Affine(1,y,x,1,0,0);} "
    "static getQuadrantRotateInstance(q:number,x:number=0,y:number=0):$Affine{const "
    "t=new $Affine();t.setToQuadrantRotation(q,x,y);return t;} "
    "static getRotateInstance(a:number,b?:number,c?:number,d?:number):$Affine{const "
    "t=new $Affine();t.setToRotation(a,b,c,d);return t;} "
    "rotate(a:number,b?:number,c?:number,d?:number):void{this.concatenate($Affine."
    "getRotateInstance(a,b,c,d));} "
    "setToRotation(a:number,b?:any,c?:any,d?:any):void{ "
    "let u=1;let v=0;let x=0;let y=0; "
    "if(b===undefined||(c!==undefined&&d===undefined)){ "
    "v=Math.sin(a);u=v===1||v===-1?0:Math.cos(a);if(u===1||u===-1)v=0; "
    "if(c!==undefined){x=b;y=c;} "
    "}else{ "
    "if(b===0)u=a<0?-1:1;else if(a===0){u=0;v=b<0?-1:1;}else{const "
    "len=Math.sqrt(a*a+b*b);u=a/len;v=b/len;} "
    "if(d!==undefined){x=c;y=d;}} "
    "this.setTransform(u,v,-v,u,x*(1-u)+y*v,y*(1-u)-x*v);} "
    "setToQuadrantRotation(q:number,x:number=0,y:number=0):void{const r=q&3;const "
    "u=r===0?1:r===2?-1:0;const "
    "v=r===1?1:r===3?-1:0;this.setTransform(u,v,-v,u,x-u*x+v*y,y-v*x-u*y);} "
    "product(l:$Affine,r:$Affine):void{this.setTransform(l.a*r.a+l.c*r.b,l.b*r.a+l.d*r."
    "b,l.a*r.c+l.c*r.d,l.b*r.c+l.d*r.d,l.a*r.x+l.c*r.y+l.x,l.b*r.x+l.d*r.y+l.y);} "
    "concatenate(t:$Affine):void{this.product(this,t);}preConcatenate(t:$Affine):void{"
    "this.product(t,this);} "
    "translate(x:number,y:number):void{this.concatenate(new "
    "$Affine(1,0,0,1,x,y));}scale(x:number,y:number):void{this.concatenate(new "
    "$Affine(x,0,0,y,0,0));}shear(x:number,y:number):void{this.concatenate(new "
    "$Affine(1,y,x,1,0,0));} "
    "quadrantRotate(q:number,x:number=0,y:number=0):void{const r=new "
    "$Affine();r.setToQuadrantRotation(q,x,y);this.concatenate(r);} "
    "createInverse():$Affine{const k=this.getDeterminant();if(k===0)throw new "
    "Error('NoninvertibleTransformException');return new "
    "$Affine(this.d/k,-this.b/k,-this.c/k,this.a/k,(this.c*this.y-this.d*this.x)/"
    "k,(this.b*this.x-this.a*this.y)/k);} "
    "invert():void{this.setTransform(this.createInverse());} "
    "applyPoints(s:number[],i:number,t:number[],j:number,n:number,delta:boolean):void{"
    "const v=s===t?s.slice():s;for(let k=0;k<n;k++){const x=v[i+2*k];const "
    "y=v[i+2*k+1];t[j+2*k]=this.a*x+this.c*y+(delta?0:this.x);t[j+2*k+1]=this.b*x+this."
    "d*y+(delta?0:this.y);}} "
    "applyPoint(p:any,dst:any,delta:boolean):any{const out=dst===null?new "
    "$Geometry('Point2D',!(p instanceof $Geometry)||p.single,0,0):dst;const "
    "x=p.getX();const "
    "y=p.getY();out.setLocation(this.a*x+this.c*y+(delta?0:this.x),this.b*x+this.d*y+("
    "delta?0:this.y));return out;} "
    "transform(s:any,i:any,t?:any,j:number=0,n:number=0):any{if(t===undefined)return "
    "this.applyPoint(s,i,false);this.applyPoints(s,i,t,j,n,false);} "
    "deltaTransform(s:any,i:any,t?:any,j:number=0,n:number=0):any{if(t===undefined)"
    "return this.applyPoint(s,i,true);this.applyPoints(s,i,t,j,n,true);} "
    "inverseTransform(s:any,i:any,t?:any,j:number=0,n:number=0):any{return "
    "this.createInverse().transform(s,i,t,j,n);}} "
    "class $AGraphics { "
    "image:any;paint:any=null;color:any=new $AColor(-1);bg:any=new "
    "$AColor(0);font:$AFont=new $AFont('Dialog',0,12);stroke:$AStroke=new "
    "$AStroke();tx:$Affine=new $Affine(); "
    "constructor(image:any){this.image=image;} "
    "clipBox:any=null; "
    "getClip():any{return this.clipBox===null?null:this.clipBox.getBounds();} "
    "getClipBounds(r?:$Box):any{if(r===undefined)return "
    "this.getClip();if(this.clipBox!==null)r.setBounds(this.clipBox);return r;} "
    "getClipRect():any{return this.getClip();} "
    "setClip(a:any,y:number=0,w:number=0,h:number=0):void{if(a===null)this.clipBox="
    "null;else if(typeof a==='number')this.clipBox=new $Box('Rectangle',a,y,w,h);else "
    "this.clipBox=a.getBounds();} "
    "clipRect(x:number,y:number,w:number,h:number):void{const r=new "
    "$Box('Rectangle',x,y,w,h);this.clipBox=this.clipBox===null?r:this.clipBox."
    "intersection(r);} "
    "create(x?:number,y:number=0,w:number=0,h:number=0):$AGraphics{const g=new "
    "$AGraphics(this.image);g.paint=this.paint;g.color=this.color;g.bg=this.bg;g.font="
    "this.font;g.stroke=this.stroke;g.tx=this.tx.clone();g.clipBox=this.getClip();if(x!"
    "==undefined){g.translate(x,y);g.clipRect(0,0,w,h);}return g;} "
    "getColor():any{return "
    "this.color;}setColor(c:any):void{if(c!==null){this.color=c;this.paint=c;}}"
    "getPaint():any{return "
    "this.paint===null?this.color:this.paint;}setPaint(c:any):void{if(c instanceof "
    "$Gradient)this.paint=c;else this.setColor(c);} "
    "getBackground():any{return this.bg;}setBackground(c:any):void{this.bg=c;} "
    "getFont():$AFont{return "
    "this.font;}setFont(f:$AFont):void{if(f!==null)this.font=f;} "
    "getStroke():$AStroke{return "
    "this.stroke;}setStroke(s:$AStroke):void{if(s===null)throw new "
    "Error('IllegalArgumentException');this.stroke=s;} "
    "getTransform():$Affine{return "
    "this.tx.clone();}setTransform(t:$Affine):void{this.tx=t.clone();}transform(t:$"
    "Affine):void{this.tx.concatenate(t);} "
    "translate(x:number,y:number):void{this.tx.translate(x,y);if(this.clipBox!==null)"
    "this.clipBox.translate(-x,-y);}scale(x:number,y:number):void{this.tx.scale(x,y);}"
    "shear(x:number,y:number):void{this.tx.shear(x,y);}} "
    "class $Polygon { "
    "xpoints:number[];ypoints:number[];npoints:number;bounds:any=null; "
    "constructor(x:number[]=[0,0,0,0],y:number[]=[0,0,0,0],n:number=0){if(n<0)throw "
    "new Error('NegativeArraySizeException');if(n>x.length||n>y.length)throw new "
    "Error('IndexOutOfBoundsException');this.xpoints=x.slice(0,n);this.ypoints=y.slice("
    "0,n);this.npoints=n;} "
    "invalidate():void{this.bounds=null;}reset():void{this.npoints=0;this.invalidate();"
    "} "
    "addPoint(x:number,y:number):void{this.xpoints[this.npoints]=x;this.ypoints[this."
    "npoints]=y;this.npoints++;this.invalidate();} "
    "translate(x:number,y:number):void{for(let "
    "i=0;i<this.npoints;i++){this.xpoints[i]=(this.xpoints[i]+x)|0;this.ypoints[i]=("
    "this.ypoints[i]+y)|0;}if(this.bounds!==null)this.bounds.translate(x,y);} "
    "getBounds():$Box{if(this.npoints===0)return new "
    "$Box('Rectangle');if(this.bounds===null){const b=new "
    "$Box('Rectangle',this.xpoints[0],this.ypoints[0],0,0);for(let "
    "i=1;i<this.npoints;i++)b.add(this.xpoints[i],this.ypoints[i]);this.bounds=b;}"
    "return this.bounds.getBounds();} "
    "getBoundingBox():$Box{return this.getBounds();}getBounds2D():$Box{return "
    "this.getBounds();} "
    "inside(x:number,y:number):boolean{if(this.npoints<3||!this.getBounds().inside(x,y)"
    ")return false;let hit=false;let j=this.npoints-1; "
    "for(let i=0;i<this.npoints;i++){const a=this.ypoints[i];const "
    "b=this.ypoints[j];if((a>y)!==(b>y)&&x<this.xpoints[i]+(y-a)*(this.xpoints[j]-this."
    "xpoints[i])/(b-a))hit=!hit;j=i;}return hit;} "
    "contains(x:any,y:number=0):boolean{return typeof "
    "x==='number'?this.inside(x,y):this.inside(x.getX(),x.getY());}} "
    "class $Gradient { "
    "x:number;y:number;u:number;v:number;first:any;last:any;cyclic:boolean; "
    "constructor(...p:any[]){if(p.length>=6){this.x=p[0];this.y=p[1];this.first=p[2];"
    "this.u=p[3];this.v=p[4];this.last=p[5];this.cyclic=p.length===7&&p[6];}else{this."
    "x=$javaF32(p[0].getX());this.y=$javaF32(p[0].getY());this.first=p[1];this.u=$"
    "javaF32(p[2].getX());this.v=$javaF32(p[2].getY());this.last=p[3];this.cyclic=p."
    "length===5&&p[4];}if(this.first===null||this.last===null)throw new "
    "Error('NullPointerException');} "
    "getColor1():any{return this.first;}getColor2():any{return "
    "this.last;}isCyclic():boolean{return this.cyclic;} "
    "getPoint1():$Geometry{return new "
    "$Geometry('Point2D',true,this.x,this.y);}getPoint2():$Geometry{return new "
    "$Geometry('Point2D',true,this.u,this.v);} "
    "getTransparency():number{return "
    "this.first.getAlpha()===255&&this.last.getAlpha()===255?1:3;}} "
#include "awt_print.h"
#include "print_values.h"
#include "awt_layout.h"
    ;
