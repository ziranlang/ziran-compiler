#ifndef ZIRAN_C99_NOTIFICATION_EVENTS_H
#define ZIRAN_C99_NOTIFICATION_EVENTS_H

#define __C_IN_ACCESS 0x0001U
#define __C_IN_MODIFY 0x0002U
#define __C_IN_ATTRIB 0x0004U
#define __C_IN_CLOSE_WRITE 0x0008U
#define __C_IN_CLOSE_NOWRITE 0x0010U
#define __C_IN_OPEN 0x0020U
#define __C_IN_MOVED_FROM 0x0040U
#define __C_IN_MOVED_TO 0x0080U
#define __C_IN_CREATE 0x0100U
#define __C_IN_DELETE 0x0200U
#define __C_IN_DELETE_SELF 0x0400U
#define __C_IN_MOVE_SELF 0x0800U

/* The namespace can be used from stdio-only translation units. The first
 * inotify queue installs the image's observer, and the last close removes it. */
struct __c_observer {
  void (*emit)(__c_file *, const char *, unsigned, unsigned);
  unsigned cookie;
};
struct __c_observer __c_observer_state;

static inline void __c_file_event(__c_file *file, const char *name, unsigned mask,
                                  unsigned cookie) {
  if (__c_observer_state.emit) {
    int saved = errno;
    __c_observer_state.emit(file, name, mask, cookie);
    errno = saved;
  }
}

static inline void __c_file_move(__c_file *entry, const char *src, const char *dst) {
  if (!__c_observer_state.emit) {
    return;
  }
  unsigned cookie = ++__c_observer_state.cookie;
  if (!cookie) {
    cookie = ++__c_observer_state.cookie;
  }
  __c_file *file = __c_inode(entry);
  __c_file_event(file, src, __C_IN_MOVED_FROM, cookie);
  __c_file_event(file, dst, __C_IN_MOVED_TO, cookie);
  __c_file_event(file, NULL, __C_IN_MOVE_SELF, 0);
}
#endif
