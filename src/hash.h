#ifndef HASH_H
#define HASH_H

#include <stddef.h>
#include <stdint.h>

static inline uint32_t hash_fnv1a(const char *key) {
  uint32_t value = 2166136261u;
  for (const unsigned char *p = (const unsigned char *)key; *p; ++p) {
    value ^= *p;
    value *= 16777619u;
  }
  return value;
}

size_t hash(const char *key, int table_size);

#endif  // HASH_H