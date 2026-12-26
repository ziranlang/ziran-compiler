static const char *sdk_member(Java *j, const char *owner, Lexer *look);

static const char *audio_field(Java *j) {
  if (j->l.token.kind != TOK_NAME) {
    return NULL;
  }
  static const char *const names[][6] = {{"javax.sound.sampled.AudioFormat.Encoding",
                                          "PCM_SIGNED", "PCM_UNSIGNED", "PCM_FLOAT",
                                          "ALAW", "ULAW"},
                                         {"javax.sound.sampled.AudioFileFormat.Type",
                                          "WAVE", "AIFF", "AIFC", "AU", "SND"}};
  for (int i = 0; i < 2; i++) {
    Lexer look;
    const char *field = sdk_member(j, names[i][0], &look);
    if (!field) {
      continue;
    }
    for (int k = 1; k < 6; k++) {
      if (!strcmp(names[i][k], field)) {
        while (j->l.token.start < look.token.start) {
          next(j);
        }
        j->midi = j->maps = j->sequences = 1;
        write_word(j, format(j, "$audio%s", field));
        return names[i][0];
      }
    }
  }
  return NULL;
}

/* In-memory MIDI messages, events and tracks. Byte arrays use signed Java bytes. */
static const char *midi_type(const char *owner) {
  if (!strcmp(owner, "javax.sound.sampled.AudioFormat")) {
    return "$SampleFormat";
  }
  if (!strcmp(owner, "javax.sound.sampled.AudioFileFormat")) {
    return "$SampleFile";
  }
  if (!strcmp(owner, "javax.sound.sampled.AudioFormat.Encoding")) {
    return "$AudioLabel";
  }
  if (!strcmp(owner, "javax.sound.sampled.AudioFileFormat.Type")) {
    return "$AudioLabel";
  }
  if (!strcmp(owner, "javax.sound.sampled.AudioInputStream")) {
    return "$SampleStream";
  }
  if (strncmp(owner, "javax.sound.midi.", 17)) {
    return NULL;
  }
  if (!strcmp(owner + 17, "ShortMessage")) {
    return "$MidiShort";
  }
  if (!strcmp(owner + 17, "SysexMessage")) {
    return "$MidiSysex";
  }
  if (!strcmp(owner + 17, "MetaMessage")) {
    return "$MidiMeta";
  }
  if (!strcmp(owner + 17, "MidiMessage")) {
    return "$MidiMessage";
  }
  if (!strcmp(owner + 17, "MidiEvent")) {
    return "$MidiEvent";
  }
  if (!strcmp(owner + 17, "MidiFileFormat")) {
    return "$MidiFormat";
  }
  if (!strcmp(owner + 17, "Sequence")) {
    return "$MidiSequence";
  }
  if (!strcmp(owner + 17, "Track")) {
    return "$MidiTrack";
  }
  if (!strcmp(owner + 17, "Patch")) {
    return "$MidiPatch";
  }
  if (!strcmp(owner + 17, "VoiceStatus")) {
    return "$MidiVoice";
  }
  return NULL;
}

static const char midi_support[] =
    "function $midiFail():never{throw new Error('InvalidMidiDataException');} "
    "function $midiByte(n:number){return n<<24>>24;} "
    "abstract class $MidiMessage {abstract "
    "clone():any;bytes:number[]=[];getStatus(){return "
    "this.bytes.length?this.bytes[0]&255:0;}getMessage(){return "
    "this.bytes.slice();}getLength(){return this.bytes.length;}} "
    "class $MidiShort extends $MidiMessage "
    "{constructor(...a:number[]){super();if(!a.length)this.bytes=[-112,64,127];else "
    "this.setMessage(...a);} "
    "setMessage(...a:number[]){let "
    "s=a[0],d1=a[1],d2=a[2];if(a.length===4){if(s<128||s>=240||d1<0||d1>15)$midiFail();"
    "s=(s&240)|d1;d1=a[2];d2=a[3];} "
    "let n=0;if(s>=128&&s<240)n=(s&224)===192?1:2;else if(s===241||s===243)n=1;else "
    "if(s===242)n=2;else "
    "if(s!==246&&s!==247&&(s<248||s>255))$midiFail();if(n>0&&(a.length===1||d1<0||d1>"
    "127)||n===2&&(d2<0||d2>127))$midiFail();this.bytes=[$midiByte(s)];if(n)this.bytes."
    "push(d1);if(n===2)this.bytes.push(d2);} "
    "getCommand(){return this.getStatus()&240;}getChannel(){return "
    "this.getStatus()&15;}getData1(){return "
    "this.bytes.length>=2?this.bytes[1]:0;}getData2(){return "
    "this.bytes.length===3?this.bytes[2]:0;}clone(){const m=new "
    "$MidiShort();m.bytes=this.getMessage();return m;}} "
    "class $MidiMeta extends $MidiMessage "
    "{start=2;constructor(...a:any[]){super();if(!a.length)this.bytes=[-1,0];else "
    "this.setMessage(a[0],a[1],a[2]);} "
    "setMessage(t:number,data:number[],n:number){if(t<0||t>127)$midiFail();if(n<0||n>0&"
    "&(!data||n>data.length))throw new Error('IndexOutOfBoundsException');const "
    "b=[n&127];for(let "
    "x=n>>>7;x;x>>>=7)b.unshift($midiByte(128|(x&127)));this.start=2+b.length;this."
    "bytes=[-1,t].concat(b);if(n)this.bytes=this.bytes.concat(data.slice(0,n));} "
    "getData(){return this.bytes.slice(this.start);}getType(){return "
    "this.bytes[1];}clone(){const m=new "
    "$MidiMeta();m.bytes=this.getMessage();m.start=this.start;return m;}} "
    "class $MidiSysex extends $MidiMessage "
    "{constructor(...a:any[]){super();if(!a.length)this.bytes=[-16,-9];else "
    "this.setMessage(...a);}setMessage(...a:any[]){const full=a.length===2;const "
    "data=a[a.length-2];const "
    "s=full?data[0]&255:a[0];if(s!==240&&s!==247)$midiFail();const "
    "n=a[a.length-1];if(n<0||n>data.length)throw new "
    "Error('IndexOutOfBoundsException');this.bytes=data.slice(0,n);if(!full)this.bytes."
    "unshift($midiByte(s));}getData(){return this.bytes.slice(1);}clone(){return new "
    "$MidiSysex(this.bytes,this.bytes.length);}} "
    "class $MidiEvent "
    "{message:any;tick:number;constructor(m:any,t:number){this.message=m;this.tick=t;}"
    "getMessage(){return this.message;}getTick(){return "
    "this.tick;}setTick(n:number){this.tick=n;}} "
    "class $MidiTrack {end=new $MidiEvent(new "
    "$MidiMeta(47,[],0),0);events:any[]=[];constructor(){this.events.push(this.end);}"
    "size(){return this.events.length;}ticks(){return "
    "this.size()?this.events[this.size()-1].tick:0;} "
    "get(i:number){if(i<0||i>=this.size())throw new "
    "Error('ArrayIndexOutOfBoundsException');return this.events[i];} "
    "add(e:any){if(e===null||this.events.indexOf(e)>=0)return "
    "false;if(this.events[this.size()-1]!==this.end){this.end.tick=this.ticks();this."
    "events.push(this.end);}if(e.tick>this.end.tick)this.end.tick=e.tick;const "
    "b=e.message.bytes;if(b.length===3&&b[0]===-1&&b[1]===47&&b[2]===0)return true;let "
    "pos=this.size()-1;while(pos>0&&this.events[pos-1].tick>e.tick)pos--;this.events."
    "splice(pos,0,e);return true;} "
    "remove(e:any){const i=this.events.indexOf(e);if(i<0)return "
    "false;this.events.splice(i,1);return true;}} "
    "class $MidiSequence "
    "{division:number;resolution:number;tracks:any[]=[];constructor(d:number,r:number,"
    "n:number=0){if(d!==0&&d!==24&&d!==25&&d!==30&&Math.abs(d-29.97)>0.000001)$"
    "midiFail();this.division=d;this.resolution=r;for(let "
    "i=0;i<n;i++)this.createTrack();} "
    "createTrack(){const t=new $MidiTrack();this.tracks.push(t);return "
    "t;}deleteTrack(t:any){const i=this.tracks.indexOf(t);if(i<0)return "
    "false;this.tracks.splice(i,1);return true;}getDivisionType(){return "
    "this.division;}getResolution(){return this.resolution;}getTracks(){return "
    "this.tracks.slice();}getTickLength(){let n=0;for(let "
    "i=0;i<this.tracks.length;i++)n=Math.max(n,this.tracks[i].ticks());return n;} "
    "getMicrosecondLength(){const "
    "ticks=this.getTickLength();if(this.division!==0)return "
    "Math.trunc(ticks*1000000/(this.division*this.resolution));let "
    "tempo=500000,last=0,total=0;if(this.tracks.length){const "
    "events=this.tracks[0].events;for(let i=0;i<events.length;i++){const "
    "e=events[i];const "
    "b=e.message.bytes;if(b.length!==6||b[0]!==-1||b[1]!==81||b[2]!==3)continue;total+="
    "Math.trunc((e.tick-last)*tempo/"
    "this.resolution);last=e.tick;tempo=((b[3]&255)<<16)|((b[4]&255)<<8)|(b[5]&255);}}"
    "return total+Math.trunc((ticks-last)*tempo/this.resolution);}} "
    "class $MidiPatch "
    "{bank:number;program:number;constructor(b:number,p:number){this.bank=b;this."
    "program=p;}getBank(){return this.bank;}getProgram(){return this.program;}} "
    "class $MidiVoice {active=false;channel=0;bank=0;program=0;note=0;volume=0;} "
    "class $MidiFormat "
    "{t:number;div:number;res:number;size:number;duration:number;props:any;constructor("
    "t:number,d:number,r:number,n:number,us:number,p:any=null){this.t=t;this.div=d;"
    "this.res=r;this.size=n;this.duration=us;this.props=$audioProps(p);}getType(){"
    "return this.t;}getDivisionType(){return this.div;}getResolution(){return "
    "this.res;}getByteLength(){return this.size;}getMicrosecondLength(){return "
    "this.duration;}properties(){return "
    "this.props===null?$audioProps(null):this.props;}getProperty(k:string){return "
    "this.props===null?null:this.props.get(k);}} "
    "class $AudioLabel "
    "{name:string;ext:any;constructor(n:string,e:any=null){this.name=n;this.ext=e;}"
    "equals(b:any){return b instanceof "
    "$AudioLabel&&(this.ext===null)===(b.ext===null)&&this.name===b.name;}hashCode(){"
    "let h=0;for(let "
    "i=0;i<this.name.length;i++)h=(31*h+this.name.charCodeAt(i))|0;return "
    "h;}toString(){return this.name;}getExtension(){return this.ext;}} "
    "function $audioRate(n:number){return n===-1?'unknown sample "
    "rate':String(n)+(Number.isInteger(n)?'.0':'')+' Hz';} "
    "class $SampleFormat "
    "{enc:any;rate:number;bits:number;channels:number;width:number;fps:number;big:"
    "boolean;props:any=null; "
    "constructor(...a:any[]){if(a.length===5){this.enc=a[3]?$audioPCM_SIGNED:$audioPCM_"
    "UNSIGNED;this.rate=a[0];this.bits=a[1];this.channels=a[2];this.width=a[1]===-1||a["
    "2]===-1?-1:Math.ceil(a[1]/"
    "8)*a[2];this.fps=a[0];this.big=a[4];}else{this.enc=a[0];this.rate=a[1];this.bits="
    "a[2];this.channels=a[3];this.width=a[4];this.fps=a[5];this.big=a[6];if(a.length==="
    "8)this.props=$audioProps(a[7]);}} "
    "getEncoding(){return this.enc;}getSampleRate(){return "
    "this.rate;}getSampleSizeInBits(){return this.bits;}getChannels(){return "
    "this.channels;}getFrameSize(){return this.width;}getFrameRate(){return "
    "this.fps;}isBigEndian(){return this.big;}properties(){return "
    "this.props===null?$audioProps(null):this.props;}getProperty(k:string){return "
    "this.props===null?null:this.props.get(k);} "
    "matches(f:any){return "
    "this.enc.equals(f.enc)&&(f.rate===-1||f.rate===this.rate)&&(f.bits===-1||f.bits==="
    "this.bits)&&(f.channels===-1||f.channels===this.channels)&&(f.width===-1||f.width="
    "==this.width)&&(f.fps===-1||f.fps===this.fps)&&(this.bits<=8||this.big===f.big);} "
    "toString(){let s=this.enc.toString()+' '+$audioRate(this.rate)+', "
    "'+(this.bits===-1?'unknown bits per sample':this.bits+' bit')+', "
    "'+(this.channels===1?'mono':this.channels===2?'stereo':this.channels===-1?'"
    "unknown number of channels':this.channels+' channels')+', "
    "'+(this.width===-1?'unknown frame size':this.width+' "
    "bytes/frame');if(this.fps!==this.rate)s+=', '+(this.fps===-1?'unknown frame "
    "rate':String(this.fps)+(Number.isInteger(this.fps)?'.0':'')+' "
    "frames/"
    "second');if(this.bits>8&&(this.enc.name==='PCM_SIGNED'||this.enc.name==='PCM_"
    "UNSIGNED'))s+=this.big?', big-endian':', little-endian';return s;}} "
    "class $SampleFile "
    "{t:any;f:any;n:number;props:any;constructor(t:any,f:any,n:number,p:any=null){this."
    "t=t;this.f=f;this.n=n;this.props=$audioProps(p);}getType(){return "
    "this.t;}getFormat(){return this.f;}getFrameLength(){return "
    "this.n;}getByteLength(){return -1;}properties(){return "
    "this.props===null?$audioProps(null):this.props;}getProperty(k:string){return "
    "this.props===null?null:this.props.get(k);}toString(){return this.t.toString()+' "
    "(.'+this.t.ext+') file, data format: '+this.f.toString()+(this.n===-1?'':', frame "
    "length: '+this.n);}} "
    "class $SampleStream "
    "{src:any;fmt:any;n:number;w:number;pos=0;saved=0;pending:number[]=[];backup:"
    "number[]=[]; "
    "constructor(s:any,f:any,n:number){this.src=s;this.fmt=f;this.n=n;this.w=Math.max("
    "1,f.getFrameSize());}getFormat(){return this.fmt;}getFrameLength(){return "
    "this.n;}markSupported(){return "
    "this.src.markSupported();}mark(n:number){this.src.mark(n);if(this.markSupported())"
    "{this.saved=this.pos;this.backup=this.pending.slice();}}reset(){this.src.reset();"
    "this.pos=this.saved;this.pending=this.backup.slice();}close(){this.src.close();} "
    "limit(n:number){return "
    "this.n===-1?n:Math.min(n,(this.n-this.pos)*this.w);}available(){const "
    "a=this.src.available();return "
    "this.n!==-1&&Math.floor(a/this.w)>this.n-this.pos?(this.n-this.pos)*this.w:a;} "
    "read(...args:any[]):number{if(!args.length){if(this.w!==1)throw new "
    "Error('IOException');const one=[0];return "
    "this.read(one,0,1)<0?-1:one[0]&255;}const buf=args[0];const "
    "off=args.length===3?args[1]:0;let "
    "n=args.length===3?args[2]:buf.length;n-=n%this.w;if(n===0)return "
    "0;n=this.limit(n);if(n<=0)return -1;const k=this.pending.length;for(let "
    "i=0;i<k;i++)buf[off+i]=this.pending[i];const "
    "count=this.src.read(buf,off+k,n-k);if(count<0)return -1;const total=count+k;const "
    "ready=total-total%this.w;this.pending=buf.slice(off+ready,off+total);this.pos+="
    "ready/this.w;return ready;} "
    "skip(n:number){n=this.limit(n-n%this.w);let done=0;while(done<n){const "
    "k=this.src.skip(n-done);if(k>0)done+=k;else if(this.src.read()<0)break;else "
    "done++;}if(done%this.w)throw new "
    "Error('IOException');this.pos+=done/this.w;return done;}} "
    " "
    "function $audioProps(p:any){const m=new "
    "$StringMap('HashMap');if(p!==null)m.putAll(p);m.frozen=true;return m;} "
    "const $audioPCM_SIGNED=new $AudioLabel('PCM_SIGNED'); "
    "const $audioPCM_UNSIGNED=new $AudioLabel('PCM_UNSIGNED'); "
    "const $audioALAW=new $AudioLabel('ALAW'); "
    "const $audioULAW=new $AudioLabel('ULAW'); "
    "const $audioPCM_FLOAT=new $AudioLabel('PCM_FLOAT'); "
    "const $audioAU=new $AudioLabel('AU','au'); "
    "const $audioAIFF=new $AudioLabel('AIFF','aif'); "
    "const $audioAIFC=new $AudioLabel('AIFF-C','aifc'); "
    "const $audioWAVE=new $AudioLabel('WAVE','wav'); "
    "const $audioSND=new $AudioLabel('SND','snd'); ";
