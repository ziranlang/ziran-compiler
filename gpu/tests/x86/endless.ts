// Calls that nest without an end.
function down(n: any): any { return down({ n }) + 1; }
try { down(0); } catch (error: any) { console.log(error.name); }
down(0);
