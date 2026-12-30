/* URI and URL component access is local. No connection or name service is
 * involved in parsing paths, form data, or cookie attributes. */
static const char *net_type(const char *owner) {
  if (!strcmp(owner, "java.io.File")) {
    return "$UnixFile";
  }
  if (!strcmp(owner, "java.nio.file.Path")) {
    return "$UnixPath";
  }
  if (!strcmp(owner, "java.net.URI")) {
    return "$JavaURI";
  }
  if (!strcmp(owner, "java.net.URL")) {
    return "$JavaURL";
  }
  if (!strcmp(owner, "java.net.HttpCookie")) {
    return "$JavaCookie";
  }
  if (!strcmp(owner, "java.net.InetAddress")) {
    return "$IP";
  }
  if (!strcmp(owner, "java.net.Inet6Address")) {
    return "$IP";
  }
  if (!strcmp(owner, "java.net.Inet4Address")) {
    return "$IP";
  }
  if (!strcmp(owner, "java.net.InetSocketAddress")) {
    return "$Endpoint";
  }
  if (!strcmp(owner, "java.net.SocketAddress")) {
    return "$Endpoint";
  }
  if (!strcmp(owner, "java.net.DatagramPacket")) {
    return "$Packet";
  }
  return NULL;
}

static void enable_network_values(Java *j) {
  j->network_values = j->java_text = j->builders = j->pipelines = 1;
}

static const char *network_call(Java *j) {
  Lexer cast = j->l;
  if (token_take(&cast, "(")) {
    int qualified = token_take(&cast, "java") && token_take(&cast, ".") &&
                    token_take(&cast, "net") && token_take(&cast, ".");
    if (!token_is(&cast, "Inet4Address") && !token_is(&cast, "Inet6Address")) {
      return NULL;
    }
    const char *owner = format(j, "java.net.%s", cast.token.text);
    Name *import = lookup(j->declared_types, cast.token.text);
    if (!qualified && (!import || !import->type || strcmp(import->type, owner))) {
      return NULL;
    }
    lex_next(&cast);
    if (!token_take(&cast, ")")) {
      return NULL;
    }
    while (j->l.token.start < cast.token.start) {
      next(j);
    }
    enable_network_values(j);
    write_word(j, "$ipCast(");
    operation(j, 14);
    write_word(j, !strcmp(owner, "java.net.Inet4Address") ? ",4)" : ",16)");
    return owner;
  }
  if (j->l.token.kind != TOK_NAME) {
    return NULL;
  }

  Lexer end;
  const char *field = sdk_member(j, "java.io.File", &end);
  if (field) {
    const char *names[] = {"separator", "pathSeparator", "separatorChar",
                           "pathSeparatorChar", NULL};
    const char *values[] = {"'/'", "':'", "47", "58"};
    for (int i = 0; names[i]; i++) {
      if (!strcmp(field, names[i])) {
        while (j->l.token.start < end.token.start) {
          next(j);
        }
        write_word(j, values[i]);
        return i < 2 ? "String" : "char";
      }
    }
  }

  static const struct {
    const char *type, *member, *call, *arg, *result;
  } calls[] = {
      {"java.nio.file.Path", "of", "$pathOf", NULL, "java.nio.file.Path"},
      {"java.nio.file.Paths", "get", "$pathOf", NULL, "java.nio.file.Path"},
      {"java.net.InetAddress", "getByAddress", "$ipBytes", NULL,
       "java.net.InetAddress"},
      {"java.net.InetAddress", "getByName", "$ipParse", NULL, "java.net.InetAddress"},
      {"java.net.InetAddress", "getAllByName", "$ipAll", NULL,
       "java.net.InetAddress[]"},
      {"java.net.InetAddress", "getLoopbackAddress", "$ipLoop", NULL,
       "java.net.InetAddress"},
      {"java.net.Inet6Address", "getByAddress", "$ipSix", NULL,
       "java.net.Inet6Address"},
      {"java.net.InetSocketAddress", "createUnresolved", "$unresolved", NULL,
       "java.net.InetSocketAddress"},
      {"java.net.URI", "create", "new $JavaURI", NULL, "java.net.URI"},
      {"java.net.URL", "of", "$uriURL", NULL, "java.net.URL"},
      {"java.net.HttpCookie", "domainMatches", "$cookieDomain", NULL, "boolean"},
      {"java.net.URLEncoder", "encode", "$urlForm", "true", "String"},
      {"java.net.URLDecoder", "decode", "$urlForm", "false", "String"},
      {NULL, NULL, NULL, NULL, NULL}};

  for (int i = 0; calls[i].type; i++) {
    Lexer look;
    const char *method = sdk_call(j, calls[i].type, &look);
    if (!method || strcmp(method, calls[i].member)) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    enable_network_values(j);
    write_word(j, calls[i].call);
    argument_list(j, calls[i].arg);
    return calls[i].result;
  }
  return NULL;
}
