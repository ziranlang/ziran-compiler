/* Package declarations share a binder scope. Each source keeps its own lexer,
 * imports, private names and normalized syntax tree. */

static Text kotlin_body(Parser *);
static Node *kotlin_tree(Parser *, Text);

static void package_declaration(Parser *p, int hidden) {
  Parser look = *p;
  if (at(&look, "data") || at(&look, "enum") || at(&look, "annotation")) {
    next(&look);
  }
  int function = at(&look, "fun");
  next(&look);
  if (function || at(p, "val")) {
    if (function) {
      parameters(&look);
    }
    Parser receiver = look;
    Text owner = next(&receiver);
    if (!strcmp(owner, "List") && take(&receiver, "<")) {
      type(&receiver);
      need(&receiver, ">");
    }
    while (take(&receiver, ".")) {
      look = receiver;
      if (!letter(*receiver.token)) {
        break;
      }
      next(&receiver);
    }
  }
  Text n = look.token;
  if (!letter(*n)) {
    return;
  }
  if (hidden) {
    p->private_position = look.start;
    if (!lookup(p->private_names, n)) {
      associate(p, &p->private_names, n, fmt(p, "%s$file%u", n, p->file_id));
    }
  } else {
    bind_name(p, &p->declarations, n);
  }
}

typedef struct {
  Source *source;
  Binding *private_names;
  Name *declarations, *references;
  Node *tree;
  int visited;
} KotlinFile;

/* Initialize dependencies first. Mutually recursive functions are declared
 * together by the binder and need no ordering among themselves. */
static Node **package_append(KotlinFile *files, size_t count, KotlinFile *file,
                             Node **tail) {
  if (file->visited) {
    return tail;
  }
  file->visited = 1;
  for (size_t i = 0; i < count; i++) {
    if (files[i].visited) {
      continue;
    }
    for (Name *n = files[i].declarations; n; n = n->next) {
      if (has(file->references, n->name)) {
        tail = package_append(files, count, &files[i], tail);
        break;
      }
    }
  }
  *tail = file->tree->items;
  while (*tail) {
    tail = &(*tail)->next;
  }
  return tail;
}

Node *kotlin_package_parse(Frontend *f, Source *entry, const char **paths,
                           size_t extra) {
  size_t count = extra + 1;
  KotlinFile *files = source_alloc(entry->arena, count * sizeof *files);
  files[0].source = entry;
  Parser shared = {0};
  Text package = NULL;
  for (size_t i = 0; i < count; i++) {
    KotlinFile *file = &files[i];
    if (i) {
      char *path = host_realpath(paths[i - 1]);
      if (!path) {
        zx_error("source does not exist: %s", paths[i - 1]);
      }
      for (size_t j = 0; j < i; j++) {
        if (!strcmp(files[j].source->path, path)) {
          zx_error("duplicate Kotlin source: %s", path);
        }
      }
      Source *s = file->source = source_alloc(entry->arena, sizeof *s);
      *s = (Source){source_text(entry->arena, path, strlen(path)), NULL, 0,
                    entry->arena};
      free(path);
      s->text = frontend_read_source(f, s->path, &s->length);
    }
    /* Collect Kotlin-specific type facts before choosing operators in any
     * file. No body from this pass is emitted. */
    Parser p = shared;
    p.src = file->source;
    p.file_id = (unsigned)i + 1;
    p.collecting = 1;
    kotlin_body(&p);
    if (package && strcmp(package, p.package_name)) {
      source_error(p.src, 0, "expected Kotlin package '%s', found '%s'", package,
                   p.package_name);
    }
    package = p.package_name;
    file->private_names = p.private_names;
    file->declarations = p.declarations;
    shared.locals = p.locals;
    shared.source_types = p.source_types;
    shared.property_keys = p.property_keys;
    shared.function_keys = p.function_keys;
    shared.properties = p.properties;
    shared.data_fields = p.data_fields;
    shared.method_params = p.method_params;
    shared.enum_entries = p.enum_entries;
    shared.results = p.results;
    shared.suspending = p.suspending;
    shared.composables = p.composables;
    shared.getters = p.getters;
    shared.extensions = p.extensions;
    shared.class_methods = p.class_methods;
    shared.extension_getters = p.extension_getters;
    shared.annotations = p.annotations;
    shared.reified_functions = p.reified_functions;
    shared.interfaces = p.interfaces;
    shared.constructors = p.constructors;
  }
  for (size_t i = 0; i < count; i++) {
    KotlinFile *file = &files[i];
    Parser p = shared;
    p.src = file->source;
    p.file_id = (unsigned)i + 1;
    p.private_names = file->private_names;
    Text body = kotlin_body(&p);
    if (p.local_delegates) {
      body = fmt(&p, "%s%s", delegate_classes(&p), body);
    }
    shared.has_main |= p.has_main;
    shared.compose_used |= p.compose_used;
    shared.box_used |= p.box_used;
    shared.flow_used |= p.flow_used;
    shared.scroll_used |= p.scroll_used;
    shared.resume_used |= p.resume_used;
    shared.permission_used |= p.permission_used;
    shared.activity_result_used |= p.activity_result_used;
    shared.activity_launcher_used |= p.activity_launcher_used;
    shared.content_access_used |= p.content_access_used;
    shared.lifecycle_used |= p.lifecycle_used;
    shared.flow_collect_used |= p.flow_collect_used;
    shared.button_used |= p.button_used;
    shared.field_used |= p.field_used;
    shared.material_used |= p.material_used;
    shared.dialog_used |= p.dialog_used;
    file->references = p.references;
    Source *unit = source_alloc(entry->arena, sizeof *unit);
    *unit = (Source){p.src->path, body, strlen(body), entry->arena};
    file->tree = source_parse_unit(unit, 0, p.file_id);
    shared.literals = p.literals;
    shared.images = p.images;
    shared.source_types = p.source_types;
    shared.serial = p.serial;
    shared.room_open |= p.room_open;
    shared.datastore_used |= p.datastore_used;
    shared.uuid_used |= p.uuid_used;
    shared.health_used |= p.health_used;
    shared.camera_used |= p.camera_used;
    shared.android_view_used |= p.android_view_used;
    shared.barcode_used |= p.barcode_used;
    shared.digest_used |= p.digest_used;
    shared.utf8_used |= p.utf8_used;
    shared.location_used |= p.location_used;
    shared.ble_used |= p.ble_used;
    shared.gatt_used |= p.gatt_used;
    shared.bytes_used |= p.bytes_used;
    shared.zip_used |= p.zip_used;
    shared.pcm_used |= p.pcm_used;
    shared.files_used |= p.files_used;
    shared.https_used |= p.https_used;
    shared.jobs_used |= p.jobs_used;
    shared.blocking_used |= p.blocking_used;
    shared.intent_used |= p.intent_used;
    shared.broadcast_used |= p.broadcast_used;
    shared.alarm_used |= p.alarm_used;
    shared.background_used |= p.background_used;
    shared.notification_used |= p.notification_used;
    shared.shortcut_used |= p.shortcut_used;
    shared.power_used |= p.power_used;
    shared.media_used |= p.media_used;
    shared.sensors_used |= p.sensors_used;
    shared.android_receivers = p.android_receivers;
    shared.android_services = p.android_services;
    shared.android_activities = p.android_activities;
    shared.intent_data_classes = p.intent_data_classes;
    shared.enum_classes = p.enum_classes;
    shared.android_application = p.android_application;
    shared.android_application_name = p.android_application_name;
    shared.android_context |= p.android_context;
    shared.monitor_used |= p.monitor_used;
    shared.calendar |= p.calendar;
    shared.zoned_time |= p.zoned_time;
    shared.uri |= p.uri;
    shared.android_uri |= p.android_uri;
    shared.random_used |= p.random_used;
    shared.exception_types |= p.exception_types;
    shared.result |= p.result;
    shared.use_used |= p.use_used;
    shared.serializable_used |= p.serializable_used;
    shared.json_used |= p.json_used;
    shared.sequence_used |= p.sequence_used;
    shared.effect_used |= p.effect_used;
    shared.builder_used |= p.builder_used;
    shared.coroutine_used |= p.coroutine_used;
    shared.mutex_used |= p.mutex_used;
    shared.snackbar_used |= p.snackbar_used;
    shared.picker_used |= p.picker_used;
    shared.list_state_used |= p.list_state_used;
    shared.state_flow_used |= p.state_flow_used;
    shared.equality_used |= p.equality_used;
    shared.pair |= p.pair;
    shared.count_matching |= p.count_matching;
    shared.decimal |= p.decimal;
    shared.number_format |= p.number_format;
    shared.char_predicate |= p.char_predicate;
    shared.list_init |= p.list_init;
    shared.coerce |= p.coerce;
    shared.narrow |= p.narrow;
    shared.substring |= p.substring;
    shared.division |= p.division;
    shared.ranges |= p.ranges;
    shared.sum |= p.sum;
    shared.group_by |= p.group_by;
    shared.map_used |= p.map_used;
  }
  shared.activity_entry = 1;
  shared.src = entry;
  shared.compiler_root = f->compiler_root;
  Node *root = kotlin_tree(&shared, "");
  Node **tail = &root->items;
  while (*tail) {
    tail = &(*tail)->next;
  }
  for (size_t i = 0; i < count; i++) {
    tail = package_append(files, count, &files[i], tail);
  }
  return root;
}
