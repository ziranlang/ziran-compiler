/* UUID fields stay hexadecimal so the 128-bit value is never rounded. */
static int kotlin_uuid(Parser *p, Text n, Text imported) {
  if (lookup(p->source_types, n)) {
    return 0;
  }
  if (imported ? !strcmp(imported, "java.util.UUID")
               : (!strcmp(n, "java.util.UUID") ||
                  (!strcmp(n, "UUID") && has(p->wildcards, "java.util.")))) {
    p->uuid_used |= 1;
    return 1;
  }
  return 0;
}

static const char uuid_support[] =
    "class $KUUID {\n"
    "text:string;\n"
    "constructor(text:string){this.text=text;}\n"
    "static fromString(input:string):$KUUID {\n"
    "const groups=input.split('-');\n"
    "const widths=[8,4,4,4,12];\n"
    "if(input.length>36||groups.length!==5)throw "
    "{$exception:'IllegalArgumentException',message:'Invalid UUID string: '+input};\n"
    "let text='';\n"
    "for(let i=0;i<5;i++){\n"
    "let group=groups[i];\n"
    "if(group.startsWith('+'))group=group.slice(1);\n"
    "if(!/^[0-9a-fA-F]+$/.test(group))throw "
    "{$exception:'NumberFormatException',message:'Invalid UUID field'};\n"
    "group=group.toLowerCase();\n"
    "const significant=group.replace(/^0+/,'');\n"
    "if(significant.length>16||(significant.length===16&&significant.charAt(0)>'7'))"
    "throw {$exception:'NumberFormatException',message:'UUID field overflow'};\n"
    "if(i!==0)text+='-';\n"
    "text+=group.padStart(widths[i],'0').slice(-widths[i]);\n"
    "}\n"
    "return new $KUUID(text);\n"
    "}\n"
    "toString():string{return this.text;}\n"
    "$kotlinEquals(other:any):boolean{return other instanceof "
    "$KUUID&&this.text===other.text;}\n"
    "}\n";

/* Kotlin/JVM replaces unpaired UTF-16 surrogates with a question mark,
 * then exposes the encoded octets as signed Byte values. */
static const char utf8_support[] =
    "import {encodeUtf8 as $kEncodeUtf8} from 'ziran/text/utf8';\n"
    "function $kUtf8(text:string):number[]{\n"
    "let clean=\"\", start=0;\n"
    "for(let i=0;i<text.length;i++){\n"
    "const c=text.charCodeAt(i);\n"
    "if(c<0xd800||c>0xdfff)continue;\n"
    "const next=text.charCodeAt(i+1);\n"
    "if(c<0xdc00&&next>=0xdc00&&next<=0xdfff){i++;continue;}\n"
    "clean+=text.slice(start,i)+\"?\";start=i+1;\n"
    "}\n"
    "if(start>0)text=clean+text.slice(start);\n"
    "const encoded=$kEncodeUtf8(text);\n"
    "const bytes:number[]=[];\n"
    "for(let i=0;i<encoded.length;i++)bytes.push((encoded[i]<<24)>>24);\n"
    "return bytes;\n"
    "}\n";
