#ifndef ZIRAN_C99_MEMSTREAM_H
#define ZIRAN_C99_MEMSTREAM_H

/* The caller owns the growing allocation after close. A backward seek
 * reduces the published size without discarding bytes beyond the cursor. */
static inline void __c_memory_publish(FILE *f) {
  __c_file *data = f->file;
  if (f->publish_wide) {
    *f->publish_wide = (wchar_t *)data->data;
  } else {
    *f->publish_bytes = (char *)data->data;
  }
  *f->publish_length = f->position < data->length ? f->position : data->length;
}

static inline int __c_memory_reserve(FILE *f, size_t count) {
  __c_file *data = f->file;
  size_t width = f->publish_wide ? sizeof(wchar_t) : 1;
  size_t maximum = (size_t)-1 / width;
  if (count >= maximum || f->position >= maximum - count) {
    errno = EOVERFLOW;
    return -1;
  }
  size_t needed = f->position + count + 1;
  if (needed <= data->capacity) {
    return 0;
  }
  size_t capacity = data->capacity;
  while (capacity < needed) {
    capacity = capacity > maximum / 2 ? needed : capacity * 2;
  }
  unsigned char *memory = realloc(data->data, capacity * width);
  if (!memory) {
    errno = ENOMEM;
    return -1;
  }
  memset(memory + data->capacity * width, 0, (capacity - data->capacity) * width);
  data->data = memory;
  data->capacity = capacity;
  return 0;
}

static inline int __c_memory_write(FILE *f, const unsigned char *bytes, size_t count) {
  __c_file *data = f->file;
  if (!count) {
    if (f->publish_length) {
      __c_memory_publish(f);
    }
    return 0;
  }
  if (f->append) {
    f->position = data->length;
  }
  if (f->fixed) {
    /* Leave room for the terminator even on a short buffered write. */
    size_t available =
        f->position < data->capacity ? data->capacity - f->position - 1 : 0;
    size_t used = count < available ? count : available;
    if (used) {
      memcpy(data->data + f->position, bytes, used);
      f->position += used;
    }
    if (f->position > data->length) {
      data->length = f->position;
      if (data->length < data->capacity) {
        data->data[data->length] = 0;
      }
    }
    if (used < count) {
      f->error = 1;
      errno = ENOSPC;
      return EOF;
    }
    return 0;
  }
  if (__c_memory_reserve(f, count)) {
    f->error = 1;
    return EOF;
  }
  int status = 0;
  if (f->publish_wide) {
    /* Bionic's wide cookie reports converted elements to a byte-oriented
     * buffered writer. A short result retries the remaining input bytes.
     * This can leave a converted prefix followed by EILSEQ. */
    while (count) {
      const char *input = (const char *)bytes;
      mbstate_t state = {0};
      size_t n = __c_mbsnrtowcs((wchar_t *)data->data + f->position, &input, count,
                                count, &state);
      if (!n || n == (size_t)-1) {
        f->error = 1;
        status = EOF;
        break;
      }
      bytes += n;
      count -= n;
      f->position += n;
    }
  } else {
    memcpy(data->data + f->position, bytes, count);
    f->position += count;
  }
  if (f->position > data->length) {
    data->length = f->position;
  }
  __c_memory_publish(f);
  return status;
}
#endif
