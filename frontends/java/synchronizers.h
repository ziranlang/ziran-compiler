/* Synchronization shares the cooperative Java thread scheduler. Reentrant
 * write locks and each reader track the actual current thread identity. */
static const char *sync_type(const char *owner) {
  if (strncmp(owner, "java.util.concurrent.", 21)) {
    return NULL;
  }
  const char *name = owner + 21;
  if (!strcmp(name, "Semaphore")) {
    return "$Permits";
  }
  if (!strcmp(name, "CountDownLatch")) {
    return "$Countdown";
  }
  if (!strcmp(name, "Phaser")) {
    return "$Phase";
  }
  if (!strcmp(name, "locks.Condition")) {
    return "$JavaCondition";
  }
  if (!strcmp(name, "locks.ReentrantLock") ||
      !strcmp(name, "locks.ReentrantReadWriteLock") ||
      !strcmp(name, "locks.ReadWriteLock") || !strcmp(name, "locks.Lock")) {
    return "$JavaLock";
  }
  return NULL;
}

static const char synchronizer_support[] =
    "function $checkInterrupted():void{if($interrupted())throw new "
    "Error('InterruptedException');} "
    "class $JavaCondition{ "
    "lockRef:$JavaLock;waiters:any[]=[];constructor(l:$JavaLock){this.lockRef=l;} "
    "signal():void{this.lockRef.owned();if(this.waiters.length)this.waiters.shift();} "
    "signalAll():void{this.lockRef.owned();this.waiters=[];}} "
    "class $JavaLock{ "
    "fair:boolean;state:any;read:boolean;reader:any=null;writer:any=null;owner:any="
    "null;holds:number=0;reads:any[]=[];queue:any[]=[]; "
    "constructor(fair:boolean=false,root:any=null,read:boolean=false){this.fair=fair;"
    "this.state=root===null?this:root;this.read=read;} "
    "readLock():any{if(this.reader===null)this.reader=new "
    "$JavaLock(this.fair,this,true);return this.reader;} "
    "writeLock():any{if(this.writer===null)this.writer=new "
    "$JavaLock(this.fair,this,false);return this.writer;} "
    "isFair():boolean{return this.fair;}getQueueLength():number{return "
    "this.state.queue.length;} "
    "hasQueuedThreads():boolean{return "
    "this.getQueueLength()>0;}hasQueuedThread(t:any):boolean{if(t===null)throw new "
    "Error('NullPointerException');return this.state.queue.indexOf(t)>=0;} "
    "getHoldCount():number{return "
    "this.state.owner===$current?this.state.holds:0;}isHeldByCurrentThread():boolean{"
    "return this.getHoldCount()>0;}isLocked():boolean{return this.state.holds>0;} "
    "getWriteHoldCount():number{return "
    "this.getHoldCount();}isWriteLocked():boolean{return "
    "this.isLocked();}isWriteLockedByCurrentThread():boolean{return "
    "this.isHeldByCurrentThread();} "
    "getReadLockCount():number{return "
    "this.state.reads.length;}getReadHoldCount():number{let n=0;for(let "
    "i=0;i<this.state.reads.length;i++)if(this.state.reads[i]===$current)n++;return "
    "n;} "
    "tryLock(...args:any[]):boolean{if(args.length)$checkInterrupted();const "
    "s=this.state;if(s.owner!==null&&s.owner!==$current)return "
    "false;if(this.read){s.reads.push($current);return "
    "true;}if(s.reads.length>0&&s.owner!==$current)return "
    "false;s.owner=$current;s.holds++;return true;} "
    "acquire(interruptible:boolean):void{if(interruptible)$checkInterrupted();if(this."
    "tryLock())return;const "
    "q=this.state.queue;q.push($current);try{do{$schedule();if(interruptible)$"
    "checkInterrupted();}while(!this.tryLock());}finally{q.splice(q.indexOf($current),"
    "1);}} "
    "lock():void{this.acquire(false);}lockInterruptibly():void{this.acquire(true);} "
    "owned():void{if(!this.isHeldByCurrentThread())throw new "
    "Error('IllegalMonitorStateException');} "
    "unlock():void{const s=this.state;if(this.read){const "
    "i=s.reads.indexOf($current);if(i<0)throw new "
    "Error('IllegalMonitorStateException');s.reads.splice(i,1);}else{this.owned();s."
    "holds--;if(s.holds===0)s.owner=null;}} "
    "newCondition():$JavaCondition{if(this.read)throw new "
    "Error('UnsupportedOperationException');return new $JavaCondition(this);} "
    "getWaitQueueLength(c:$JavaCondition):number{if(c===null)throw new "
    "Error('NullPointerException');if(c.lockRef.state!==this.state)throw new "
    "Error('IllegalArgumentException');this.owned();return c.waiters.length;} "
    "hasWaiters(c:$JavaCondition):boolean{return this.getWaitQueueLength(c)>0;}} "
    "class $Permits{ "
    "n:number;fair:boolean;waiting:number=0;constructor(n:number,fair:boolean=false){"
    "this.n=n;this.fair=fair;} "
    "getQueueLength():number{return this.waiting;}hasQueuedThreads():boolean{return "
    "this.waiting>0;}isFair():boolean{return this.fair;} "
    "availablePermits():number{return this.n;}drainPermits():number{const "
    "before=this.n;this.n=0;return before;} "
    "tryAcquire(...args:any[]):boolean{const "
    "n=args.length===1||args.length===3?args[0]:1;if(n<0)throw new "
    "Error('IllegalArgumentException');if(args.length>1)$checkInterrupted();if(n>this."
    "n)return false;this.n-=n;return true;} "
    "waitFor(n:number,interruptible:boolean):void{if(interruptible)$checkInterrupted();"
    "if(this.tryAcquire(n))return;this.waiting++;try{do{$schedule();if(interruptible)$"
    "checkInterrupted();}while(!this.tryAcquire(n));}finally{this.waiting--;}} "
    "acquire(n:number=1):void{this.waitFor(n,true);}acquireUninterruptibly(n:number=1):"
    "void{this.waitFor(n,false);}release(n:number=1):void{if(n<0)throw new "
    "Error('IllegalArgumentException');if(n+this.n>2147483647)throw new Error('Maximum "
    "permit count exceeded');this.n+=n;}} "
    "class $Countdown{n:number;constructor(n:number){if(n<0)throw new "
    "Error('IllegalArgumentException');this.n=n;}countDown():void{if(this.n>0)this.n--;"
    "}getCount():number{return this.n;} "
    "await(...a:any[]):boolean{$checkInterrupted();if(a.length&&a[0]<=0)return "
    "this.n===0;while(this.n>0){$schedule();$checkInterrupted();}return true;}} "
    "class $Phase{ "
    "parent:any=null;root:any;parties:number=0;left:number=0;phase:number=0;"
    "constructor(...args:any[]){this.root=this;let n=0;if(args.length){if(typeof "
    "args[0]==='number')n=args[0];else{this.parent=args[0];if(this.parent!==null)this."
    "root=this.parent.root;if(args.length>1)n=args[1];}}if(n<0||n>65535)throw new "
    "Error('IllegalArgumentException');this.phase=this.root.phase;this.bulkRegister(n);"
    "} "
    "getRoot():any{return this.root;}getParent():any{return "
    "this.parent;}getPhase():number{return "
    "this.root.phase;}isTerminated():boolean{return "
    "this.getPhase()<0;}forceTermination():void{this.root.phase=this.root.phase|(-"
    "2147483648);} "
    "refresh():void{if(this.phase!==this.root.phase){this.phase=this.root.phase;if("
    "this.phase>=0)this.left=this.parties;}} "
    "getRegisteredParties():number{return "
    "this.parties;}getUnarrivedParties():number{this.refresh();return "
    "this.left;}getArrivedParties():number{return "
    "this.parties-this.getUnarrivedParties();} "
    "bulkRegister(n:number):number{if(n<0)throw new "
    "Error('IllegalArgumentException');this.refresh();if(this.isTerminated()||!n)"
    "return this.phase;if(this.parties+n>65535)throw new "
    "Error('IllegalStateException');if(this.parent!==null&&!this.parties)this.parent."
    "register();this.left+=n;this.parties+=n;return "
    "this.phase;}register():number{return this.bulkRegister(1);} "
    "advance(drop:boolean):number{this.refresh();const p=this.phase;if(p<0)return "
    "p;if(this.left===0)throw new "
    "Error('IllegalStateException');this.left--;if(drop)this.parties--;if(this.left==="
    "0){if(this.parent!==null)this.parent.advance(this.parties===0);else{this.phase=(p+"
    "1)&2147483647;this.left=this.parties;if(this.parties===0)this.forceTermination();}"
    "}return p;} "
    "arrive():number{return this.advance(false);}arriveAndDeregister():number{return "
    "this.advance(true);}arriveAndAwaitAdvance():number{return "
    "this.awaitAdvance(this.arrive());} "
    "awaitAdvance(p:number):number{if(p<0)return "
    "p;while(p===this.root.phase)$schedule();return this.root.phase;} "
    "awaitAdvanceInterruptibly(p:number,...args:any[]):number{if(p<0)return "
    "p;while(p===this.root.phase){$checkInterrupted();if(args.length&&args[0]<=0)throw "
    "new Error('TimeoutException');$schedule();}return this.root.phase;}} ";
