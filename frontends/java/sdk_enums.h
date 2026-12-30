/* Java shares its generated name sequence with the JVM enum declarations. */
static Jvm jvm_context(Java *j) {
  return (Jvm){.arena = j->l.source->arena,
               .root = j->frontend->compiler_root,
               .types = j->sdk_enums,
               .serial = j->serial,
               .calendar = j->calendar,
               .amounts = j->amounts};
}

static void save_enums(Java *j, const Jvm *state) {
  j->sdk_enums = state->types;
  j->serial = state->serial;
  j->calendar = state->calendar;
}

static const char *sdk_enum(Java *j, const char *owner) {
  Jvm state = jvm_context(j);
  return jvm_enum(&state, owner);
}

static const char *sdk_enum_member(Java *j, const char *owner, const char *field) {
  Jvm state = jvm_context(j);
  const char *result = jvm_enum_member(&state, owner, field);
  save_enums(j, &state);
  if (result && !strcmp(owner, "java.time.format.TextStyle") &&
      strcmp(field, "values")) {
    j->calendar |= 38;
    j->text_format = j->locales = j->builders = 1;
  }
  return result;
}

static void emit_sdk_enums(Java *j) {
  Jvm state = jvm_context(j);
  const char *source = jvm_enum_source(&state);
  if (source) {
    wrap(j, 0, source, "");
  }
}
