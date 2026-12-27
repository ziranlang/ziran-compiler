/* Material3 Android 1.3.2: darkColorScheme parameter order, ColorDarkTokens
 * resolved through PaletteTokens, TypeScaleTokens and ShapeDefaults. Colors
 * use the frontend's unsigned ARGB representation, sizes are logical sp/dp. */
typedef struct {
  Text name, value;
} ThemeField;

static const ThemeField dark_colors[] = {
    {"primary", "0xffd0bcff"},
    {"onPrimary", "0xff381e72"},
    {"primaryContainer", "0xff4f378b"},
    {"onPrimaryContainer", "0xffeaddff"},
    {"inversePrimary", "0xff6750a4"},
    {"secondary", "0xffccc2dc"},
    {"onSecondary", "0xff332d41"},
    {"secondaryContainer", "0xff4a4458"},
    {"onSecondaryContainer", "0xffe8def8"},
    {"tertiary", "0xffefb8c8"},
    {"onTertiary", "0xff492532"},
    {"tertiaryContainer", "0xff633b48"},
    {"onTertiaryContainer", "0xffffd8e4"},
    {"background", "0xff141218"},
    {"onBackground", "0xffe6e0e9"},
    {"surface", "0xff141218"},
    {"onSurface", "0xffe6e0e9"},
    {"surfaceVariant", "0xff49454f"},
    {"onSurfaceVariant", "0xffcac4d0"},
    {"surfaceTint", NULL},
    {"inverseSurface", "0xffe6e0e9"},
    {"inverseOnSurface", "0xff322f35"},
    {"error", "0xfff2b8b5"},
    {"onError", "0xff601410"},
    {"errorContainer", "0xff8c1d18"},
    {"onErrorContainer", "0xfff9dedc"},
    {"outline", "0xff938f99"},
    {"outlineVariant", "0xff49454f"},
    {"scrim", "0xff000000"},
    {"surfaceBright", "0xff3b383e"},
    {"surfaceContainer", "0xff211f26"},
    {"surfaceContainerHigh", "0xff2b2930"},
    {"surfaceContainerHighest", "0xff36343b"},
    {"surfaceContainerLow", "0xff1d1b20"},
    {"surfaceContainerLowest", "0xff0f0d13"},
    {"surfaceDim", "0xff141218"},
};

#define M3_STYLE(role, size, height, weight, spacing)                                  \
  {#role, "{fontSize:" #size ",lineHeight:" #height ",fontWeight:" #weight             \
          ",letterSpacing:Math.fround(" #spacing "),shadow:null}"}
static const ThemeField theme_styles[] = {
    M3_STYLE(displayLarge, 57, 64, 400, -0.2), M3_STYLE(displayMedium, 45, 52, 400, 0),
    M3_STYLE(displaySmall, 36, 44, 400, 0),    M3_STYLE(headlineLarge, 32, 40, 400, 0),
    M3_STYLE(headlineMedium, 28, 36, 400, 0),  M3_STYLE(headlineSmall, 24, 32, 400, 0),
    M3_STYLE(titleLarge, 22, 28, 400, 0),      M3_STYLE(titleMedium, 16, 24, 500, 0.2),
    M3_STYLE(titleSmall, 14, 20, 500, 0.1),    M3_STYLE(bodyLarge, 16, 24, 400, 0.5),
    M3_STYLE(bodyMedium, 14, 20, 400, 0.2),    M3_STYLE(bodySmall, 12, 16, 400, 0.4),
    M3_STYLE(labelLarge, 14, 20, 500, 0.1),    M3_STYLE(labelMedium, 12, 16, 500, 0.5),
    M3_STYLE(labelSmall, 11, 16, 500, 0.5),
};
#undef M3_STYLE

static const ThemeField theme_shapes[] = {{"extraSmall", "4"},
                                          {"small", "8"},
                                          {"medium", "12"},
                                          {"large", "16"},
                                          {"extraLarge", "28"}};

#define THEME_COUNT(a) (sizeof(a) / sizeof *(a))

/* Keep evaluation in call-site order, including the receiver of copy().
 * A reference to primary supplies surfaceTint without evaluating it twice. */
static Text theme_record(Parser *p, const ThemeField *fields, size_t count,
                         Text receiver) {
  Text values[THEME_COUNT(dark_colors)] = {0};
  Text args = receiver ? receiver : "";
  size_t index = receiver ? 1 : 0, position = 0;
  need(p, "(");
  while (!take(p, ")")) {
    Parser look = *p;
    size_t slot = receiver ? count : position;
    if (letter(*look.token)) {
      Text key = next(&look);
      if (take(&look, "=")) {
        *p = look;
        for (slot = 0; slot < count && strcmp(fields[slot].name, key); slot++) {
        }
      }
    }
    if (slot >= count || values[slot]) {
      source_error(p->src, p->start, "unexpected or duplicate Material theme argument");
    }
    position = slot == position ? position + 1 : count;
    Text value = expr(p, 0);
    args = fmt(p, "%s%s%s", args, index ? "," : "", value);
    values[slot] = fmt(p, "$args[%zu]", index++);
    if (!take(p, ",")) {
      need(p, ")");
      break;
    }
  }
  Text result = "";
  for (size_t i = 0; i < count; i++) {
    Text value = values[i] ? values[i] : fields[i].value;
    if (!value) {
      value = values[0];
    }
    values[i] = value;
    result = fmt(p, "%s%s:%s,", result, fields[i].name, value);
  }
  return index ? fmt(p, "(($args:any)=>({%s}))([%s])", result, args)
               : fmt(p, "({%s})", result);
}

static Text material_style_copy(Parser *p, Text x, Text dot, Text role) {
  if (strcmp(dot, ".") || !at(p, ".")) {
    return NULL;
  }
  Parser look = *p;
  next(&look);
  if (!take(&look, "copy") || !at(&look, "(")) {
    return NULL;
  }
  size_t i = 0;
  while (i < THEME_COUNT(theme_styles) && strcmp(role, theme_styles[i].name)) {
    i++;
  }
  if (i == THEME_COUNT(theme_styles)) {
    return NULL;
  }
  if (!p->material_star) {
    Binding *b = p->type_imports;
    while (b && strcmp(b->value, "androidx.compose.material3.Typography") &&
           strcmp(b->value, "androidx.compose.material3.MaterialTheme")) {
      b = b->next;
    }
    if (!b) {
      return NULL;
    }
  }
  *p = look;
  static const ThemeField style[] = {{"fontSize", "$args[0].fontSize"},
                                     {"lineHeight", "$args[0].lineHeight"},
                                     {"fontWeight", "$args[0].fontWeight"},
                                     {"letterSpacing", "$args[0].letterSpacing"},
                                     {"shadow", "$args[0].shadow"}};
  return theme_record(p, style, THEME_COUNT(style), fmt(p, "%s.%s", x, role));
}

static Text material_theme_value(Parser *p, Text n) {
  if ((!at(p, "(") && !at(p, ".")) || lookup(p->source_types, n) ||
      has(p->results, n)) {
    return NULL;
  }
  Text path = strchr(n, '.') ? n : lookup(p->type_imports, n);
  if (at(p, ".") && (path ? !strcmp(path, "androidx.compose.ui.text.font.FontWeight")
                          : !strcmp(n, "FontWeight") &&
                                has(p->wildcards, "androidx.compose.ui.text.font."))) {
    next(p);
    static const Text weights[] = {"Thin",   "ExtraLight", "Light",
                                   "Normal", "Medium",     "SemiBold",
                                   "Bold",   "ExtraBold",  "Black"};
    for (unsigned i = 0; i < THEME_COUNT(weights); i++) {
      if (take(p, weights[i]) || take(p, fmt(p, "W%u00", i + 1))) {
        return fmt(p, "%u00", i + 1);
      }
    }
    source_error(p->src, p->start, "unknown FontWeight");
  }
  if (at(p, ".") && has(p->locals, "$drawScope") && brush_symbol(p, n)) {
    Parser look = *p;
    next(&look);
    if (take(&look, "radialGradient") && at(&look, "(")) {
      *p = look;
      const char *names[] = {"colors", "center", "radius"};
      return fmt(p, "({$brush:'radial',%s})", slot_args(p, names, 3, 0, 0, 0, 1));
    }
  }
  if (!at(p, "(")) {
    return NULL;
  }
  if (path ? !strcmp(path, "androidx.compose.ui.graphics.Shadow")
           : !strcmp(n, "Shadow") &&
                 has(p->wildcards, "androidx.compose.ui.graphics.")) {
    static const ThemeField shadow[] = {
        {"color", "0xff000000"}, {"offset", "{x:0,y:0}"}, {"blurRadius", "0"}};
    return theme_record(p, shadow, THEME_COUNT(shadow), NULL);
  }
  if (material_symbol(p, n, "darkColorScheme")) {
    return theme_record(p, dark_colors, THEME_COUNT(dark_colors), NULL);
  }
  if (material_symbol(p, n, "Typography")) {
    return theme_record(p, theme_styles, THEME_COUNT(theme_styles), NULL);
  }
  if (material_symbol(p, n, "Shapes")) {
    return theme_record(p, theme_shapes, THEME_COUNT(theme_shapes), NULL);
  }
  if (path ? !strcmp(path, "androidx.compose.foundation.shape.RoundedCornerShape")
           : !strcmp(n, "RoundedCornerShape") &&
                 has(p->wildcards, "androidx.compose.foundation.shape.")) {
    next(p);
    Parser look = *p;
    if (take(&look, "size") && take(&look, "=")) {
      *p = look;
    }
    Numeric kind;
    Text radius = typed_expr(p, 0, &kind);
    if (kind == INTEGER || kind == WIDE_INTEGER) {
      source_error(p->src, p->start, "expected a Dp corner radius");
    }
    take(p, ",");
    need(p, ")");
    return radius;
  }
  return NULL;
}

#undef THEME_COUNT
