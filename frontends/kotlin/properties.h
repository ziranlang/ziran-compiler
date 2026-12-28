/* Evaluate the delegate once. Each access passes the owning instance (null
 * for a local) and the same property metadata to the Kotlin operators. */
static Text delegated_member(Parser *p, Text *init, Text n, Text t, Numeric kind,
                             int mutable) {
  Text delegate = expr(p, 0);
  bind_name(p, &p->fields, n);
  p->fields->numeric = kind;
  *init = fmt(p, "%sthis.$delegate_%s=%s;this.$property_%s={name:\"%s\"};", *init, n,
              delegate, n, n);
  Text setter =
      mutable
          ? fmt(p,
                "set %s($v:%s){this.$delegate_%s.setValue(this,this.$property_%s,$v);}",
                n, t, n, n)
          : "";
  return fmt(p,
             "$delegate_%s:any;$property_%s:any;get %s():%s{return "
             "this.$delegate_%s.getValue(this,this.$property_%s);}%s",
             n, n, n, t, n, n, setter);
}

static Text delegated_local(Parser *p, Text n, Numeric kind, int immutable) {
  Text delegate = expr(p, 0);
  bind_name(p, &p->locals, n);
  p->locals->numeric = kind ? kind : held_number(p, delegate);
  p->locals->access = fmt(p, "$local%u.value", p->serial);
  carry_element(p, delegate, p->locals->access);
  if (collection_expression(p->map_states, delegate)) {
    collection_result(p, &p->map_expressions, p->locals->access);
  }
  p->local_delegates = 1;
  return fmt(p, "const $local%u=new $%sDelegate%u(%s,{name:\"%s\"});", p->serial++,
             immutable ? "Read" : "Write", p->file_id, delegate, n);
}

static Text delegate_classes(Parser *p) {
  return fmt(p,
             "class "
             "$ReadDelegate%u{d:any;prop:any;constructor(d:any,prop:any){this.d=d;this."
             "prop=prop;}"
             "get value():any{return this.d.getValue(null,this.prop);}}"
             "class "
             "$WriteDelegate%u{d:any;prop:any;constructor(d:any,prop:any){this.d=d;"
             "this.prop=prop;}"
             "get value():any{return this.d.getValue(null,this.prop);}"
             "set value(v:any){this.d.setValue(null,this.prop,v);}}",
             p->file_id, p->file_id);
}
