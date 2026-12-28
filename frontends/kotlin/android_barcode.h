/* Resolve ZXing imports locally. Decoding uses the Android ZXing provider. */
static Text barcode_type(Parser *p, Text n, Text imported) {
  static const char *const names[] = {"com.google.zxing.LuminanceSource",
                                      "com.google.zxing.PlanarYUVLuminanceSource",
                                      "com.google.zxing.BinaryBitmap",
                                      "com.google.zxing.common.HybridBinarizer",
                                      "com.google.zxing.qrcode.QRCodeReader",
                                      "com.google.zxing.oned.MultiFormatOneDReader",
                                      "com.google.zxing.BarcodeFormat",
                                      "com.google.zxing.DecodeHintType",
                                      NULL};
  if (imported && strncmp(imported, "com.google.zxing.", 17)) {
    return NULL;
  }
  for (int i = 0; names[i]; i++) {
    Text simple = strrchr(names[i], '.') + 1;
    if (imported
            ? !strcmp(names[i], imported)
            : (!strcmp(simple, n) &&
               has(p->wildcards, fmt(p, "%.*s", (int)(simple - names[i]), names[i])))) {
      p->barcode_used = 1;
      return fmt(p, "$KZ%s", simple);
    }
  }
  return NULL;
}

static const char android_barcode_support[] =
    "import {service as $kBarcodeHost} from 'ziran';\n"
    "const $kBarcode=$kBarcodeHost('barcode');\n"
    "const $KZDecodeHintType={POSSIBLE_FORMATS:'POSSIBLE_FORMATS'};\n"
    "const "
    "$KZBarcodeFormat={EAN_13:'EAN_13',EAN_8:'EAN_8',UPC_A:'UPC_A',UPC_E:'UPC_E',CODE_"
    "128:'CODE_128',CODE_39:'CODE_39'};\n"
    "class $KZLuminanceSource{\n"
    "width:number;height:number;\n"
    "constructor(w:number,h:number){this.width=w;this.height=h;}}\n"
    "class $KZPlanarYUVLuminanceSource extends $KZLuminanceSource{\n"
    "frame:number[];stride:number;left:number;top:number;reverse:boolean;\n"
    "constructor(frame:number[],stride:number,rows:number,left:number,top:number,w:"
    "number,h:number,reverse:boolean){\n"
    "super(w,h);if(left<0||top<0||w<1||h<1||left+w>stride||top+h>rows||frame.length<"
    "stride*rows&&(frame as any).$decoded===undefined)\n"
    "throw {$exception:'IllegalArgumentException'};\n"
    "this.frame=frame;this.stride=stride;this.left=left;this.top=top;this.reverse="
    "reverse;}\n"
    "getMatrix():number[]{const w=this.width,h=this.height;\n"
    "if(!this.reverse&&w===this.stride&&this.top===0)return this.frame.slice(0,w*h);\n"
    "const out:number[]=[];for(let y=0;y<h;y++){const "
    "at=(this.top+y)*this.stride+this.left;\n"
    "for(let x=0;x<w;x++)out.push(this.frame[at+(this.reverse?w-x-1:x)]);}return "
    "out;}}\n"
    "class "
    "$KZHybridBinarizer{source:any;constructor(source:any){this.source=source;}}\n"
    "class "
    "$KZBinaryBitmap{source:any;constructor(binarizer:$KZHybridBinarizer){this.source="
    "binarizer.source;}}\n"
    "function $kDecodeBarcode(bitmap:$KZBinaryBitmap,formats:any):any{\n"
    "const src=bitmap.source;const raw=src.frame?.$decoded;"
    "if(raw!==undefined){if(!formats)return {text:raw};const i=raw.indexOf(':');"
    "return {text:raw.slice(i+1),barcodeFormat:{name:raw.slice(0,i)}};}"
    "const frame=src.getMatrix();\n"
    "const header=JSON.stringify({width:src.width,height:src.height,formats});\n"
    "const chunks:string[]=[header,'\\n'];\n"
    "for(let i=0;i<frame.length;i+=1024){const "
    "part=frame.slice(i,i+1024).map((v:number)=>v&255);\n"
    "chunks.push(String.fromCharCode(...part));}\n"
    "const reply=$kBarcode(chunks.join(''));\n"
    "if(!reply)throw {$exception:'IllegalStateException',message:'Barcode provider "
    "unavailable'};\n"
    "const result=JSON.parse(reply);\n"
    "if(result.error)throw {$exception:result.error};\n"
    "if(result.text===undefined)throw {$exception:'ReaderException'};\n"
    "return {text:result.text,barcodeFormat:{name:result.format}};}\n"
    "class $KZQRCodeReader{decode(bitmap:$KZBinaryBitmap):any{return "
    "$kDecodeBarcode(bitmap,null);}}\n"
    "class $KZMultiFormatOneDReader{formats:any;\n"
    "constructor(hints:any){this.formats=hints.getValue('POSSIBLE_FORMATS');}\n"
    "decode(bitmap:$KZBinaryBitmap,hints:any):any{return "
    "$kDecodeBarcode(bitmap,this.formats);}}\n";
