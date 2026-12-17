#include "hash.h"

size_t hash(const char *key, int table_size) {
  return (size_t)(hash_fnv1a(key) % (uint32_t)table_size);
}