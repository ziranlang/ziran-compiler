/* ImageIO region, band and compression settings, independent of image codecs. */
static const char *image_param_type(const char *owner) {
  if (strncmp(owner, "javax.imageio.", 14)) {
    return NULL;
  }
  if (!strcmp(owner + 14, "IIOParam")) {
    return "$ImageParam";
  }
  if (!strcmp(owner + 14, "ImageReadParam")) {
    return "$ReadParam";
  }
  if (!strcmp(owner + 14, "ImageWriteParam")) {
    return "$WriteParam";
  }
  if (!strcmp(owner + 14, "plugins.jpeg.JPEGImageWriteParam")) {
    return "$JPEGWrite";
  }
  if (!strcmp(owner + 14, "plugins.bmp.BMPImageWriteParam")) {
    return "$BMPParam";
  }
  if (!strcmp(owner + 14, "IIOImage")) {
    return "$IIOImage";
  }
  if (!strcmp(owner + 14, "plugins.jpeg.JPEGImageReadParam")) {
    return "$JPEGRead";
  }
  if (!strcmp(owner + 14, "plugins.jpeg.JPEGQTable")) {
    return "$QuantTable";
  }
  if (!strcmp(owner + 14, "plugins.jpeg.JPEGHuffmanTable")) {
    return "$HuffTable";
  }
  return NULL;
}

static const char image_param_support[] =
    "function $bands(b:any):any{if(b===null)return null;for(let "
    "i=0;i<b.length;i++)if(b[i]<0||b.indexOf(b[i])!==i)throw new "
    "Error('IllegalArgumentException');return b.slice();} "
    "class $ImageParam { "
    "qt:any=null;dc:any=null;ac:any=null;areTablesSet(){return "
    "this.qt!==null;}getQTables():any{return "
    "this.qt===null?null:this.qt.slice();}getDCHuffmanTables():any{return "
    "this.dc===null?null:this.dc.slice();}getACHuffmanTables():any{return "
    "this.ac===null?null:this.ac.slice();} "
    "setEncodeTables(q:any,d:any,a:any){if(q===null||d===null||a===null||q.length>4||d."
    "length>4||a.length!==d.length)throw new "
    "Error('IllegalArgumentException');this.qt=q.slice();this.dc=d.slice();this.ac=a."
    "slice();}setDecodeTables(q:any,d:any,a:any){this.setEncodeTables(q,d,a);}"
    "unsetEncodeTables(){this.qt=null;this.dc=null;this.ac=null;}unsetDecodeTables(){"
    "this.unsetEncodeTables();} "
    "region:any=null;offset=new "
    "$Box('Point',0,0);source:any=null;dest:any=null;destType:any=null;controller:any="
    "null;sx=1;sy=1;ox=0;oy=0; "
    "getSourceRegion():any{return "
    "this.region===null?null:this.region.getBounds();}setSourceRegion(r:any){if(r!=="
    "null&&(r.x<0||r.y<0||r.width<=this.ox||r.height<=this.oy))throw new "
    "Error('IllegalArgumentException');this.region=r===null?null:r.getBounds();} "
    "setSourceSubsampling(x:number,y:number,a:number,b:number){if(x<=a||y<=b||a<0||b<0)"
    "throw new "
    "Error('IllegalArgumentException');if(this.region!==null&&(a>=this.region.width||b>"
    "=this.region.height))throw new "
    "Error('IllegalStateException');this.sx=x;this.sy=y;this.ox=a;this.oy=b;} "
    "getSourceXSubsampling(){return this.sx;}getSourceYSubsampling(){return "
    "this.sy;}getSubsamplingXOffset(){return this.ox;}getSubsamplingYOffset(){return "
    "this.oy;} "
    "setSourceBands(b:any){this.source=$bands(b);}getSourceBands():any{return "
    "$bands(this.source);}setDestinationOffset(p:any){if(p===null)throw new "
    "Error('IllegalArgumentException');this.offset=p.getLocation();}"
    "getDestinationOffset(){return this.offset.getLocation();} "
    "setDestinationType(t:any){this.destType=t;this.dest=null;}getDestinationType():"
    "any{return "
    "this.destType;}setController(v:any){this.controller=v;}getController():any{return "
    "this.controller;}getDefaultController():any{return null;}hasController(){return "
    "this.controller!==null;}activateController():boolean{if(!this.hasController())"
    "throw new Error('IllegalStateException');return this.controller.activate(this);}} "
    "class $ReadParam extends $ImageParam { "
    "first=0;count=2147483647;bands:any=null; "
    "getDestination():any{return "
    "this.dest;}setDestination(a:any){this.dest=a;}setDestinationBands(a:any){this."
    "bands=$bands(a);}getDestinationBands():any{return "
    "$bands(this.bands);}canSetSourceRenderSize(){return "
    "false;}getSourceRenderSize():any{return null;}setSourceRenderSize(s:any){throw "
    "new Error('UnsupportedOperationException');} "
    "setSourceProgressivePasses(i:number,n:number){if(i<0||n<=0||n!==2147483647&&i+n-1>"
    "2147483647)throw new "
    "Error('IllegalArgumentException');this.first=i;this.count=n;}"
    "getSourceMinProgressivePass(){return "
    "this.first;}getSourceNumProgressivePasses(){return "
    "this.count;}getSourceMaxProgressivePass(){return "
    "this.count===2147483647?this.count:this.first+this.count-1;}} "
    "class $WriteParam extends $ImageParam { "
    "locale:any;codec:string;progress=0;mode=3;quality=1;compression:any=null;"
    "constructor(l:any=null,k:string=''){super();this.locale=l;this.codec=k;if(k==='"
    "JPEG'){this.compression=k;this.quality=0.75;}} "
    "getLocale():any{return this.locale;}canWriteTiles(){return "
    "false;}canOffsetTiles(){return false;}canWriteCompressed(){return "
    "this.codec!=='';}canWriteProgressive(){return this.codec==='JPEG';} "
    "getProgressiveMode(){if(!this.canWriteProgressive())throw new "
    "Error('UnsupportedOperationException');return "
    "this.progress;}setProgressiveMode(m:number){this.getProgressiveMode();if(m<0||m>3|"
    "|m===2)throw new Error('IllegalArgumentException');this.progress=m;} "
    "getCompressionMode(){if(!this.canWriteCompressed())throw new "
    "Error('UnsupportedOperationException');return "
    "this.mode;}setCompressionMode(m:number){this.getCompressionMode();if(m<0||m>3)"
    "throw new "
    "Error('IllegalArgumentException');this.mode=m;if(m===2)this.unsetCompression();} "
    "getCompressionTypes():string[]{this.getCompressionMode();return "
    "this.codec==='JPEG'?['JPEG']:['BI_RGB','BI_RLE8','BI_RLE4','BI_BITFIELDS','BI_"
    "JPEG','BI_PNG'];} "
    "explicit(){if(this.getCompressionMode()!==2)throw new "
    "Error('IllegalStateException');}unsetCompression(){this.explicit();this."
    "compression=null;this.quality=1;} "
    "setCompressionType(t:any){this.explicit();if(t!==null&&this.getCompressionTypes()."
    "indexOf(t)<0)throw new "
    "Error('IllegalArgumentException');this.compression=t;}getCompressionType():any{"
    "this.explicit();return this.compression;} "
    "checkType(){if(this.getCompressionType()===null)throw new "
    "Error('IllegalStateException');}getLocalizedCompressionTypeName(){this.checkType()"
    ";return this.compression;}getBitRate(q:number){this.checkType();if(q<0||q>1)throw "
    "new Error('IllegalArgumentException');return -1;} "
    "setCompressionQuality(q:number){this.getBitRate(q);this.quality=q;}"
    "getCompressionQuality(){this.checkType();return "
    "this.quality;}getCompressionQualityDescriptions():any{this.checkType();return "
    "this.codec==='JPEG'?['Low quality','Medium quality','Visually "
    "lossless']:null;}getCompressionQualityValues():any{this.checkType();return "
    "this.codec==='JPEG'?[0,0.3,0.75,1]:null;}isCompressionLossless(){this.checkType();"
    "return this.codec!=='JPEG';}} "
    "class $BMPParam extends $WriteParam "
    "{top=false;constructor(l:any=null){super(l,'BMP');}setTopDown(b:boolean){this.top="
    "b;}isTopDown(){return this.top;}} "
    "class $JPEGWrite extends $WriteParam "
    "{opt=false;constructor(l:any){super(l,'JPEG');}unsetCompression(){this.explicit();"
    "this.quality=0.75;}setOptimizeHuffmanTables(b:boolean){this.opt=b;}"
    "getOptimizeHuffmanTables(){return this.opt;}} "
    "class $IIOImage "
    "{image:any=null;raster:any=null;thumbs:any;meta:any;constructor(a:any,t:any,m:any)"
    "{if(a instanceof $Raster)this.setRaster(a);else "
    "this.setRenderedImage(a);this.thumbs=t;this.meta=m;} "
    "setRaster(r:any){if(r===null)throw new "
    "Error('IllegalArgumentException');this.raster=r;this.image=null;}getRaster():any{"
    "return this.raster;}hasRaster(){return "
    "this.raster!==null;}setRenderedImage(i:any){if(i===null)throw new "
    "Error('IllegalArgumentException');this.image=i;this.raster=null;}getRenderedImage("
    "):any{return this.image;} "
    "setMetadata(m:any){this.meta=m;}getMetadata():any{return "
    "this.meta;}setThumbnails(t:any){this.thumbs=t;}getThumbnails():any{return "
    "this.thumbs;}getNumThumbnails(){return "
    "this.thumbs===null?0:this.thumbs.size();}getThumbnail(i:number):any{if(this."
    "thumbs===null)throw new Error('IndexOutOfBoundsException');return "
    "this.thumbs.get(i);}} "
    "class $QuantTable "
    "{v:number[];constructor(v:number[]){if(v===null||v.length!==64)throw new "
    "Error('IllegalArgumentException');this.v=v.slice();}getTable(){return "
    "this.v.slice();}getScaledInstance(f:number,baseline:boolean):$QuantTable{const "
    "v=this.getTable();for(let "
    "i=0;i<64;i++)v[i]=Math.max(1,Math.min(baseline?255:32767,Math.round($javaF32(v[i]*"
    "f))));return new $QuantTable(v);}} "
    "class $HuffTable "
    "{l:number[];v:number[];constructor(l:number[],v:number[]){if(l===null||v===null||"
    "l.length>16||v.length>256)throw new Error('IllegalArgumentException');let "
    "left=1,count=0;for(let "
    "i=0;i<l.length;i++){left=left*2-l[i];count+=l[i];if(l[i]<0||left<0)throw new "
    "Error('IllegalArgumentException');}if(count!==v.length)throw new "
    "Error('IllegalArgumentException');for(let i=0;i<v.length;i++)if(v[i]<0)throw new "
    "Error('IllegalArgumentException');this.l=l.slice();this.v=v.slice();}getLengths(){"
    "return this.l.slice();}getValues(){return this.v.slice();}} "
    "class $JPEGRead extends $ReadParam {} ";
