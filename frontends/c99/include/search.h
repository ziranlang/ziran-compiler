#ifndef ZIRAN_SEARCH_H
#define ZIRAN_SEARCH_H
#include <string.h>

static inline void *lfind(const void *key, const void *array, size_t *count,
                          size_t size, int (*compare)(const void *, const void *)) {
  const unsigned char *p = array;
  for (size_t i = 0; i < *count; i++) {
    if (!compare(key, p)) {
      return (void *)p;
    }
    p += size;
  }
  return NULL;
}

static inline void *lsearch(const void *key, void *array, size_t *count, size_t size,
                            int (*compare)(const void *, const void *)) {
  void *found = lfind(key, array, count, size, compare);
  if (found) {
    return found;
  }
  unsigned char *end = (unsigned char *)array + *count * size;
  memcpy(end, key, size);
  (*count)++;
  return end;
}

/* Queue entries start with forward and backward pointers. Access just those
 * fields without assuming the layout or type of the rest of the entry. */
static inline void *__queue_link(void *entry, size_t field) {
  void *link;
  memcpy(&link, (unsigned char *)entry + field * sizeof(void *), sizeof(void *));
  return link;
}

static inline void __queue_set(void *entry, size_t field, void *link) {
  memcpy((unsigned char *)entry + field * sizeof(void *), &link, sizeof(void *));
}

static inline void insque(void *entry, void *prev) {
  void *next = prev ? __queue_link(prev, 0) : NULL;
  __queue_set(entry, 0, next);
  __queue_set(entry, 1, prev);
  if (prev) {
    __queue_set(prev, 0, entry);
  }
  if (next) {
    __queue_set(next, 1, entry);
  }
}

static inline void remque(void *entry) {
  void *next = __queue_link(entry, 0);
  void *prev = __queue_link(entry, 1);
  if (prev) {
    __queue_set(prev, 0, next);
  }
  if (next) {
    __queue_set(next, 1, prev);
  }
}

#include <stdlib.h>
#include <errno.h>

typedef enum { FIND, ENTER } ACTION;

typedef struct entry {
  char *key;
  void *data;
} ENTRY;

struct __c_hash_link {
  ENTRY entry;
  struct __c_hash_link *next;
};

struct hsearch_data {
  struct __c_hash_link **buckets;
  size_t count;
};
struct hsearch_data __c_hash;

static inline int hcreate_r(size_t n, struct hsearch_data *table) {
  if (table->buckets) {
    errno = EINVAL;
    return 0;
  }
  if (!n) {
    n = 1;
  }
  if (n > (size_t)-1 / sizeof(*table->buckets)) {
    errno = ENOMEM;
    return 0;
  }
  table->buckets = calloc(n, sizeof(*table->buckets));
  if (!table->buckets) {
    errno = ENOMEM;
    return 0;
  }
  table->count = n;
  return 1;
}

static inline void hdestroy_r(struct hsearch_data *table) {
  for (size_t i = 0; i < table->count; i++) {
    struct __c_hash_link *node = table->buckets[i];
    while (node) {
      struct __c_hash_link *next = node->next;
      free(node);
      node = next;
    }
  }
  free(table->buckets);
  table->buckets = NULL;
  table->count = 0;
}

static inline int hsearch_r(ENTRY item, ACTION action, ENTRY **out,
                            struct hsearch_data *table) {
  if (!table->count) {
    errno = EINVAL;
    return 0;
  }
  unsigned hash = 0;
  for (const char *s = item.key; *s; s++) {
    hash = hash * 31U + (unsigned char)*s;
  }
  size_t i = hash % table->count;
  for (struct __c_hash_link *node = table->buckets[i]; node; node = node->next) {
    if (!strcmp(node->entry.key, item.key)) {
      *out = &node->entry;
      return 1;
    }
  }
  if (action != ENTER) {
    errno = ESRCH;
    return 0;
  }
  struct __c_hash_link *node = malloc(sizeof(*node));
  if (!node) {
    errno = ENOMEM;
    return 0;
  }
  node->entry = item;
  node->next = table->buckets[i];
  table->buckets[i] = node;
  *out = &node->entry;
  return 1;
}

static inline int hcreate(size_t n) {
  return hcreate_r(n, &__c_hash);
}

static inline void hdestroy(void) {
  hdestroy_r(&__c_hash);
}

static inline ENTRY *hsearch(ENTRY item, ACTION action) {
  ENTRY *out = NULL;
  hsearch_r(item, action, &out, &__c_hash);
  return out;
}

typedef enum { preorder, postorder, endorder, leaf } VISIT;

/* The caller owns keys. The key pointer must be the first field so the
 * result of tsearch and the argument of twalk can be read as a key slot. */
struct __c_tree {
  const void *key;
  void *left;
  void *right;
};

typedef int (*__c_compare_key)(const void *, const void *);

static inline void **__c_tree_slot(const void *key, void **link,
                                   __c_compare_key compare, void **parent) {
  while (link && *link) {
    struct __c_tree *node = *link;
    int order = compare(key, node->key);
    if (!order) {
      break;
    }
    *parent = node;
    link = order < 0 ? &node->left : &node->right;
  }
  return link;
}

static inline void *tfind(const void *key, void *const *root, __c_compare_key compare) {
  void *parent = NULL;
  void **link = __c_tree_slot(key, (void **)root, compare, &parent);
  return link ? *link : NULL;
}

static inline void *tsearch(const void *key, void **root, __c_compare_key compare) {
  void *parent = NULL;
  void **link = __c_tree_slot(key, root, compare, &parent);
  if (!link) {
    return NULL;
  }
  if (!*link) {
    struct __c_tree *node = calloc(1, sizeof(*node));
    if (!node) {
      return NULL;
    }
    node->key = key;
    *link = node;
  }
  return *link;
}

static inline void *tdelete(const void *key, void **root, __c_compare_key compare) {
  void *parent = NULL;
  void **link = __c_tree_slot(key, root, compare, &parent);
  if (!link || !*link) {
    return NULL;
  }
  struct __c_tree *node = *link;
  if (!node->left || !node->right) {
    *link = node->left ? node->left : node->right;
  } else {
    void **slot = &node->right;
    struct __c_tree *successor = *slot;
    while (successor->left) {
      slot = &successor->left;
      successor = *slot;
    }
    *slot = successor->right;
    successor->left = node->left;
    successor->right = node->right;
    *link = successor;
  }
  free(node);
  return parent ? parent : (void *)root;
}

typedef void (*__c_tree_visit)(const void *, VISIT, int);

static inline void __c_tree_walk(const struct __c_tree *node, __c_tree_visit visit,
                                 int depth) {
  if (!node->left && !node->right) {
    visit(node, leaf, depth);
    return;
  }
  visit(node, preorder, depth);
  if (node->left) {
    __c_tree_walk(node->left, visit, depth + 1);
  }
  visit(node, postorder, depth);
  if (node->right) {
    __c_tree_walk(node->right, visit, depth + 1);
  }
  visit(node, endorder, depth);
}

static inline void twalk(const void *root, __c_tree_visit visit) {
  if (root && visit) {
    __c_tree_walk(root, visit, 0);
  }
}

static inline void tdestroy(void *root, void (*dispose)(void *)) {
  struct __c_tree *node = root;
  if (!node) {
    return;
  }
  tdestroy(node->left, dispose);
  tdestroy(node->right, dispose);
  if (dispose) {
    dispose((void *)node->key);
  }
  free(node);
}
#endif
