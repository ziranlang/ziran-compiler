#ifndef ZIRAN_C99_PIPE_SPANS_H
#define ZIRAN_C99_PIPE_SPANS_H

/* A file splice holds a reference to the inode. The image can relocate
 * file storage on growth, so retain byte offsets instead of data pointers.
 * Gaps between spans are ordinary bytes in the circular pipe buffer. */
struct __c_pipe_span {
  __c_file *file;
  size_t start, offset, length;
  struct __c_pipe_span *next;
};

/* Truncation zeroes the tail of the retained 4 KiB page. Whole pages
 * removed from the file retain their last contents for queued readers. */
static inline void __c_pipe_truncate(__c_file *file, size_t length) {
  size_t page_end = (length + 4095) & ~(size_t)4095;
  for (int i = 0; i < __C_FD_LIMIT; i++) {
    struct __c_description *d = __c_slots[i].description;
    struct __c_endpoint *e = d ? d->endpoint : NULL;
    if (!e || e->kind != __C_PIPE) {
      continue;
    }
    struct __c_pipe_span **p = &e->spans;
    while (*p) {
      struct __c_pipe_span *s = *p;
      if (s->file != file || s->offset + s->length <= length) {
        p = &s->next;
        continue;
      }
      size_t keep = s->offset < length ? length - s->offset : 0;
      for (size_t j = keep; j < s->length; j++) {
        size_t at = s->offset + j;
        e->bytes[(e->start + s->start + j) % __C_PIPE_SIZE] =
            at < page_end ? 0 : file->data[at];
      }
      if (keep) {
        s->length = keep;
        p = &s->next;
      } else {
        *p = s->next;
        file->handles--;
        free(s);
      }
    }
  }
}

static inline void __c_pipe_attach(struct __c_endpoint *e, struct __c_pipe_span *span,
                                   __c_file *file, size_t offset, size_t length) {
  struct __c_pipe_span **p = &e->spans;
  while (*p) {
    p = &(*p)->next;
  }
  file->truncate_spans = __c_pipe_truncate;
  span->file = file;
  file->handles++;
  span->start = e->length - length;
  span->offset = offset;
  span->length = length;
  span->next = NULL;
  *p = span;
}

static inline void __c_pipe_consume(struct __c_endpoint *e, size_t n) {
  struct __c_pipe_span **p = &e->spans;
  while (*p) {
    struct __c_pipe_span *s = *p;
    if (s->start + s->length <= n) {
      *p = s->next;
      s->file->handles--;
      __c_dispose(s->file);
      free(s);
      continue;
    }
    if (s->start < n) {
      size_t used = n - s->start;
      s->offset += used;
      s->length -= used;
      s->start = 0;
    } else {
      s->start -= n;
    }
    p = &s->next;
  }
  e->start = (e->start + n) % __C_PIPE_SIZE;
  e->length -= n;
  e->writable++;
}

/* Stop at the next source boundary, including a wrap in the byte ring. */
static inline struct __c_pipe_span *__c_pipe_chunk(struct __c_endpoint *e, size_t at,
                                                   size_t *length) {
  size_t room = __C_PIPE_SIZE - (e->start + at) % __C_PIPE_SIZE;
  if (*length > room) {
    *length = room;
  }
  for (struct __c_pipe_span *s = e->spans; s; s = s->next) {
    if (s->start > at) {
      if (*length > s->start - at) {
        *length = s->start - at;
      }
      break;
    }
    size_t used = at - s->start;
    if (used >= s->length) {
      continue;
    }
    if (*length > s->length - used) {
      *length = s->length - used;
    }
    size_t offset = s->offset + used;
    if (offset >= s->file->length) {
      *length = 0;
    } else if (*length > s->file->length - offset) {
      *length = s->file->length - offset;
    }
    return s;
  }
  return NULL;
}

static inline unsigned char *__c_pipe_data(struct __c_endpoint *e,
                                           struct __c_pipe_span *span, size_t at) {
  if (span) {
    return span->file->data + (span->offset + (at - span->start));
  }
  return e->bytes + (e->start + at) % __C_PIPE_SIZE;
}
#endif
