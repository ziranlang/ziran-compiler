/* Keep all live prefix lengths. Each term consumes the preceding frontier,
 * avoiding recursive wildcard backtracking and validating even dead branches. */
static void path_helpers(Parser *p) {
  emit(
      p,
      "function $match(pattern:string,name:string):any{const p:string[]=[];const "
      "s:string[]=[];for(const ch of pattern)p.push(ch);for(const ch of "
      "name)s.push(ch);const bad=[false,$error('syntax error in pattern',[])];let "
      "live:boolean[]=[true];let i=0;while(i<p.length){let t=p[i++];let "
      "star=t==='*';let single=t==='?';const ranges:any[]=[];let "
      "neg=false;if(t==='['){if(p[i]==='^'){neg=true;i++;}while(i<p.length&&p[i]!==']')"
      "{if(p[i]==='-')return bad;if(p[i]==='\\\\')i++;if(i>=p.length)return bad;const "
      "lo=p[i++];let hi=lo;if(p[i]==='-'){i++;if(p[i]===']'||p[i]==='-')return "
      "bad;if(p[i]==='\\\\')i++;if(i>=p.length)return "
      "bad;hi=p[i++];}ranges.push([lo,hi]);}if(i>=p.length||!ranges.length)return "
      "bad;i++;}else if(t==='\\\\'){if(i===p.length)return bad;t=p[i++];}const "
      "next:boolean[]=[star&&live[0]];for(let j=0;j<s.length;j++){const "
      "c=s[j];if(star){next.push(!!live[j+1]||(next[j]&&c!=='/'));continue;}let "
      "yes=single?c!=='/':c===t;if(ranges.length){yes=false;for(let "
      "k=0;k<ranges.length;k++){const "
      "pair=ranges[k];if(c>=pair[0]&&c<=pair[1])yes=true;}if(neg)yes=!yes;}next.push(!!"
      "live[j]&&yes);}live=next;}return [!!live[s.length],{nilFlag:true}];}"
      "function $relative(base:string,target:string):any{const b=$clean(base);const "
      "t=$clean(target);if(b===t)return ['.',{nilFlag:true}];const "
      "fail=['',$error('Rel: can\\'t make '+target+' relative to "
      "'+base,[])];if(b.startsWith('/')!==t.startsWith('/'))return fail;const "
      "left=b==='.'||b==='/'?[]:b.split('/');const "
      "right=t==='.'||t==='/'?[]:t.split('/');if(b.startsWith('/"
      "')){left.shift();right.shift();}let "
      "i=0;while(i<left.length&&i<right.length&&left[i]===right[i])i++;if(left[i]==='.."
      "')return fail;const parts:string[]=[];for(let "
      "j=i;j<left.length;j++)parts.push('..');for(let "
      "j=i;j<right.length;j++)parts.push(right[j]);return "
      "[parts.join('/'),{nilFlag:true}];}");
}
