{"fmt", "Print", -1, STDIO, "return $stdout.$go_Write($bytes($sprint(a,false)));"},
    {"fmt", "Printf", -1, STDIO, "return $stdout.$go_Write($bytes($sprintf(a,[])));"},
    {"fmt", "FormatString", 2, BYTES,
     "let s='%';for(const ch of ' +-#0')if(a.$go_Flag(ch.charCodeAt(0)))s+=ch;const "
     "w=a.$go_Width();const "
     "p=a.$go_Precision();if(w[1])s+=String(w[0]);if(p[1])s+='.'+p[0];return "
     "s+$string(b);"},
    {"fmt", "Sscan", -1, SCAN,
     "return $scan($reader($bytes(a[0])),null,false,a.slice(1));"},
    {"fmt", "Sscanf", -1, SCAN,
     "return $scan($reader($bytes(a[0])),a[1],false,a.slice(2));"},
    {"fmt", "Sscanln", -1, SCAN,
     "return $scan($reader($bytes(a[0])),null,true,a.slice(1));"},
    {"fmt", "Fscan", -1, SCAN, "return $scan(a[0],null,false,a.slice(1));"},
    {"fmt", "Fscanf", -1, SCAN, "return $scan(a[0],a[1],false,a.slice(2));"},
    {"fmt", "Fscanln", -1, SCAN, "return $scan(a[0],null,true,a.slice(1));"},
    {"fmt", "Scan", -1, SCAN, "return $scan($stdin,null,false,a.slice(0));"},
    {"fmt", "Scanf", -1, SCAN, "return $scan($stdin,a[0],false,a.slice(1));"},
    {"fmt", "Scanln", -1, SCAN, "return $scan($stdin,null,true,a.slice(0));"},
