/* Only explicit reference element types select this storage, keeping
 * remove(int) distinct from remove(Object). Maps and sets use string keys. */
static const char *sequence_constructor(Java *j, const char *owner, Lexer look) {
  if (!token_take(&look, "<")) {
    return NULL;
  }
  if (look.token.kind == TOK_NAME && rfc822_kind(j, look.token.text) == RFC_TOKEN) {
    if (strcmp(owner, "java.util.ArrayList") && strcmp(owner, "java.util.LinkedList")) {
      return NULL;
    }
    lex_next(&look);
  } else if (!token_take(&look, "String") || lookup(j->declared_types, "String")) {
    return NULL;
  }
  int map = token_take(&look, ",");
  if ((map && !token_take(&look, "String")) || !token_take(&look, ">") ||
      !token_is(&look, "(")) {
    return NULL;
  }
  if (map && (!strcmp(owner, "java.util.AbstractMap.SimpleEntry") ||
              !strcmp(owner, "java.util.AbstractMap.SimpleImmutableEntry"))) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->maps = 1;
    write_word(j, "$simpleEntry");
    argument_list(j, strstr(owner, "Immutable") ? "false" : "true");
    return owner;
  }
  static const char *maps[] = {"java.util.HashMap",
                               "java.util.LinkedHashMap",
                               "java.util.TreeMap",
                               "java.util.Hashtable",
                               "java.util.concurrent.ConcurrentHashMap",
                               "java.util.concurrent.ConcurrentSkipListMap",
                               NULL};
  static const char *sets[] = {"java.util.HashSet",
                               "java.util.LinkedHashSet",
                               "java.util.TreeSet",
                               "java.util.concurrent.ConcurrentSkipListSet",
                               "java.util.concurrent.CopyOnWriteArraySet",
                               NULL};
  const char **group = map ? maps : sets;
  for (int i = 0; group[i]; i++) {
    if (!strcmp(group[i], owner)) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      j->maps = 1;
      write_word(j, map ? "new $StringMap" : "new $StringSet");
      argument_list(j, format(j, "'%s'", strrchr(owner, '.') + 1));
      return owner;
    }
  }
  if (map) {
    return NULL;
  }
  if (!strcmp(owner, "java.util.PriorityQueue") ||
      !strcmp(owner, "java.util.concurrent.PriorityBlockingQueue")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->priority = j->sequences = j->pipelines = 1;
    write_word(j, "new $HeapQueue");
    argument_list(j, format(j, "'%s'", strrchr(owner, '.') + 1));
    return owner;
  }
  static const char *types[] = {"java.util.ArrayList",
                                "java.util.LinkedList",
                                "java.util.Vector",
                                "java.util.Stack",
                                "java.util.ArrayDeque",
                                "java.util.concurrent.ConcurrentLinkedDeque",
                                "java.util.concurrent.ConcurrentLinkedQueue",
                                "java.util.concurrent.LinkedBlockingDeque",
                                "java.util.concurrent.LinkedBlockingQueue",
                                "java.util.concurrent.LinkedTransferQueue",
                                "java.util.concurrent.ArrayBlockingQueue",
                                "java.util.concurrent.CopyOnWriteArrayList",
                                NULL};
  for (int i = 0; types[i]; i++) {
    if (!strcmp(types[i], owner)) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      j->sequences = 1;
      write_word(j, "new $Sequence");
      argument_list(j, format(j, "'%s'", strrchr(owner, '.') + 1));
      return owner;
    }
  }
  return NULL;
}

static const char sequence_support[] =
    "class $SeqIterator{a:any[];i:number;step:number;last:number=-1;owner:any; "
    "constructor(a:any[],i:number,s:number,owner:any=null){this.a=a;this.i=i;this.step="
    "s;this.owner=owner;}"
    " hasMoreElements():boolean{return this.hasNext();}"
    "hasPrevious():boolean{return this.i>0;}"
    "hasNext():boolean{return this.i>=0&&this.i<this.a.length;}"
    " next():any{if(!this.hasNext())throw new "
    "Error('NoSuchElementException');this.last=this.i;this.i+=this.step;return "
    "this.a[this.last];}"
    " previous():any{if(this.i<=0)throw new "
    "Error('NoSuchElementException');this.last=--this.i;return this.a[this.i];}"
    " nextElement():any{return this.next();}"
    "asIterator():any{return this;}"
    "nextIndex():number{return this.i;}"
    "previousIndex():number{return this.i-1;}"
    " check():void{if(this.owner===null)throw new "
    "Error('UnsupportedOperationException');if(this.last<0)throw new "
    "Error('IllegalStateException');}"
    " remove():void{this.check();this.owner.erase(this.last);if(this.last<this.i)this."
    "i--;this.last=-1;}"
    " set(x:any):void{this.check();this.owner.set(this.last,x);}"
    " add(x:any):void{if(this.owner===null)throw new "
    "Error('UnsupportedOperationException');this.owner.add(this.i,x);this.i++;this."
    "last=-1;}"
    " forEachRemaining(f:any):void{if(f===null)throw new "
    "Error('NullPointerException');while(this.hasNext())f.accept(this.next());}"
    "}"
    " class $Sequence{frozen:boolean=false;writable():void{if(this.frozen)throw new "
    "Error('UnsupportedOperationException');}"
    "t:string;a:any[];max:number;cap:number;inc:number;list:boolean;constructor(t:"
    "string,...args:any[]){this.t=t;this.a=[];this.max=2147483647;this.cap=10;this.inc="
    "0;this.list=t==='Vector'||t==='Stack'||t==='ArrayList'||t==='CopyOnWriteArrayList'"
    "||t==='LinkedList';if(args.length>0){const x=args[0];if(typeof "
    "x==='number'){if(x<0)throw new "
    "Error('IllegalArgumentException');if(t==='Vector'){this.cap=x;if(args.length>1)"
    "this.inc=args[1];}"
    "if(t==='ArrayBlockingQueue'||t==='LinkedBlockingQueue'||t==='LinkedBlockingDeque')"
    "{if(x===0)throw new "
    "Error('IllegalArgumentException');this.max=x;if(args.length===3)this.addAll(args["
    "2]);}"
    "}"
    "else {const data=x instanceof $Sequence?x.a:x;for(let "
    "i=0;i<data.length;i++)this.add(data[i]);if(t==='Vector')this.cap=data.length;}"
    "}"
    "}"
    "forEach(f:any):void{if(f===null)throw new Error('NullPointerException');for(let "
    "i=0;i<this.size();i++)f.accept(this.a[i]);}"
    "removeIf(f:any):boolean{this.writable();if(f===null)throw new "
    "Error('NullPointerException');const kept:any[]=[];for(let "
    "i=0;i<this.size();i++)if(!f.test(this.a[i]))kept.push(this.a[i]);if(kept.length==="
    "this.size())return false;this.a=kept;return true;}"
    "replaceAll(f:any):void{this.writable();if(f===null)throw new "
    "Error('NullPointerException');for(let "
    "i=0;i<this.size();i++)this.a[i]=f.apply(this.a[i]);}"
    "sort(c:any):void{this.writable();for(let i=1;i<this.size();i++){let j=i;const "
    "x=this.a[i];while(j>0&&(c===null?this.a[j-1]>x:c.compare(this.a[j-1],x)>0)){this."
    "a[j]=this.a[j-1];j--;}"
    "this.a[j]=x;}"
    "}"
    "size():number{return this.a.length;}"
    "capacity():number{return this.cap;}"
    "remainingCapacity():number{return "
    "this.t==='LinkedTransferQueue'?2147483647:this.max-this.size();}"
    "isEmpty():boolean{return this.size()===0;}"
    "empty():boolean{return this.isEmpty();}"
    "clear():void{this.writable();this.a=[];}"
    "removeAllElements():void{this.clear();}"
    "check(i:number,n:number):void{if(i<0||i>=n)throw new "
    "Error('IndexOutOfBoundsException');}"
    "get(i:number):any{this.check(i,this.size());return this.a[i];}"
    "elementAt(i:number):any{return this.get(i);}"
    "set(i:number,v:any):any{this.writable();const old=this.get(i);this.a[i]=v;return "
    "old;}"
    "setElementAt(v:any,i:number):void{this.set(i,v);}"
    "insert(i:number,x:any):void{this.writable();this.check(i,this.size()+1);if(!this."
    "list&&x===null)throw new "
    "Error('NullPointerException');if(this.size()>=this.max)throw new "
    "Error('IllegalStateException');if(this.size()===this.cap)this.cap+=this.inc>0?"
    "this.inc:this.cap>0?this.cap:1;this.a.splice(i,0,x);}"
    "add(...args:any[]):boolean{if(args.length===1)this.insert(this.size(),args[0]);"
    "else this.insert(args[0],args[1]);return true;}"
    "addElement(x:any):void{this.add(x);}"
    "insertElementAt(x:any,i:number):void{this.insert(i,x);}"
    "addFirst(x:any):void{this.insert(0,x);}"
    "addLast(x:any):void{this.add(x);}"
    "addAll(...args:any[]):boolean{this.writable();const "
    "b=args[args.length-1].a.slice();const "
    "start=args.length===1?this.size():args[0];this.check(start,this.size()+1);for(let "
    "i=0;i<b.length;i++)this.insert(start+i,b[i]);return b.length>0;}"
    "addIfAbsent(x:any):boolean{return !this.contains(x)&&this.add(x);}"
    "addAllAbsent(b:$Sequence):number{let count=0;for(let "
    "i=0;i<b.size();i++)if(this.addIfAbsent(b.get(i)))count++;return count;}"
    "setSize(n:number):void{this.writable();if(n<0)throw new "
    "Error('ArrayIndexOutOfBoundsException');while(this.size()<n)this.add(null);this.a."
    "length=n;}"
    "indexOf(x:any,...args:number[]):number{const start=args.length?args[0]:0;for(let "
    "i=start;i<this.size();i++)if(this.a[i]===x)return i;return -1;}"
    "lastIndexOf(x:any,...args:number[]):number{const "
    "start=args.length?args[0]:this.size()-1;for(let "
    "i=start;i>=0;i--)if(this.a[i]===x)return i;return -1;}"
    "contains(x:any):boolean{return this.indexOf(x)>=0;}"
    "containsAll(b:$Sequence):boolean{for(let "
    "i=0;i<b.size();i++)if(!this.contains(b.get(i)))return false;return true;}"
    "search(x:any):number{const i=this.lastIndexOf(x);return i<0?-1:this.size()-i;}"
    "erase(i:number):any{this.writable();const "
    "old=this.get(i);this.a.splice(i,1);return old;}"
    "removeElementAt(i:number):void{this.erase(i);}"
    "remove(...args:any[]):any{this.writable();if(!args.length)return "
    "this.removeFirst();const x=args[0];return typeof "
    "x==='number'&&this.list?this.erase(x):this.removeFirstOccurrence(x);}"
    "removeFirstOccurrence(x:any):boolean{const i=this.indexOf(x);if(i<0)return "
    "false;this.erase(i);return true;}"
    "removeLastOccurrence(x:any):boolean{const i=this.lastIndexOf(x);if(i<0)return "
    "false;this.erase(i);return true;}"
    "removeElement(x:any):boolean{return this.removeFirstOccurrence(x);}"
    "filterBy(b:$Sequence,keep:boolean):boolean{this.writable();const "
    "n=this.size();for(let "
    "i=n-1;i>=0;i--)if(b.contains(this.a[i])!==keep)this.erase(i);return "
    "n!==this.size();}"
    "removeAll(b:$Sequence):boolean{this.writable();return this.filterBy(b,false);}"
    "retainAll(b:$Sequence):boolean{this.writable();return this.filterBy(b,true);}"
    "end(last:boolean,remove:boolean,required:boolean):any{if(this.isEmpty()){if("
    "required)throw new "
    "Error(this.t==='Stack'?'EmptyStackException':'NoSuchElementException');return "
    "null;}"
    "const i=last?this.size()-1:0;return remove?this.erase(i):this.get(i);}"
    "getFirst():any{return this.end(false,false,true);}"
    "getLast():any{return this.end(true,false,true);}"
    "firstElement():any{return this.getFirst();}"
    "lastElement():any{return this.getLast();}"
    "element():any{return this.getFirst();}"
    "removeFirst():any{return this.end(false,true,true);}"
    "removeLast():any{return this.end(true,true,true);}"
    "peekFirst():any{return this.end(false,false,false);}"
    "peekLast():any{return this.end(true,false,false);}"
    "peek():any{return this.t==='Stack'?this.getLast():this.peekFirst();}"
    "pollFirst():any{return this.end(false,true,false);}"
    "pollLast():any{return this.end(true,true,false);}"
    "poll():any{return this.pollFirst();}"
    "offerFirst(x:any):boolean{if(this.size()>=this.max)return "
    "false;this.addFirst(x);return true;}"
    "offerLast(x:any):boolean{return this.size()<this.max&&this.add(x);}"
    "offer(x:any):boolean{return this.offerLast(x);}"
    "push(x:any):any{if(this.t==='Stack')this.add(x);else this.addFirst(x);return x;}"
    "pop():any{return this.t==='Stack'?this.removeLast():this.removeFirst();}"
    "drainTo(b:$Sequence,...args:number[]):number{if(this===b)throw new "
    "Error('IllegalArgumentException');const n=args.length?args[0]:this.size();let "
    "i=0;while(i<n&&!this.isEmpty()){b.add(this.getFirst());this.removeFirst();i++;}"
    "return i;}"
    "iterator():$SeqIterator{return this.listIterator();}"
    "elements():$SeqIterator{return this.iterator();}"
    "listIterator(...args:number[]):$SeqIterator{const "
    "i=args.length?args[0]:0;this.check(i,this.size()+1);return new "
    "$SeqIterator(this.t==='CopyOnWriteArrayList'?this.a.slice():this.a,i,1,this.t==='"
    "CopyOnWriteArrayList'?null:this);}"
    "descendingIterator():$SeqIterator{return new "
    "$SeqIterator(this.a,this.size()-1,-1,this);}"
    "clone():$Sequence{const b=new "
    "$Sequence(this.t,this);b.cap=this.cap;b.inc=this.inc;return b;}"
    "copyInto(dst:any[]):void{if(dst.length<this.size())throw new "
    "Error('IndexOutOfBoundsException');for(let "
    "i=0;i<this.size();i++)dst[i]=this.a[i];}"
    "toArray(...args:any[]):any[]{if(!args.length||args[0].length<this.size())return "
    "this.a.slice();const "
    "dst=args[0];this.copyInto(dst);if(dst.length>this.size())dst[this.size()]=null;"
    "return dst;}"
    "equals(b:any):boolean{if(this===b)return true;if(!this.list||!(b instanceof "
    "$Sequence)||!b.list||this.size()!==b.size())return false;for(let "
    "i=0;i<this.size();i++)if(this.a[i]!==b.a[i])return false;return true;}"
    "hashCode():number{let h=1;for(let i=0;i<this.size();i++){const s=this.a[i];let "
    "x=0;if(s!==null)for(let "
    "j=0;j<s.length;j++)x=(31*x+s.charCodeAt(j))|0;h=(31*h+x)|0;}"
    "return h;}"
    "toString():string{let s='[';for(let i=0;i<this.size();i++){if(i>0)s+=', "
    "';s+=String(this.a[i]);}"
    "return s+']';}"
    "}"
    " ";
