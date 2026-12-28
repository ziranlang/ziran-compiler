#include <stdlib.h>

static void room_database_annotation(Parser *p) {
  need(p, "(");
  need(p, "entities");
  need(p, "=");
  need(p, "[");
  Text tables = "";
  Name *seen = NULL;
  do {
    Text entity = name(p);
    room_identifier(p, entity);
    if (has(seen, entity)) {
      source_error(p->src, p->start, "duplicate Room entity %s", entity);
    }
    bind_name(p, &seen, entity);
    need(p, ":");
    need(p, ":");
    need(p, "class");
    tables = fmt(p, "%s%s%s.$roomCreate", tables, *tables ? "," : "", entity);
  } while (take(p, ",") && !at(p, "]"));
  need(p, "]");
  need(p, ",");
  need(p, "version");
  need(p, "=");
  Text version = next(p);
  if (!*version || strlen(version) > 9 || *version == '0' ||
      version[strspn(version, "0123456789")]) {
    source_error(p->src, p->start, "expected positive Room version");
  }
  int number = atoi(version);
  if (number > 1) {
    need(p, ",");
    need(p, "autoMigrations");
    need(p, "=");
    need(p, "[");
    for (int i = 1; i < number; i++) {
      if (i > 1) {
        need(p, ",");
      }
      if (!room_symbol(p, name(p), "AutoMigration")) {
        source_error(p->src, p->start, "expected Room AutoMigration");
      }
      need(p, "(");
      need(p, "from");
      need(p, "=");
      need(p, fmt(p, "%d", i));
      need(p, ",");
      need(p, "to");
      need(p, "=");
      need(p, fmt(p, "%d", i + 1));
      need(p, ")");
    }
    take(p, ",");
    need(p, "]");
  }
  take(p, ",");
  need(p, ")");
  need(p, "abstract");
  if (!at(p, "class")) {
    source_error(p->src, p->start, "expected abstract Room database class");
  }
  p->room_tables = tables;
  p->room_version = number;
}

static Text room_database(Parser *p) {
  Text owner = name(p), methods = "", tables = p->room_tables;
  p->room_tables = NULL;
  need(p, ":");
  if (!room_symbol(p, name(p), "RoomDatabase")) {
    source_error(p->src, p->start, "expected RoomDatabase");
  }
  need(p, "(");
  need(p, ")");
  need(p, "{");
  while (!take(p, "}")) {
    need(p, "abstract");
    need(p, "fun");
    Text method = name(p);
    need(p, "(");
    need(p, ")");
    need(p, ":");
    Text dao = name(p);
    bind_name(p, &p->properties, fmt(p, "%s.%s", owner, method));
    p->properties->declared_type = dao;
    methods = fmt(p,
                  "%s$dao_%s:any=null;%s(){if(this.$dao_%s===null)this.$dao_%s=new "
                  "%s(this.$db);return this.$dao_%s;}",
                  methods, method, method, method, method, dao, method);
    take(p, ";");
  }
  p->room_open = 1;
  bind_name(p, &p->references, fmt(p, "zxRoomSchema_%s", owner));
  return fmt(
      p,
      "class %s{$db:any;static $open(context:any,name:string){"
      "if(!name||name.includes('/')||name==='.'||name==='..')throw new Error('Invalid "
      "database name');"
      "const "
      "file=context.getDatabasePath(name);if(!file.parent||file.name!==name)throw new "
      "Error('Invalid database path');"
      "const db=$roomOpenAt(file.parent,name,{create:true});try{return new "
      "%s(db);}catch(e){db.close();throw e;}}"
      "constructor(db:any){this.$db=db;const schema=JSON.parse(zxRoomSchema_%s);const "
      "tables=[%s];const version=%d;"
      "if(schema.versions.length!==version||schema.create.length!==tables.length)throw "
      "new Error('Room schema mismatch');"
      "for(let i=0;i<tables.length;i++)if(tables[i]!==schema.create[i])throw new "
      "Error('Room entity mismatch');"
      "db.exec('BEGIN IMMEDIATE');"
      "try{"
      "const current=db.query('PRAGMA user_version',[])[0].user_version;"
      "if(current<0||current>version)throw new Error('Unsupported Room version');"
      "if(current===0){"
      "if(db.query(\"SELECT name FROM sqlite_master WHERE type='table' AND name NOT IN "
      "('android_metadata','sqlite_sequence')\",[]).length)throw new "
      "Error('Unversioned Room database');"
      "for(const sql of tables)db.exec(sql);"
      "}else{"
      "const rows=db.query('SELECT identity_hash FROM room_master_table WHERE "
      "id=42',[]);"
      "if(rows.length!==1||rows[0].identity_hash!==schema.versions[current-1].identity)"
      "throw new Error('Room identity mismatch');"
      "for(let i=current;i<version;i++)for(const sql of "
      "schema.versions[i].upgrade)db.exec(sql);"
      "}"
      "for(const table of schema.tables){"
      "const actual=db.query('PRAGMA table_info(`'+table.name+'`)',[]);"
      "if(actual.length!==table.columns.length)throw new Error('Room column count "
      "mismatch');"
      "for(let i=0;i<actual.length;i++){"
      "const a=actual[i],e=table.columns[i];"
      "if(a.name!==e[0]||a.type!==e[1]||a.notnull!==e[2]||a.dflt_value!==e[3]||a.pk!=="
      "e[4])throw new Error('Room column mismatch');"
      "}"
      "}"
      "if(current!==version){"
      "for(const sql of schema.setup)db.exec(sql);"
      "db.exec('PRAGMA user_version='+version);"
      "}"
      "db.exec('COMMIT');"
      "}catch(e){if(!db.autocommit())db.exec('ROLLBACK');throw e;}"
      "}close(){this.$db.close();}%s}",
      owner, owner, owner, tables, p->room_version, methods);
}
