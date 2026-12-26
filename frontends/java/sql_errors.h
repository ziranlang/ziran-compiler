/* JDBC distinguishes a chain of failures from the cause of each failure. */
static int sql_error_type(const char *owner) {
  if (strncmp(owner, "java.sql.", 9)) {
    return 0;
  }
  static const char *types[] = {"SQLClientInfoException",
                                "SQLDataException",
                                "SQLException",
                                "SQLFeatureNotSupportedException",
                                "SQLIntegrityConstraintViolationException",
                                "SQLInvalidAuthorizationSpecException",
                                "SQLNonTransientConnectionException",
                                "SQLNonTransientException",
                                "SQLRecoverableException",
                                "SQLSyntaxErrorException",
                                "SQLTimeoutException",
                                "SQLTransactionRollbackException",
                                "SQLTransientConnectionException",
                                "SQLTransientException",
                                "SQLWarning",
                                "BatchUpdateException",
                                "DataTruncation",
                                NULL};
  for (int i = 0; types[i]; i++) {
    if (!strcmp(types[i], owner + 9)) {
      return 1;
    }
  }
  return 0;
}

static const char sql_error_support[] =
    "class $SQLException extends $JavaThrowable{ "
    "state:any=null;code:number=0;nextError:any=null;counts:any=null;failed:any=null;"
    "detail:any[]=[]; "
    "constructor(type:string,...args:any[]){super(type,null,null);const "
    "a=args.slice();let end=a.length; "
    "if(end>0&&a[end-1] instanceof $JavaThrowable)this.cause=a[--end]; "
    "if(type==='java.sql.DataTruncation'){this.detail=a;this.state=a[2]?'01004':'22001'"
    ";this.message='Data truncation';} "
    "else{if(type==='java.sql.BatchUpdateException'&&end>0&&Array.isArray(a[end-1]))"
    "this.counts=a[--end].slice(); "
    "if(type==='java.sql.SQLClientInfoException'&&end>0)this.failed=a[--end]; "
    "if(end>0)this.message=a[0];else "
    "if(this.cause!==null)this.message=this.cause.toString();if(end>1)this.state=a[1];"
    "if(end>2)this.code=a[2];}} "
    "getSQLState():any{return this.state;}getErrorCode():number{return this.code;} "
    "getNextException():any{return this.nextError;}setNextException(n:any){let "
    "p:any=this;while(p.nextError!==null)p=p.nextError;p.nextError=n;} "
    "getNextWarning():any{const "
    "n=this.nextError;if(n!==null&&n.typeName!=='java.sql.SQLWarning'&&n.typeName!=='"
    "java.sql.DataTruncation')throw new Error('Error');return "
    "n;}setNextWarning(w:any){this.setNextException(w);} "
    "getIndex():number{return this.detail[0];}getParameter():boolean{return "
    "this.detail[1];}getRead():boolean{return "
    "this.detail[2];}getDataSize():number{return "
    "this.detail[3];}getTransferSize():number{return this.detail[4];} "
    "getFailedProperties():any{return this.failed;} "
    "getUpdateCounts():any{return "
    "this.counts===null?null:this.counts.slice();}getLargeUpdateCounts():any{return "
    "this.getUpdateCounts();} "
    "iterator():any{return new $SqlIterator(this);}} "
    "class "
    "$SqlIterator{nextError:any;cause:any=null;constructor(e:any){this.nextError=e;} "
    "hasNext():boolean{return this.nextError!==null||this.cause!==null;} "
    "next():any{if(!this.hasNext())throw new Error('NoSuchElementException');let "
    "v=this.cause;if(v===null){v=this.nextError;this.nextError=v.getNextException();}"
    "this.cause=v.getCause();return v;}} ";
