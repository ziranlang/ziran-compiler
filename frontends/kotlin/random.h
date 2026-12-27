/* Kotlin's seeded generator uses five signed 32-bit words, a Weyl counter
 * and 64 warm-up draws. Keep Default independent of seeded instances. */
static const char kotlin_random_support[] =
    "class $KRandom {"
    "x:number;y:number;z:number;w:number;v:number;counter:number;"
    "constructor(seed:number){"
    "this.x=seed|0;this.y=Math.floor(seed/4294967296)|0;this.z=0;this.w=0;"
    "this.v=~this.x;this.counter=(this.x<<10)^(this.y>>>4);"
    "for(let i=0;i<64;i++)this.nextInt();}"
    "nextInt():number{const t=this.x^(this.x>>>2);const v=this.v;"
    "this.x=this.y;this.y=this.z;this.z=this.w;this.w=v;"
    "this.v=t^(t<<1)^v^(v<<4);this.counter=(this.counter+362437)|0;"
    "return (this.v+this.counter)|0;}"
    "nextFloat():number{return (this.nextInt()>>>8)/16777216;}"
    "static readonly Default=new $KRandom(Math.floor(Math.random()*4294967296));"
    "}\n";
