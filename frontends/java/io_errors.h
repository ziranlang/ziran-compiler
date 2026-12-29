/* Classes sharing a message contract still carry their exact binary name.
 * Constructor arities are checked before emitting the call. */
typedef struct {
  const char *name, *family, *arities;
} IoErrorType;

static const IoErrorType *io_error_type(const char *name) {
  static const IoErrorType types[] = {
      {"java.io.InterruptedIOException", "message", "01"},
      {"java.io.InvalidClassException", "class", "123"},
      {"java.io.UncheckedIOException", "wrapped", "12"},
      {"java.io.WriteAbortedException", "aborted", "2"},
      {"java.net.SocketTimeoutException", "message", "01"},
      {"java.net.HttpRetryException", "retry", "23"},
      {"java.net.URISyntaxException", "syntax", "23"},
      {"java.nio.charset.CoderMalfunctionError", "coder", "1"},
      {"java.nio.charset.IllegalCharsetNameException", "message", "1"},
      {"java.nio.charset.UnsupportedCharsetException", "message", "1"},
      {"java.nio.charset.MalformedInputException", "length", "1"},
      {"java.nio.charset.UnmappableCharacterException", "length", "1"},
      {"java.nio.file.InvalidPathException", "syntax", "23"},
      {"java.nio.file.DirectoryIteratorException", "wrapped", "1"},
      {"java.nio.file.FileSystemException", "file", "13"},
      {"java.nio.file.AccessDeniedException", "file", "13"},
      {"java.nio.file.AtomicMoveNotSupportedException", "file", "3"},
      {"java.nio.file.DirectoryNotEmptyException", "file", "1"},
      {"java.nio.file.FileAlreadyExistsException", "file", "13"},
      {"java.nio.file.FileSystemLoopException", "file", "1"},
      {"java.nio.file.NoSuchFileException", "file", "13"},
      {"java.nio.file.NotDirectoryException", "file", "1"},
      {"java.nio.file.NotLinkException", "file", "13"},
      {"java.nio.file.attribute.UserPrincipalNotFoundException", "principal", "1"},
      {"java.rmi.AccessException", "remote", "12"},
      {"java.rmi.ConnectException", "remote", "12"},
      {"java.rmi.ConnectIOException", "remote", "12"},
      {"java.rmi.MarshalException", "remote", "12"},
      {"java.rmi.NoSuchObjectException", "remote", "1"},
      {"java.rmi.RemoteException", "remote", "012"},
      {"java.rmi.RMISecurityException", "message", "12"},
      {"java.rmi.ServerError", "remote", "2"},
      {"java.rmi.ServerException", "remote", "12"},
      {"java.rmi.ServerRuntimeException", "remote", "2"},
      {"java.rmi.StubNotFoundException", "remote", "12"},
      {"java.rmi.UnexpectedException", "remote", "12"},
      {"java.rmi.UnknownHostException", "remote", "12"},
      {"java.rmi.UnmarshalException", "remote", "12"},
      {"java.rmi.server.ExportException", "remote", "12"},
      {"java.rmi.server.ServerCloneException", "remote", "12"},
      {"java.rmi.server.SkeletonMismatchException", "remote", "1"},
      {"java.rmi.server.SkeletonNotFoundException", "remote", "12"},
      {"java.rmi.server.SocketSecurityException", "remote", "12"},
      {"javax.management.remote.JMXProviderException", "chained", "012"},
      {"javax.management.remote.JMXServerErrorException", "chained", "2"}};
  if (strncmp(name, "java", 4) ||
      (!strstr(name, "Exception") && !strstr(name, "Error"))) {
    return NULL;
  }
  for (size_t i = 0; i < sizeof types / sizeof *types; i++) {
    if (!strcmp(name, types[i].name)) {
      return &types[i];
    }
  }
  return NULL;
}

static const char io_error_support[] =
    "class $IoError extends $JavaThrowable {"
    "family:string;args:any[];bytesTransferred:number=0;detail:any=null;classname:any="
    "null;"
    "constructor(name:string,f:string,...a:any[]){super(name,null,null);"
    "this.args=a;this.family=f;const n=a.length;const x=n?a[0]:null;"
    "const y=n>1?a[1]:null;const z=n>2?a[2]:null;"
    "if(f==='file'){this.message=z;}"
    "else if(f==='syntax'){if(x===null||y===null)throw new "
    "Error('NullPointerException');"
    "if(n===3&&z< -1)throw new Error('IllegalArgumentException');this.message=y;}"
    "else if(f==='length')this.message='Input length = '+x;"
    "else if(f==='wrapped'||f==='coder'){const c=a[n-1];"
    "if(f==='wrapped'&&c===null)throw new Error('NullPointerException');"
    "this.cause=c;this.message=n===2?x:c===null?null:c.toString();}"
    "else if(f==='class'){const named=n===3||(n===2&&typeof y==='string');"
    "this.classname=named?x:null;this.message=named?y:x;this.cause=named?z:y;}"
    "else if(f==='remote'||f==='aborted'){this.detail=y;this.message=x;}"
    "else if(f==='chained'){this.message=x;this.cause=y;}"
    "else if(f==='message'||f==='retry')this.message=x;}"
    "matches(t:string):boolean{const type=this.typeName;"
    "if(t===type)return true;"
    "if(t==='java.nio.file.FileSystemException')return this.family==='file';"
    "if(t==='java.io.InterruptedIOException')return "
    "type==='java.net.SocketTimeoutException';"
    "if(t==='java.rmi.RemoteException')return "
    "this.family==='remote'&&type!=='java.rmi.server.ServerCloneException';"
    "if(t==='java.rmi.server.ExportException')return "
    "type==='java.rmi.server.SocketSecurityException';"
    "return false;}"
    "getCause():any{return "
    "this.family==='remote'||this.family==='aborted'?this.detail:this.cause;}"
    "getMessage():any{const m=this.message;const f=this.family;"
    "if(f==='class'&&this.classname!==null)return this.classname+'; '+m;"
    "if((f==='remote'||f==='aborted')&&this.detail!==null)"
    "return String(m)+(f==='remote'?'; nested exception is: \\n\\t':'; "
    "')+this.detail.toString();"
    "if(f==='file'){const a=this.getFile();const b=this.getOtherFile();"
    "if(a===null&&b===null)return m;return (a===null?'':a)+(b===null?'':' -> "
    "'+b)+(m===null?'':': '+m);}"
    "if(f==='syntax'){const i=this.getIndex();return m+(i<0?'':' at index '+i)+': "
    "'+this.getInput();}"
    "return m;}"
    "getInput():string{return this.args[0];}getIndex():number{return "
    "this.args.length===3?this.args[2]:-1;}"
    "getFile():any{return this.args[0];}getOtherFile():any{return "
    "this.args.length===3?this.args[1]:null;}"
    "getReason():any{return this.message;}getLocation():any{return "
    "this.args.length===3?this.args[2]:null;}"
    "responseCode():number{return this.args[1];}getInputLength():number{return "
    "this.args[0];}"
    "getCharsetName():string{return this.args[0];}getName():string{return "
    "this.args[0];}"
    "}";
