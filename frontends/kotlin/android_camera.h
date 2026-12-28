/* Native camera objects stay in the Android window. The portable side retains
 * the composition, lifecycle and result handlers, including analyzer policy. */
static Text arguments(Parser *);
static Text type(Parser *);
static Text named_lambda(Parser *, int, Text);

static void camera_use(Parser *p) {
  p->camera_used = p->android_context = p->map_used = p->gatt_used = 1;
}

static Text camera_type(Parser *p, Text name, Text owner) {
  static const struct {
    Text path, target;
  } bindings[] = {
      {"android.hardware.Camera", "$KCamera"},
      {"android.graphics.SurfaceTexture", "any"},
      {"android.view.TextureView", "$KTextureView"},
      {"android.nfc.NfcAdapter", "$KNfcAdapter"},
      {"androidx.camera.view.PreviewView", "$KPreviewView"},
      {"androidx.camera.lifecycle.ProcessCameraProvider", "$KProcessCameraProvider"},
      {"androidx.camera.core.CameraState", "$KCameraState"},
      {"androidx.camera.core.CameraSelector", "$KCameraSelector"},
      {"com.google.mlkit.vision.face.FaceDetector", "$KFaceDetector"},
      {"com.google.mlkit.vision.face.FaceDetection", "$KFaceDetection"},
      {NULL, NULL}};

  Text path = owner ? owner : name;
  if (!strcmp(path, "android.app.Activity")) {
    p->android_context = p->map_used = 1;
    return "$KContext";
  }
  if (!strcmp(name, "TextureView.SurfaceTextureListener") &&
      lookup(p->type_imports, "TextureView") &&
      !strcmp(lookup(p->type_imports, "TextureView"), "android.view.TextureView")) {
    camera_use(p);
    return "$KSurfaceListener";
  }
  for (int i = 0; bindings[i].path; i++) {
    if (!strcmp(path, bindings[i].path)) {
      camera_use(p);
      return bindings[i].target;
    }
  }
  return NULL;
}

static Text camera_expression(Parser *p, Text n, Text owner) {
  if (!owner) {
    return NULL;
  }
  if (!strcmp(owner, "androidx.lifecycle.Observer") && at(p, "<")) {
    Parser q = *p;
    next(&q);
    Text item = type(&q);
    if (!strcmp(item, "$KCameraState") && take(&q, ">") && at(&q, "{")) {
      *p = q;
      return named_lambda(p, 0, n);
    }
  }
  if (!strcmp(owner, "androidx.camera.mlkit.vision.MlKitAnalyzer") && at(p, "(")) {
    camera_use(p);
    Text args = arguments(p);
    return fmt(p, "new $KMlKitAnalyzer(%s,%s)", args, named_lambda(p, 0, n));
  }
  if (!strcmp(owner, "androidx.camera.view.PreviewView") && at(p, "(")) {
    camera_use(p);
    return fmt(p, "new $KPreviewView(%s)", arguments(p));
  }
  if (!at(p, ".")) {
    return NULL;
  }
  Parser q = *p;
  next(&q);
  Text result = NULL;
  if (!strcmp(owner, "android.hardware.Camera") && take(&q, "CameraInfo") &&
      take(&q, "(") && take(&q, ")")) {
    result = "({} as any)";
  }
  if (!strcmp(owner, "androidx.camera.core.Preview") ||
      !strcmp(owner, "androidx.camera.core.ImageAnalysis") ||
      !strcmp(owner, "com.google.mlkit.vision.face.FaceDetectorOptions")) {
    if (take(&q, "Builder") && take(&q, "(") && take(&q, ")")) {
      if (!strcmp(owner, "androidx.camera.core.Preview")) {
        need(&q, ".");
        need(&q, "build");
        need(&q, "(");
        need(&q, ")");
        result = "new $KPreview()";
      } else {
        result = !strcmp(owner, "androidx.camera.core.ImageAnalysis")
                     ? "new $KAnalysis()"
                     : "new $KFaceOptions()";
      }
    } else if (!strcmp(owner, "androidx.camera.core.ImageAnalysis") &&
               (take(&q, "STRATEGY_KEEP_ONLY_LATEST") ||
                take(&q, "COORDINATE_SYSTEM_ORIGINAL"))) {
      result = "0";
    } else if (!strcmp(owner, "com.google.mlkit.vision.face.FaceDetectorOptions") &&
               (take(&q, "LANDMARK_MODE_ALL") || take(&q, "CLASSIFICATION_MODE_ALL"))) {
      result = "2";
    }
  }
  if (!strcmp(owner, "androidx.camera.view.PreviewView") &&
      take(&q, "ImplementationMode") && take(&q, ".") && take(&q, "COMPATIBLE")) {
    result = "1";
  }
  if (!strcmp(owner, "java.util.concurrent.Executors") &&
      at(&q, "newSingleThreadExecutor")) {
    camera_use(p);
    return "$KExecutors";
  }
  if (!strcmp(owner, "androidx.core.content.ContextCompat") &&
      at(&q, "getMainExecutor")) {
    camera_use(p);
    return "$KContextCompat";
  }
  if (result) {
    *p = q;
    camera_use(p);
  }
  return result;
}

static Text camera_apply(Parser *p, Text x) {
  Text field = !strncmp(x, "new $KPreviewView(", 18) ? "implementationMode"
               : !strcmp(x, "new $KPreview()")       ? "setSurfaceProvider"
                                                     : NULL;
  if (!field) {
    return NULL;
  }
  Name *saved = p->locals;
  bind_name(p, &p->locals, field);
  p->locals->access = fmt(p, "$preview.%s", field);
  Text work = named_lambda(p, 0, "apply");
  p->locals = saved;
  return fmt(p, "(($preview:any)=>{(%s)();return $preview;})(%s)", work, x);
}

static const char camera_context_members[] =
    "get packageManager(){return "
    "{hasSystemFeature:(feature:string)=>$cameraCall('feature:'+feature)};}"
    "get windowManager(){return {defaultDisplay:{rotation:$cameraSurface.rotation}};}"
    "runOnUiThread(work:any){work();}";

static const char android_camera_support[] =
    "const $cameraService=$kService('camera-preview');\n"
    "function $cameraCall(request:string):any{\n"
    " const wire=$cameraService(request);\n"
    " if(!wire)throw {$exception:'IllegalStateException',message:'Camera service "
    "unavailable'};\n"
    " const value=JSON.parse(wire);\n"
    " if(value&&value.error)throw {$exception:value.error,message:request};\n"
    " return value;\n"
    "}\n"
    "class $CameraSubscription {\n"
    " token:number=$cameraCall('open');cancel:any=null;\n"
    " listen(callback:any){\n"
    "  const tick=()=>{\n"
    "   if(!this.token)return;\n"
    "   const event=$cameraCall('poll:'+this.token);\n"
    "   if(event.kind)callback(event);\n"
    "   if(this.token)this.cancel=$kSchedule(tick,25);\n"
    "  };\n"
    "  this.cancel=$kSchedule(tick,25);\n"
    " }\n"
    " close(){if(!this.token)return;if(this.cancel)this.cancel();const "
    "id=this.token;this.token=0;$cameraCall('close:'+id);}\n"
    "}\n"
    "class $KNfcAdapter {\n"
    " static current:any=null;\n"
    " static getDefaultAdapter(context:any):any{\n"
    "  if(!$cameraCall('status'))return null;\n"
    "  if(!this.current)this.current=new $KNfcAdapter();return this.current;\n"
    " }\n"
    " get isEnabled(){return $cameraCall('status')===2;}\n"
    " reader:any=null;\n"
    " enableReaderMode(activity:any,callback:any,flags:number,extras:any){\n"
    "  if(flags!==143||extras!==null)throw "
    "{$exception:'UnsupportedOperationException'};\n"
    "  this.disableReaderMode(activity);\n"
    "  const reader=new $CameraSubscription();this.reader=reader;\n"
    "  try{$cameraCall('nfc:'+reader.token);}catch(e){reader.close();throw e;}\n"
    "  reader.listen((event:any)=>{const id:number[]=[];\n"
    "   if(event.kind===1){for(let i=0;i<event.text.length;i+=2){const "
    "b=parseInt(event.text.slice(i,i+2),16);id.push(b>127?b-256:b);}}\n"
    "   callback({id});});\n"
    " }\n"
    " disableReaderMode(activity:any){if(this.reader)this.reader.close();this.reader="
    "null;}\n"
    "}\n"
    "function $cameraDispatch(work:any){$kSchedule(()=>work(),0);}\n"
    "class $KCameraExecutor {\n"
    " closed=false;\n"
    " execute(work:any){if(this.closed)throw "
    "{$exception:'RejectedExecutionException'};$cameraDispatch(()=>{if(!this.closed)"
    "work();});}\n"
    " shutdownNow(){this.closed=true;}\n"
    "}\n"
    "const $KExecutors={newSingleThreadExecutor:()=>new $KCameraExecutor()};\n"
    "const $KContextCompat={getMainExecutor:(context:any)=>new $KCameraExecutor()};\n"
    "interface $KSurfaceListener "
    "{onSurfaceTextureAvailable(texture:any,width:number,height:number):void;"
    "onSurfaceTextureDestroyed(texture:any):boolean;}\n"
    "let $cameraSurface:any=null;\n"
    "class $KCamera {\n"
    " static getNumberOfCameras(){if(!$cameraSurface)throw "
    "{$exception:'RuntimeException'};return $cameraSurface.inventory.length;}\n"
    " static "
    "getCameraInfo(index:number,info:any){const "
    "item=$cameraSurface.inventory[index];info.facing=item.facing;"
    "info.orientation=item.orientation;}\n"
    " static open(index:number){if(!$cameraSurface||index!==$cameraSurface.index)throw "
    "{$exception:'RuntimeException'};return new $KCamera($cameraSurface);}\n"
    " surface:any;parameters:any;callback:any=null;started=false;orientation:number=-1;"
    "\n"
    " constructor(surface:any){this.surface=surface;surface.camera=this;\n"
    "  "
    "this.parameters={supportedPreviewSizes:surface.sizes,supportedFocusModes:surface."
    "focusModes,\n"
    "   "
    "setPreviewSize:(w:number,h:number)=>{if(w!==surface.width||h!==surface.height)"
    "throw {$exception:'IllegalArgumentException'};}};}\n"
    " setPreviewTexture(texture:any){if(texture!==this.surface)throw "
    "{$exception:'IllegalArgumentException'};}\n"
    " setDisplayOrientation(angle:number){this.orientation=angle;}\n"
    " setPreviewCallback(callback:any){this.callback=callback;}\n"
    " startPreview(){this.started=true;}\n"
    " release(){this.started=false;this.callback=null;this.surface.camera=null;}\n"
    "}\n"
    "class $KTextureView {\n"
    " surfaceTextureListener:any=null;surface:any=null;activity:any;\n"
    " constructor(activity:any){this.activity=activity;}\n"
    " post(work:any){$cameraDispatch(work);return true;}\n"
    " receive(event:any){\n"
    "  const listener=this.surfaceTextureListener;\n"
    "  if(event.kind===2||event.kind===6){\n"
    "   if(this.surface)listener.onSurfaceTextureDestroyed(this.surface);\n"
    "   this.surface=event.kind===6?JSON.parse(event.text):null;\n"
    "   $cameraSurface=this.surface;\n"
    "   "
    "try{listener.onSurfaceTextureAvailable(this.surface,this.surface?.width,this."
    "surface?.height);}finally{$cameraSurface=null;}\n"
    "  }else if(event.kind===1){\n"
    "   const camera=this.surface?.camera;\n"
    "   if(camera&&camera.started&&camera.callback){\n"
    "    const frame:any=[];frame.$decoded=event.text;camera.callback(frame,camera);\n"
    "   }\n"
    "  }\n"
    " }\n"
    " detach(){if(this.surface)this.surfaceTextureListener.onSurfaceTextureDestroyed("
    "this.surface);this.surface=null;}\n"
    "}\n"
    "class $KPreviewView {\n"
    " implementationMode=0;session:any=null;surfaceProvider:any;binding:any=null;\n"
    " constructor(context:any){this.surfaceProvider=this;}\n"
    " receive(event:any){if(this.binding)this.binding.receive(event);}\n"
    " detach(){if(this.binding)this.binding.unbind();}\n"
    "}\n"
    "class $KPreview {\n"
    " view:any=null;\n"
    " setSurfaceProvider(view:any){this.view=view;}\n"
    "}\n"
    "class $KAnalysis {\n"
    " analyzer:any=null;strategy=-1;\n"
    " setBackpressureStrategy(strategy:number){this.strategy=strategy;return this;}\n"
    " build(){if(this.strategy!==0)throw "
    "{$exception:'UnsupportedOperationException'};return this;}\n"
    " setAnalyzer(executor:any,analyzer:any){this.analyzer=analyzer;}\n"
    " clearAnalyzer(){this.analyzer=null;}\n"
    "}\n"
    "class $KFaceOptions {\n"
    " landmarks=0;classification=0;\n"
    " setLandmarkMode(mode:number){this.landmarks=mode;return this;}\n"
    " setClassificationMode(mode:number){this.classification=mode;return this;}\n"
    " build(){return this;}\n"
    "}\n"
    "class $KFaceDetector {closed=false;close(){this.closed=true;}}\n"
    "const "
    "$KFaceDetection={getClient:(options:any)=>{if(options.landmarks!==2||options."
    "classification!==2)throw {$exception:'UnsupportedOperationException'};return new "
    "$KFaceDetector();}};\n"
    "class $KMlKitAnalyzer {\n"
    " detector:any;callback:any;\n"
    " constructor(detectors:any,coordinates:number,executor:any,callback:any){\n"
    "  if(detectors.length!==1||coordinates!==0)throw "
    "{$exception:'UnsupportedOperationException'};\n"
    "  this.detector=detectors[0];this.callback=callback;\n"
    " }\n"
    " analyze(event:any){if(this.detector.closed)return;\n"
    "  const faces:any[]=[];\n"
    "  for(let "
    "i=0;i<event.count;i++)faces.push({smilingProbability:event.probability<0?null:"
    "Math.fround(event.probability)});\n"
    "  "
    "this.callback({getValue:(detector:any)=>event.kind===4&&detector===this.detector?"
    "faces:null});\n"
    " }\n"
    "}\n"
    "type $KCameraState={error:any};\n"
    "class $KCameraLiveData<T>{\n"
    " observer:any=null;\n"
    " observe(owner:any,observer:any){this.observer=observer;}\n"
    " removeObserver(observer:any){if(this.observer===observer)this.observer=null;}\n"
    "}\n"
    "class $KProcessCameraProvider {\n"
    " view:any=null;analysis:any=null;state=new $KCameraLiveData<$KCameraState>();\n"
    " static getInstance(context:any){const provider=new "
    "$KProcessCameraProvider();return "
    "{get:()=>provider,addListener:(listener:any,executor:any)=>executor.execute("
    "listener)};}\n"
    " bindToLifecycle(owner:any,selector:any,preview:any,analysis:any){\n"
    "  if(!preview.view||selector!==0)throw {$exception:'IllegalArgumentException'};\n"
    "  this.view=preview.view;this.view.binding=this;this.analysis=analysis;\n"
    "  return {cameraInfo:{cameraState:this.state}};\n"
    " }\n"
    " receive(event:any){if(event.kind===2){if(this.state.observer)this.state.observer("
    "{error:event});}\n"
    "  else if(this.analysis?.analyzer)this.analysis.analyzer.analyze(event);}\n"
    " unbind(preview?:any,analysis?:any){if(this.view){this.view.binding=null;"
    "const "
    "token=this.view.session?.token;if(token)$cameraCall('unbind:'+token);}this.view="
    "null;this.analysis=null;}\n"
    "}\n"
    "const $KCameraSelector={DEFAULT_FRONT_CAMERA:0};\n";

static const char android_view_support[] =
    "function $androidView(scope:any,site:string,options:any){\n"
    " const entry:any=$remember(scope,site+':factory',[],()=>{\n"
    "  const view=options.factory($compositionContext(scope));\n"
    "  const session=new $CameraSubscription();\n"
    "  if(view instanceof $KPreviewView)view.session=session;\n"
    "  const mode=view instanceof $KPreviewView?3:view.barcode?2:1;\n"
    "  return {view,session,mode};\n"
    " },(old:any)=>{old.session.close();old.view.detach();if(options.onRelease)options."
    "onRelease(old.view);});\n"
    " $composeEffect(scope,site+':events',[entry],()=>{\n"
    "  entry.session.listen((event:any)=>entry.view.receive(event));\n"
    "  return ()=>entry.session.close();\n"
    " });\n"
    " if(options.update)options.update(entry.view);\n"
    " options.nativeView='CameraService/'+entry.mode+'/'+entry.session.token;\n"
    " $box(scope,site,options);\n"
    "}\n";
