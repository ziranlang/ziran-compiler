static Text android_application_support(Parser *p) {
  if (p->android_application && !*p->android_application) {
    source_error(p->src, p->start, "ambiguous Android Application for components");
  }
  return fmt(p,
             "let $kReceiverApp:any=null;\n"
             "export function AndroidApplicationService(name:string):string{\n"
             "  if($kReceiverApp||name!=='%s')return 'error';\n"
             "  $kReceiverApp=new %s();\n"
             "  $kReceiverApp.onCreate();\n"
             "  return 'ready';\n"
             "}\n",
             p->android_application_name ? p->android_application_name
                                         : "android.app.Application",
             p->android_application ? p->android_application : "$KApplication");
}

/* Each Android delivery constructs a new receiver. Its Application and pending
 * result registry live for the lifetime of the packaged image. */
static Text android_receiver_support(Parser *p) {
  Text cases = "";
  for (Binding *b = p->android_receivers; b; b = b->next) {
    cases = fmt(p, "%sif(name==='%s')receiver=new %s();\n", cases, b->name, b->value);
  }
  return fmt(
      p,
      "let $kDeliveryId=0;\n"
      "const $kPending:any=Object.create(null);\n"
      "class $KBroadcastReceiver {\n"
      "  $token:string='';\n"
      "  goAsync(){\n"
      "    if(this.$token)throw new Error('Broadcast result already taken');\n"
      "    const id=String(++$kDeliveryId);\n"
      "    this.$token=id;\n"
      "    $kPending[id]=true;\n"
      "    let finished=false;\n"
      "    return {finish:()=>{if(finished)throw new Error('Broadcast result already "
      "finished');finished=true;delete $kPending[id];}};\n"
      "  }\n"
      "}\n"
      "export function AndroidBroadcastResultService(request:string):string{\n"
      "  const id=request.substring(request.indexOf(':')+1);\n"
      "  if(request.startsWith('expire:'))delete $kPending[id];\n"
      "  return $kPending[id]?'pending':'done';\n"
      "}\n"
      "export function AndroidBroadcastServiceFrame():boolean{return "
      "Object.keys($kPending).length>0;}\n"
      "export function AndroidBroadcastService(request:string):string{\n"
      "  if(!$kReceiverApp){%s}\n"
      "  const wire=JSON.parse(request);\n"
      "  const name=wire.component.className;\n"
      "  let receiver:any=null;\n"
      "%s"
      "  if(!receiver)throw new Error('No Android receiver for '+name);\n"
      "  const intent=new $KIntent(wire.action===undefined?null:wire.action);\n"
      "  intent.component=wire.component;\n"
      "  intent.packageName=wire.packageName===undefined?null:wire.packageName;\n"
      "  intent.extras=wire.extras;if(typeof "
      "wire.data==='string')intent.data=$AndroidUri.parse(wire.data);\n"
      "  receiver.onReceive($kReceiverApp,intent);\n"
      "  return $kPending[receiver.$token]?'pending:'+receiver.$token:'done';\n"
      "}\n",
      p->android_application ? "throw new Error('Android Application has not started');"
                             : "AndroidApplicationService('android.app.Application');",
      cases);
}
