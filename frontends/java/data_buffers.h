/* Bank arrays are shared with callers. Copy the outer array and offsets so
 * changing either after construction cannot redirect accesses. */
static int data_buffer_type(const char *owner) {
  static const char *types[] = {"Byte",  "UShort", "Short", "Int",
                                "Float", "Double", "",      NULL};
  if (strncmp(owner, "java.awt.image.DataBuffer", 25)) {
    return -1;
  }
  for (int i = 0; types[i]; i++) {
    if (!strcmp(owner + 25, types[i])) {
      return i;
    }
  }
  return -1;
}

static void enable_data_buffers(Java *j) {
  j->data_buffers = 1;
  j->numeric |= 3;
}

static const char data_buffer_support[] =
    "function $dataBits(k:number):number{if(k<0||k>5)throw new "
    "Error('IllegalArgumentException');return k===0?8:k<3?16:k===5?64:32;} "
    "class $DataBuffer{ "
    "k:number;size:number;rows:number[][]=[];offsets:number[]=[]; "
    "constructor(k:number,v:any,n?:number,o?:any){this.k=k; "
    "if(typeof v==='number'){this.size=v;if(v<0)throw new "
    "Error('NegativeArraySizeException');const banks=n===undefined?1:n;for(let "
    "i=0;i<banks;i++){let row:number[]=[];for(let "
    "j=0;j<v;j++)row.push(0);this.rows.push(row);this.offsets.push(0);}} "
    "else{this.size=n as "
    "number;if(Array.isArray(v[0])){this.rows=v.slice();if(o!==undefined&&o.length!==v."
    "length)throw new Error('IllegalArgumentException');for(let "
    "i=0;i<v.length;i++)this.offsets.push(o===undefined?0:o[i]);}else{this.rows.push(v)"
    ";this.offsets.push(o===undefined?0:o);}}} "
    "getDataType():number{return this.k;}getSize():number{return "
    "this.size;}getNumBanks():number{return this.rows.length;} "
    "getOffset():number{return this.offsets[0];}getOffsets():number[]{return "
    "this.offsets.slice();} "
    "getData(b:number=0):number[]{if(b<0||b>=this.rows.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');return this.rows[b];} "
    "getBankData():number[][]{return this.rows.slice();} "
    "index(b:number,i:number):number{const row=this.getData(b);let "
    "p=i+this.offsets[b];if(p<0||p>=row.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');return p;} "
    "getElemDouble(i:number,j?:number):number{const "
    "b=j===undefined?0:i,p=this.index(b,j===undefined?i:j);let "
    "v=this.rows[b][p];return this.k===0?v&255:this.k===1?v&65535:v;} "
    "getElemFloat(i:number,j?:number):number{return "
    "$javaF32(this.getElemDouble(i,j));} "
    "getElem(i:number,j?:number):number{return $javaI32(this.getElemDouble(i,j));} "
    "setElemDouble(i:number,j:number,x?:number){const "
    "b=x===undefined?0:i,p=this.index(b,x===undefined?i:j);let v=x===undefined?j:x; "
    "if(this.k<4)v=$javaI32(v);this.rows[b][p]=this.k===0?(v<<24)>>24:this.k===1||this."
    "k===2?(v<<16)>>16:this.k===4?$javaF32(v):v;} "
    "setElemFloat(i:number,j:number,x?:number){if(x===undefined)this.setElemDouble(i,$"
    "javaF32(j));else this.setElemDouble(i,j,$javaF32(x));} "
    "setElem(i:number,j:number,x?:number){this.setElemDouble(i,j,x);}} ";
