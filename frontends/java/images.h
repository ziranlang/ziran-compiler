/* Direct RGB models store channel widths and offsets in a packed sample
 * model. Buffered images own a raster or retain a translated child view. */
static const char *image_filter_type(const char *owner) {
  if (!strcmp(owner, "java.awt.RenderingHints")) {
    return "$Hints";
  }
  if (!strcmp(owner, "java.awt.RenderingHints.Key")) {
    return "$HintToken";
  }
  if (strncmp(owner, "java.awt.image.", 15)) {
    return NULL;
  }
  const char *s = owner + 15;
  if (!strcmp(s, "Kernel")) {
    return "$Kernel";
  }
  if (!strcmp(s, "ByteLookupTable") || !strcmp(s, "ShortLookupTable") ||
      !strcmp(s, "LookupTable")) {
    return "$Lookup";
  }
  if (!strcmp(s, "LookupOp") || !strcmp(s, "ConvolveOp") || !strcmp(s, "RescaleOp") ||
      !strcmp(s, "AffineTransformOp") || !strcmp(s, "RasterOp") ||
      !strcmp(s, "BufferedImageOp")) {
    return "$Filter";
  }
  return NULL;
}

static const char *image_type(const char *owner) {
  const char *filter = image_filter_type(owner);
  if (filter) {
    return filter;
  }
  if (!strcmp(owner, "java.awt.image.IndexColorModel")) {
    return "$IndexedColor";
  }
  if (!strcmp(owner, "java.awt.image.DirectColorModel") ||
      !strcmp(owner, "java.awt.image.ColorModel") ||
      !strcmp(owner, "java.awt.image.PackedColorModel")) {
    return "$DirectColor";
  }
  if (!strcmp(owner, "java.awt.image.BufferedImage") ||
      !strcmp(owner, "java.awt.image.RenderedImage") ||
      !strcmp(owner, "java.awt.image.WritableRenderedImage") ||
      !strcmp(owner, "java.awt.Image")) {
    return "$BufferedImage";
  }
  return NULL;
}

static void enable_images(Java *j) {
  j->images = 1;
  j->awt = 1;
  j->geometry = 1;
  j->numeric |= 1;
  enable_rasters(j);
}

static const char image_support[] =
    /* Index the palette by the effective pixel mask, keeping components unsigned
     * until bulk copies write them into Java signed byte arrays. */
    "class $IndexedColor{ "
    "bits:number;mask:number;transfer:number;colors:number[]=[];transparent:number=-1;"
    "mode:number=1; "
    "constructor(bits:number,size:number,...a:any[]){if(bits<1||bits>16||size<1)throw "
    "new "
    "Error('IllegalArgumentException');this.bits=bits;this.mask=(1<<(bits===3?4:bits>4&"
    "&bits<8?8:bits))-1;const planar=typeof "
    "a[1]!=='number',packed=!planar&&a.length===5;this.transfer=packed?a[4]:bits<=8?0:"
    "1;if(this.transfer!==0&&this.transfer!==1)throw new "
    "Error('IllegalArgumentException');const clear=a.length>=4&&typeof "
    "a[3]==='number'?a[3]:-1; "
    "for(let i=0;i<size;i++){let v=0;if(planar){const alpha=a.length===4&&typeof "
    "a[3]!=='number'?a[3][i]:255;v=(alpha<<24)|((a[0][i]&255)<<16)|((a[1][i]&255)<<8)|("
    "a[2][i]&255);}else if(packed){v=a[0][a[1]+i]|(a[2]?0:-16777216);}else{if(typeof "
    "a[2]!=='boolean')throw new Error('UnsupportedOperationException');const "
    "k=a[1]+i*(a[2]?4:3),m=a[0];v=((a[2]?m[k+3]:255)<<24)|((m[k]&255)<<16)|((m[k+1]&"
    "255)<<8)|(m[k+2]&255);} "
    "if(i===clear)v&=16777215;this.colors.push(v);const "
    "alpha=v>>>24;if(alpha!==255){if(alpha!==0)this.mode=3;else{if(this.mode===1)this."
    "mode=2;if(this.transparent<0||i===clear)this.transparent=i;}}}} "
    "getPixelSize():number{return this.bits;}getMapSize():number{return "
    "this.colors.length;}getTransferType():number{return "
    "this.transfer;}getTransparency():number{return "
    "this.mode;}getTransparentPixel():number{return "
    "this.transparent;}hasAlpha():boolean{return "
    "this.mode!==1;}isAlphaPremultiplied():boolean{return "
    "false;}getNumColorComponents():number{return 3;}getNumComponents():number{return "
    "this.hasAlpha()?4:3;} "
    "isValid(i?:number):boolean{return i===undefined||(i>=0&&i<this.colors.length);} "
    "getComponentSize(i?:number):any{if(i===undefined)return "
    "this.hasAlpha()?[8,8,8,8]:[8,8,8];if(i<0||i>=this.getNumComponents())throw new "
    "Error('ArrayIndexOutOfBoundsException');return 8;} "
    "getRGB(p:any):number{const i=(typeof p==='number'?p:p[0])&this.mask;return "
    "i<this.colors.length?this.colors[i]:0;} "
    "getAlpha(i:any):number{return this.getRGB(i)>>>24;}getRed(i:any):number{return "
    "(this.getRGB(i)>>>16)&255;}getGreen(i:any):number{return "
    "(this.getRGB(i)>>>8)&255;}getBlue(i:any):number{return this.getRGB(i)&255;} "
    "copyChannel(a:number[],shift:number):void{if(a.length<this.colors.length)throw "
    "new Error('ArrayIndexOutOfBoundsException');for(let "
    "i=0;i<this.colors.length;i++)a[i]=shift<0?this.colors[i]:((this.colors[i]>>>shift)"
    "<<24)>>24;} "
    "getAlphas(a:number[]):void{this.copyChannel(a,24);}getReds(a:number[]):void{this."
    "copyChannel(a,16);}getGreens(a:number[]):void{this.copyChannel(a,8);}getBlues(a:"
    "number[]):void{this.copyChannel(a,0);}getRGBs(a:number[]):void{this.copyChannel(a,"
    "-1);} "
    "getComponents(i:any,dst:any,o:number):number[]{let "
    "a=dst===null?[]:dst;a[o]=this.getRed(i);a[o+1]=this.getGreen(i);a[o+2]=this."
    "getBlue(i);if(this.hasAlpha())a[o+3]=this.getAlpha(i);return a;} "
    "nearest(v:number):number{if((v>>>24)===0&&this.transparent>=0)return "
    "this.transparent;let best=0,min=260101;for(let i=0;i<this.colors.length;i++){let "
    "d=0;for(let j=0;j<this.getNumComponents();j++){const "
    "delta=((v>>>(8*j))&255)-((this.colors[i]>>>(8*j))&255);d+=delta*delta;}if(d<min){"
    "best=i;min=d;if(d===0)break;}}return best;} "
    "getDataElement(a:number[],o:number):number{return "
    "this.nearest(((this.hasAlpha()?a[o+3]:255)<<24)|(a[o]<<16)|(a[o+1]<<8)|a[o+2]);} "
    "getDataElements(v:any,...a:any[]):number[]{const "
    "dst=a[a.length-1],out=dst===null?[]:dst,i=typeof "
    "v==='number'?this.nearest(v):this.getDataElement(v,a[0]);out[0]=this.transfer===0?"
    "(i<<24)>>24:(i<<16)>>16;return out;} "
    "createCompatibleSampleModel(w:number,h:number):$Samples{return "
    "this.bits===1||this.bits===2||this.bits===4?new "
    "$Samples('MultiPixelPackedSampleModel',this.transfer,w,h,this.bits):new "
    "$Samples('PixelInterleavedSampleModel',this.transfer,w,h,1,w,[0]);} "
    "createCompatibleWritableRaster(w:number,h:number):$Raster{return new "
    "$Raster(this.createCompatibleSampleModel(w,h),null,0,0);} "
    "isCompatibleSampleModel(m:$Samples):boolean{return "
    "m.t===this.transfer&&m.getNumBands()===1&&m.k!=='SinglePixelPackedSampleModel';} "
    "isCompatibleRaster(r:$Raster):boolean{return "
    "r.m.t===this.transfer&&r.m.getNumBands()===1&&(1<<r.m.bits[0])>=this.colors."
    "length;} "
    "convertToIntDiscrete(r:$Raster,force:boolean):$BufferedImage{if(!this."
    "isCompatibleRaster(r))throw new Error('IllegalArgumentException');let im=new "
    "$BufferedImage(r.w,r.h,force||this.hasAlpha()?2:1);for(let y=0;y<r.h;y++)for(let "
    "x=0;x<r.w;x++)im.setRGB(x,y,this.getRGB(r.getSample(x+r.x,y+r.y,0)));return im;} "
    "equals(b:any):boolean{if(!(b instanceof "
    "$IndexedColor)||this.bits!==b.bits||this.transfer!==b.transfer||this.transparent!="
    "=b.transparent||this.colors.length!==b.colors.length)return false;for(let "
    "i=0;i<this.colors.length;i++)if(this.colors[i]!==b.colors[i])return false;return "
    "true;}} "
    "class $DirectColor{ "
    "bits:number;layout:$Samples;alpha:boolean; "
    "constructor(bits:number,r:number,g:number,b:number,a:number=0){this.bits=bits;"
    "this.alpha=a!==0;const m=a===0?[r,g,b]:[r,g,b,a];let used=0;for(let "
    "i=0;i<m.length;i++){if((used&m[i])!==0||m[i]===0)throw new "
    "Error('IllegalArgumentException');used|=m[i];}if(bits<1||bits>32||(bits<32&&(used>"
    ">>bits)!==0))throw new Error('IllegalArgumentException');this.layout=new "
    "$Samples('SinglePixelPackedSampleModel',bits<=8?0:bits<=16?1:3,1,1,m);} "
    "getPixelSize():number{return this.bits;}getNumComponents():number{return "
    "this.alpha?4:3;}getNumColorComponents():number{return "
    "3;}hasAlpha():boolean{return this.alpha;}isAlphaPremultiplied():boolean{return "
    "false;} "
    "getComponentSize(i?:number):any{return "
    "this.layout.getSampleSize(i);}getTransparency():number{return "
    "this.alpha?(this.layout.bits[3]===1?2:3):1;} "
    "getTransferType():number{return this.layout.t;}getMask(i:number):number{return "
    "this.layout.masks[i];}getMasks():number[]{return this.layout.masks.slice();} "
    "getRedMask():number{return this.getMask(0);}getGreenMask():number{return "
    "this.getMask(1);}getBlueMask():number{return "
    "this.getMask(2);}getAlphaMask():number{return this.alpha?this.getMask(3):0;} "
    "raw(p:any,i:number):number{const v=typeof p==='number'?p:p[0];return "
    "(v&this.getMask(i))>>>this.layout.channelShift[i];} "
    "scale(i:number):number{return this.getMask(i)>>>this.layout.channelShift[i];} "
    "channel(p:any,i:number):number{return ((this.raw(p,i)*255/this.scale(i))+0.5)|0;} "
    "getRed(p:any):number{return this.channel(p,0);}getGreen(p:any):number{return "
    "this.channel(p,1);}getBlue(p:any):number{return "
    "this.channel(p,2);}getAlpha(p:any):number{return "
    "this.alpha?this.channel(p,3):255;} "
    "getRGB(p:any):number{return "
    "(this.getAlpha(p)<<24)|(this.getRed(p)<<16)|(this.getGreen(p)<<8)|this.getBlue(p);"
    "} "
    "getComponents(p:any,a:any,o:number):number[]{let r:number[]=a===null?[]:a;for(let "
    "i=0;i<this.getNumComponents();i++)r[o+i]=this.raw(p,i);return r;} "
    "getDataElement(a:number[],o:number):number{let p=0;for(let "
    "i=0;i<this.getNumComponents();i++)p|=(a[i+o]<<this.layout.channelShift[i])&this."
    "getMask(i);return p;} "
    "getDataElements(v:any,...a:any[]):number[]{let "
    "r:number[]=a[a.length-1]===null?[]:a[a.length-1];let p=0;if(typeof "
    "v==='number'){for(let i=0;i<this.getNumComponents();i++){let "
    "c=(v>>>(i===3?24:16-8*i))&255;let "
    "n=(c*this.scale(i)/255+0.5)|0;p|=n<<this.layout.channelShift[i];}}else "
    "p=this.getDataElement(v,a[0]);r[0]=this.layout.t===0?(p<<24)>>24:this.layout.t==="
    "1?(p<<16)>>16:p;return r;} "
    "createCompatibleSampleModel(w:number,h:number):$Samples{return "
    "this.layout.createCompatibleSampleModel(w,h);} "
    "createCompatibleWritableRaster(w:number,h:number):$Raster{return new "
    "$Raster(this.createCompatibleSampleModel(w,h),null,0,0);} "
    "isCompatibleSampleModel(m:$Samples):boolean{if(m.t!==this.layout.t||m.masks."
    "length!==this.getNumComponents())return false;for(let "
    "i=0;i<m.masks.length;i++)if(m.masks[i]!==this.getMask(i))return false;return "
    "true;} "
    "isCompatibleRaster(r:$Raster):boolean{return this.isCompatibleSampleModel(r.m);} "
    "getAlphaRaster(r:$Raster):any{return "
    "this.alpha?r.createWritableChild(r.x,r.y,r.w,r.h,r.x,r.y,[3]):null;} "
    "equals(b:any):boolean{return b instanceof "
    "$DirectColor&&this.bits===b.bits&&this.isCompatibleSampleModel(b.layout);} "
    "toString():string{return 'DirectColorModel: "
    "rmask='+this.getRedMask().toString(16)+' "
    "gmask='+this.getGreenMask().toString(16)+' "
    "bmask='+this.getBlueMask().toString(16)+' "
    "amask='+(this.getAlphaMask()>>>0).toString(16);}} "
    "const $defaultColor=new $DirectColor(32,16711680,65280,255,-16777216); "
    "class $BufferedImage{ "
    "createGraphics():$AGraphics{return new "
    "$AGraphics(this);}getGraphics():$AGraphics{return this.createGraphics();} "
    "r:$Raster;c:$DirectColor;type:number;priority:number=0.5; "
    "constructor(w:any,h:any,t:any,...args:any[]){if(w instanceof "
    "$DirectColor){if(!w.isCompatibleRaster(h)||h.x!==0||h.y!==0||t)throw new "
    "Error('IllegalArgumentException');this.r=h;this.c=w;this.type=w.equals($"
    "defaultColor)?2:0;} "
    "else{this.type=t;if(t===2)this.c=$defaultColor;else if(t===1)this.c=new "
    "$DirectColor(24,16711680,65280,255);else if(t===4)this.c=new "
    "$DirectColor(24,255,65280,16711680);else if(t===8)this.c=new "
    "$DirectColor(16,63488,2016,31);else if(t===9)this.c=new "
    "$DirectColor(15,31744,992,31);else throw new Error('Unsupported image "
    "type');this.r=this.c.createCompatibleWritableRaster(w,h);}} "
    "getWidth(o?:any):number{return this.r.w;}getHeight(o?:any):number{return "
    "this.r.h;}getMinX():number{return 0;}getMinY():number{return "
    "0;}getMinTileX():number{return 0;}getMinTileY():number{return "
    "0;}getNumXTiles():number{return 1;}getNumYTiles():number{return "
    "1;}getTileWidth():number{return this.r.w;}getTileHeight():number{return "
    "this.r.h;}getTileGridXOffset():number{return "
    "0;}getTileGridYOffset():number{return 0;} "
    "getAccelerationPriority():number{return "
    "this.priority;}setAccelerationPriority(v:number){if(v<0||v>1)throw new "
    "Error('IllegalArgumentException');this.priority=v;} "
    "getRaster():$Raster{return this.r;}getAlphaRaster():any{return "
    "this.c.getAlphaRaster(this.r);}getSampleModel():$Samples{return "
    "this.r.m;}getColorModel():$DirectColor{return this.c;} "
    "getType():number{return this.type;}getTransparency():number{return "
    "this.c.getTransparency();}isAlphaPremultiplied():boolean{return false;} "
    "getTile(x:number,y:number):$Raster{if(x!==0||y!==0)throw new "
    "Error('ArrayIndexOutOfBoundsException');return this.r;} "
    "getWritableTile(x:number,y:number):$Raster{return "
    "this.getTile(x,y);}isTileWritable(x:number,y:number):boolean{this.getTile(x,y);"
    "return true;}hasTileWriters():boolean{return true;} "
    "getSubimage(x:number,y:number,w:number,h:number):$BufferedImage{const b=new "
    "$BufferedImage(this.c,this.r.createWritableChild(x,y,w,h,0,0,null),false,null);b."
    "type=this.type;return b;} "
    "getRGB(x:number,y:number,...a:any[]):any{if(a.length===0)return "
    "this.c.getRGB(this.r.getDataElements(x,y,null));const "
    "w=a[0],h=a[1],o=a[3],stride=a[4];let v=a[2];if(v===null){v=[];for(let "
    "n=0;n<o+h*stride;n++)v.push(0);}for(let j=0;j<h;j++)for(let "
    "i=0;i<w;i++)v[o+j*stride+i]=this.c.getRGB(this.r.getDataElements(x+i,y+j,null));"
    "return v;} "
    "setRGB(x:number,y:number,...a:any[]){if(a.length===1)this.r.setDataElements(x,y,"
    "this.c.getDataElements(a[0],null));else for(let j=0;j<a[1];j++)for(let "
    "i=0;i<a[0];i++)this.r.setDataElements(x+i,y+j,this.c.getDataElements(a[2][a[3]+j*"
    "a[4]+i],null));} "
    "copyData(d:any):$Raster{let "
    "r=d===null?this.r.createCompatibleWritableRaster(this.r.w,this.r.h):d;r.setRect("
    "this.r);return r;} "
    "getData():$Raster{return "
    "this.copyData(null);}setData(r:$Raster){this.r.setRect(r);}} "
#include "image_filters.h"
    ;
