{"slices", "All", 1, SEQUENCES, "return $iter(a,true,false);"},
    {"slices", "Backward", 1, SEQUENCES, "return $iter(a,true,true);"},
    {"slices", "Values", 1, SEQUENCES, "return $iter(a,false,false);"},
    {"slices", "AppendSeq", 2, SEQUENCES, "return $extend(a,$collect(b));"},
    {"slices", "Collect", 1, SEQUENCES, "return $collected(a);"},
    {"slices", "Sorted", 1, SEQUENCES, "const s=$collected(a);$sort(s);return s;"},
    {"slices", "SortedFunc", 2, SEQUENCES,
     "const s=$collected(a);$sortBy(s,b);return s;"},
    {"slices", "SortedStableFunc", 2, SEQUENCES,
     "const s=$collected(a);$sortBy(s,b);return s;"},
    {"slices", "SortFunc", 2, SEQUENCES, "$sortBy(a,b);"},
    {"slices", "SortStableFunc", 2, SEQUENCES, "$sortBy(a,b);"},
    {"slices", "IsSortedFunc", 2, SEQUENCES,
     "for(let i=1;i<a.length;i++)if(b($read(a,i),$read(a,i-1))<0)return false;return "
     "true;"},
    {"slices", "Chunk", 2, SEQUENCES,
     "if(b<1)throw 'invalid chunk size';return "
     "{iterator:true,length:Math.ceil(a.length/"
     "b),value:(i:number)=>$part(a,i*b,Math.min(a.length,(i+1)*b),Math.min(a.length,(i+"
     "1)*b))};"},
    {"slices", "Grow", 2, SEQUENCES,
     "if(b<0)throw 'negative growth';if(a.length+b<=a.capacity)return a;const "
     "data=a.data.slice(a.start,a.start+a.capacity);return "
     "$part($array(data,a.capacity,Math.max(a.capacity*2,a.length+b),a.zero),0,a."
     "length,null);"},
    {"slices", "Insert", -1, SEQUENCES, "return $splice(a[0],a[1],a[1],a.slice(2));"},
    {"slices", "Replace", -1, SEQUENCES, "return $splice(a[0],a[1],a[2],a.slice(3));"},
    {"slices", "MaxFunc", 2, SEQUENCES, "return $best(a,b,1);"},
    {"slices", "MinFunc", 2, SEQUENCES, "return $best(a,b,-1);"},
    {"slices", "ContainsFunc", 2, SEQUENCES, "return $indexIf(a,b)>=0;"},
    {"slices", "IndexFunc", 2, SEQUENCES, "return $indexIf(a,b);"},
    {"slices", "CompareFunc", 3, SEQUENCES,
     "for(let i=0;i<Math.min(a.length,b.length);i++){const "
     "n=c($read(a,i),$read(b,i));if(n!==0)return n;}return "
     "$compare(a.length,b.length);"},
    {"slices", "EqualFunc", 3, SEQUENCES,
     "if(a.length!==b.length)return false;for(let "
     "i=0;i<a.length;i++)if(!c($read(a,i),$read(b,i)))return false;return true;"},
    {"slices", "DeleteFunc", 2, SEQUENCES,
     "let n=0;for(let i=0;i<a.length;i++){const "
     "v=$read(a,i);if(!b(v)){$store(a,n,v);n++;}}return $shorten(a,n);"},
    {"slices", "CompactFunc", 2, SEQUENCES,
     "if(!a.length)return a;let n=1;for(let i=1;i<a.length;i++){const "
     "v=$read(a,i);if(!b(v,$read(a,i-1))){$store(a,n,v);n++;}}return $shorten(a,n);"},
    {"slices", "BinarySearchFunc", 3, SEQUENCES,
     "const i=$lowerBound(a.length,(j:number)=>c($read(a,j),b)>=0);return "
     "[i,i<a.length&&c($read(a,i),b)===0];"},
    {"sort", "Search", 2, SEQUENCES, "return $lowerBound(a,b);"},
    {"sort", "Find", 2, SEQUENCES,
     "const i=$lowerBound(a,(j:number)=>b(j)<=0);return [i,i<a&&b(i)===0];"},
    {"sort", "Slice", 2, SEQUENCES, "$indexSort(a,b);"},
    {"sort", "SliceStable", 2, SEQUENCES, "$indexSort(a,b);"},
    {"sort", "SliceIsSorted", 2, SEQUENCES, "return $ordered(a,b);"},
    {"sort", "Sort", 1, SEQUENCES,
     "$indexSort(a,(i:number,j:number)=>a.$go_Less(i,j));"},
    {"sort", "Stable", 1, SEQUENCES,
     "$indexSort(a,(i:number,j:number)=>a.$go_Less(i,j));"},
    {"sort", "IsSorted", 1, SEQUENCES,
     "return $ordered(a,(i:number,j:number)=>a.$go_Less(i,j));"},
    {"sort", "Reverse", 1, SEQUENCES,
     "return "
     "{length:a.length,$go_Len:()=>a.length,$go_Less:(i:number,j:number)=>a.$go_Less(j,"
     "i),$go_Swap:(i:number,j:number)=>a.$go_Swap(i,j)};"},
