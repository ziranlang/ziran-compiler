/* Java2D value classes. Public coordinates and accessors share the same
 * storage. Float shapes narrow their inputs at each mutating API boundary. */
static const char *geometry_constructor(Java *j) {
  if (!token_is(&j->l, "new")) {
    return NULL;
  }
  Lexer look = j->l;
  lex_next(&look);
  if (look.token.kind != TOK_NAME) {
    return NULL;
  }
  const char *owner = look.token.text;
  Name *import = lookup(j->declared_types, owner);
  if (import) {
    if (!import->type) {
      return NULL;
    }
    owner = import->type;
  } else if (strcmp(owner, "java")) {
    return NULL;
  }
  lex_next(&look);
  while (token_take(&look, ".") && look.token.kind == TOK_NAME) {
    owner = format(j, "%s.%s", owner, look.token.text);
    lex_next(&look);
  }
  if (!token_is(&look, "(") || strncmp(owner, "java.awt.geom.", 14)) {
    return NULL;
  }
  const char *kind = owner + 14;
  const char *suffix = strchr(kind, '.');
  if (!suffix || (strcmp(suffix, ".Float") && strcmp(suffix, ".Double"))) {
    return NULL;
  }
  const char *shapes[] = {"Point2D",     "Line2D",       "Rectangle2D",
                          "Ellipse2D",   "Arc2D",        "RoundRectangle2D",
                          "QuadCurve2D", "CubicCurve2D", NULL};
  for (int i = 0; shapes[i]; i++) {
    if (strlen(shapes[i]) == (size_t)(suffix - kind) &&
        !strncmp(kind, shapes[i], suffix - kind)) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      j->geometry = 1;
      j->numeric |= 1;
      write_word(j, "new $Geometry");
      argument_list(j, format(j, "'%s',%s", shapes[i],
                              !strcmp(suffix, ".Float") ? "true" : "false"));
      return owner;
    }
  }
  return NULL;
}

static const char geometry_support[] =
    "class $Geometry "
    "{kind:string;single:boolean;x:number=0;y:number=0;width:number=0;height:number=0;"
    "x1:number=0;y1:number=0;x2:number=0;y2:number=0;start:number=0;extent:number=0;"
    "closure:number=0;arcwidth:number=0;archeight:number=0;ctrlx:number=0;ctrly:number="
    "0;ctrlx1:number=0;ctrly1:number=0;ctrlx2:number=0;ctrly2:number=0;"
    "constructor(k:string,f:boolean,...p:any[]){this.kind=k;this.single=f;if(p.length>"
    "0){if(k==='Point2D')this.setLocation(p[0],p[1]);else "
    "if(k==='Line2D'){if(p.length===2)this.setLine(p[0].x,p[0].y,p[1].x,p[1].y);else "
    "this.setLine(p[0],p[1],p[2],p[3]);}else "
    "if(k==='Arc2D'){if(p.length===1)this.setArcType(p[0]);else "
    "if(p.length===4)this.setArc(p[0].x,p[0].y,p[0].width,p[0].height,p[1],p[2],p[3]);"
    "else this.setArc(p[0],p[1],p[2],p[3],p[4],p[5],p[6]);}else "
    "if(k==='QuadCurve2D'||k==='CubicCurve2D')this.curve(p);else{this.setFrame(p[0],p["
    "1],p[2],p[3]);if(k==='RoundRectangle2D'){this.arcwidth=this.cast(p[4]);this."
    "archeight=this.cast(p[5]);}}}}"
    "cast(x:number):number{return this.single?$javaF32(x):x;}getX():number{return "
    "this.x;}getY():number{return this.y;}getWidth():number{return "
    "this.width;}getHeight():number{return this.height;}getMinX():number{return "
    "this.x;}getMinY():number{return this.y;}getMaxX():number{return "
    "this.x+this.width;}getMaxY():number{return "
    "this.y+this.height;}getCenterX():number{return "
    "this.x+this.width/2;}getCenterY():number{return "
    "this.y+this.height/2;}isEmpty():boolean{return this.width<=0||this.height<=0;}"
    "setLocation(x:number,y:number):void{this.x=this.cast(x);this.y=this.cast(y);}"
    "setFrame(x:number,y:number,w:number,h:number):void{this.setLocation(x,y);this."
    "width=this.cast(w);this.height=this.cast(h);}setRect(...p:any[]):void{if(p.length="
    "==1)this.setFrame(p[0].x,p[0].y,p[0].width,p[0].height);else "
    "this.setFrame(p[0],p[1],p[2],p[3]);}"
    "getArcWidth():number{return this.arcwidth;}getArcHeight():number{return "
    "this.archeight;}setRoundRect(...p:any[]):void{if(p.length===1){this.setRect(p[0]);"
    "this.arcwidth=this.cast(p[0].arcwidth);this.archeight=this.cast(p[0].archeight);}"
    "else{this.setFrame(p[0],p[1],p[2],p[3]);this.arcwidth=this.cast(p[4]);this."
    "archeight=this.cast(p[5]);}}"
    "getArcType():number{return "
    "this.closure;}setArcType(v:number):void{if(v<0||v>2)throw new "
    "Error('IllegalArgumentException');this.closure=v;}getAngleStart():number{return "
    "this.start;}getAngleExtent():number{return "
    "this.extent;}setAngleStart(x:number):void{this.start=this.cast(x);}setAngleExtent("
    "x:number):void{this.extent=this.cast(x);}setArc(x:number,y:number,w:number,h:"
    "number,a:number,e:number,c:number):void{this.setArcType(c);this.setFrame(x,y,w,h);"
    "this.setAngleStart(a);this.setAngleExtent(e);}"
    "getX1():number{return this.x1;}getY1():number{return "
    "this.y1;}getX2():number{return this.x2;}getY2():number{return "
    "this.y2;}point(x:number,y:number):$Geometry{return new "
    "$Geometry('Point2D',this.single,x,y);}getP1():$Geometry{return "
    "this.point(this.x1,this.y1);}getP2():$Geometry{return "
    "this.point(this.x2,this.y2);}setLine(x:number,y:number,u:number,v:number):void{"
    "this.x1=this.cast(x);this.y1=this.cast(y);this.x2=this.cast(u);this.y2=this.cast("
    "v);}"
    "getCtrlX():number{return this.ctrlx;}getCtrlY():number{return "
    "this.ctrly;}getCtrlPt():$Geometry{return "
    "this.point(this.ctrlx,this.ctrly);}getCtrlX1():number{return "
    "this.ctrlx1;}getCtrlY1():number{return this.ctrly1;}getCtrlX2():number{return "
    "this.ctrlx2;}getCtrlY2():number{return this.ctrly2;}getCtrlP1():$Geometry{return "
    "this.point(this.ctrlx1,this.ctrly1);}getCtrlP2():$Geometry{return "
    "this.point(this.ctrlx2,this.ctrly2);}"
    "setCurve(...p:number[]):void{this.curve(p);}curve(p:number[]):void{this.setLine(p["
    "0],p[1],p[p.length-2],p[p.length-1]);if(this.kind==='QuadCurve2D'){this.ctrlx="
    "this.cast(p[2]);this.ctrly=this.cast(p[3]);}else{this.ctrlx1=this.cast(p[2]);this."
    "ctrly1=this.cast(p[3]);this.ctrlx2=this.cast(p[4]);this.ctrly2=this.cast(p[5]);}}"
    "outcode(x:number,y:number):number{const "
    "h=this.width<=0?5:x<this.x?1:x>this.getMaxX()?4:0;const "
    "v=this.height<=0?10:y<this.y?2:y>this.getMaxY()?8:0;return h|v;}"
    "getBounds2D():$Geometry{if(this.kind==='Line2D'||this.kind==='CubicCurve2D'||this."
    "kind==='QuadCurve2D'){let l=this.x1;let t=this.y1;let r=l;let b=t;const "
    "xs=[this.x2];const "
    "ys=[this.y2];if(this.kind==='QuadCurve2D'){xs.push(this.ctrlx);ys.push(this.ctrly)"
    ";}if(this.kind==='CubicCurve2D'){xs.push(this.ctrlx1);xs.push(this.ctrlx2);ys."
    "push(this.ctrly1);ys.push(this.ctrly2);}for(let "
    "i=0;i<xs.length;i++){if(xs[i]<l)l=xs[i];if(xs[i]>r)r=xs[i];if(ys[i]<t)t=ys[i];if("
    "ys[i]>b)b=ys[i];}return new "
    "$Geometry('Rectangle2D',this.single,l,t,r-l,b-t);}return new "
    "$Geometry('Rectangle2D',this.single,this.x,this.y,this.width,this.height);}"
    "combine(b:$Geometry,union:boolean):$Geometry{const "
    "x=(this.x<b.x)===union?this.x:b.x;const y=(this.y<b.y)===union?this.y:b.y;const "
    "r=(this.getMaxX()>b.getMaxX())===union?this.getMaxX():b.getMaxX();const "
    "d=(this.getMaxY()>b.getMaxY())===union?this.getMaxY():b.getMaxY();return new "
    "$Geometry('Rectangle2D',this.single&&b.single,x,y,r-x,d-y);}createUnion(b:$"
    "Geometry):$Geometry{return "
    "this.combine(b,true);}createIntersection(b:$Geometry):$Geometry{return "
    "this.combine(b,false);}} ";
