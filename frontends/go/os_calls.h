{"os", "Getpid", 0, OS_INFO, "return $idField(0,1);"},
    {"os", "Getppid", 0, OS_INFO, "return $idField(0,2);"},
    {"os", "Getuid", 0, OS_INFO, "return $idField(1,1);"},
    {"os", "Geteuid", 0, OS_INFO, "return $idField(1,2);"},
    {"os", "Getgid", 0, OS_INFO, "return $idField(2,1);"},
    {"os", "Getegid", 0, OS_INFO, "return $idField(2,2);"},
    {"os", "Getgroups", 0, OS_INFO,
     "const r=$system.identity(5);return "
     "r[0]?[$nil($array([],0,0,0)),$error('getgroups "
     "failed',[])]:[$array(r.slice(1),null,null,0),$none()];"},
    {"os", "Getpagesize", 0, OS_INFO, "return $system.pageSize();"},
    {"os", "Getwd", 0, OS_INFO, "return $fact('cwd');"},
    {"os", "Executable", 0, OS_INFO, "return $fact('execPath');"},
    {"os", "Hostname", 0, OS_INFO, "return $fact('hostname');"},
    {"os", "Getenv", 1, OS_INFO, "return $envValue(a);"},
    {"os", "LookupEnv", 1, OS_INFO, "return $lookup($environment(),a);"},
    {"os", "Expand", 2, OS_INFO, "return $expandEnv(a,b);"},
    {"os", "ExpandEnv", 1, OS_INFO, "return $expandEnv(a,$envValue);"},
    {"os", "Clearenv", 0, OS_INFO, "$envMap=$dict([],'',0);"},
    {"os", "Environ", 0, OS_INFO,
     "const m=$environment();const out:any[]=[];for(let "
     "i=0;i<m.length;i++)out.push(m.keysList[i]+'='+m.data[i]);return "
     "$array(out,null,null,'');"},
    {"os", "Setenv", 2, OS_INFO,
     "if(!a||a.includes('=')||a.includes(String.fromCharCode(0))||b.includes(String."
     "fromCharCode(0)))return $error('setenv: invalid "
     "argument',[]);$store($environment(),a,b);return $none();"},
    {"os", "Unsetenv", 1, OS_INFO,
     "if(a.includes(String.fromCharCode(0)))return $error('unsetenv: invalid "
     "argument',[]);$remove($environment(),a);return $none();"},
    {"os", "TempDir", 0, OS_INFO, "return $envValue('TMPDIR')||'/tmp';"},
    {"os", "UserHomeDir", 0, OS_INFO, "return $userDir('','');"},
    {"os", "UserCacheDir", 0, OS_INFO, "return $userDir('XDG_CACHE_HOME','/.cache');"},
    {"os", "UserConfigDir", 0, OS_INFO,
     "return $userDir('XDG_CONFIG_HOME','/.config');"},
    {"os", "IsPathSeparator", 1, OS_INFO, "return a===47;"},
    {"path/filepath", "Abs", 1, OS_INFO,
     "if(a.startsWith('/'))return [$clean(a),$none()];const w=$fact('cwd');return "
     "w[1].nilFlag?[$clean(w[0]+'/'+a),$none()]:w;"},
