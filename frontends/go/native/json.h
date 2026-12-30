/* Helpers for statically typed encoding/json calls. Keep structural bytes
 * together and leave character escaping and number formatting to Go. */
static void go_json_append(GoBytes *b, const char *text, int64_t n) {
  if (n > b->c - b->n) {
    int64_t room = b->c ? 2 * b->c : 128;
    if (room < b->n + n) {
      room = b->n + n;
    }
    uint8_t *p = go_new_plain(room);
    go_copy(p, b->p, b->n);
    b->p = p;
    b->c = room;
  }
  go_copy(b->p + b->n, text, n);
  b->n += n;
}
