#ifndef ZIRAN_C99_MEMSTREAM_OPEN_H
#define ZIRAN_C99_MEMSTREAM_OPEN_H

static inline FILE *__c_memory_stream(void) {
  FILE *f = tmpfile();
  if (!f) {
    return NULL;
  }
  if (setvbuf(f, NULL, _IOFBF, BUFSIZ)) {
    fclose(f);
    errno = ENOMEM;
    return NULL;
  }
  return f;
}

static inline FILE *fmemopen(void *buffer, size_t size, const char *mode) {
  int operation = *mode++;
  if (operation != 'r' && operation != 'w' && operation != 'a') {
    errno = EINVAL;
    return NULL;
  }
  FILE *f = __c_memory_stream();
  if (!f) {
    return NULL;
  }
  __c_file *data = f->file;
  int update = strchr(mode, '+') != NULL;
  f->readable = operation == 'r' || update;
  f->writable = operation != 'r' || update;
  f->append = operation == 'a';
  f->fixed = 1;
  f->borrowed = buffer != NULL;
  data->data = buffer ? buffer : calloc(size ? size : 1, 1);
  if (!data->data) {
    fclose(f);
    errno = ENOMEM;
    return NULL;
  }
  data->capacity = size;
  if (f->append) {
    while (data->length < size && data->data[data->length]) {
      data->length++;
    }
    f->position = data->length;
  } else if (operation == 'r') {
    data->length = size;
  } else if (size) {
    data->data[0] = 0;
  }
  return f;
}

static inline FILE *__c_open_growing(char **bytes, wchar_t **wide, size_t *length) {
  if ((!bytes && !wide) || !length) {
    errno = EINVAL;
    return NULL;
  }
  FILE *f = __c_memory_stream();
  if (!f) {
    return NULL;
  }
  f->file->data = calloc(1, wide ? sizeof(wchar_t) : 1);
  if (!f->file->data) {
    fclose(f);
    errno = ENOMEM;
    return NULL;
  }
  f->file->capacity = 1;
  f->readable = 0;
  f->orientation = wide ? 1 : -1;
  f->publish_bytes = bytes;
  f->publish_wide = wide;
  f->publish_length = length;
  __c_memory_publish(f);
  return f;
}

static inline FILE *open_memstream(char **bytes, size_t *length) {
  return __c_open_growing(bytes, NULL, length);
}

static inline FILE *open_wmemstream(wchar_t **wide, size_t *length) {
  return __c_open_growing(NULL, wide, length);
}
#endif
