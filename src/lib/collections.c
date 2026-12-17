/* External Zox module: list/dict operations.
   Compile: make buildlib LIB=collections
   Use:     ~> "./lib/collections.so" { range, zip, flatten, unique, chunk, count, group_by }; */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../zox_module.h"

static ZoxVal col_range(Environment *env, ZoxVal *args, size_t argc) {
  (void)env;
  if (argc < 2 || !zox_is_num(args[0]) || !zox_is_num(args[1])) {
    fprintf(stderr, "collections.range: expects range(start, end [, step])\n");
    return MK_NIL();
  }
  double start = zox_as_num(args[0]);
  double end   = zox_as_num(args[1]);
  double step  = (argc >= 3 && zox_is_num(args[2])) ? zox_as_num(args[2]) : 1.0;
  if (step == 0) { fprintf(stderr, "collections.range: step cannot be zero\n"); return MK_NIL(); }

  double diff = end - start;
  if ((step > 0 && diff <= 0) || (step < 0 && diff >= 0)) return ZOX_OBJ(MK_LIST(0));

  size_t cap = (size_t)(diff / step) + 1;
  ListVal *list = MK_LIST(cap);
  for (double v = start; (step > 0 ? v < end : v > end); v += step) {
    list_append_val(list, MK_NUMBER(v));
  }
  return ZOX_OBJ(list);
}

static ZoxVal col_zip(Environment *env, ZoxVal *args, size_t argc) {
  (void)env;
  if (argc != 2 || !zox_is_list(args[0]) || !zox_is_list(args[1])) {
    fprintf(stderr, "collections.zip: expects two lists\n");
    return MK_NIL();
  }
  ListVal *a = zox_as_list(args[0]);
  ListVal *b = zox_as_list(args[1]);
  size_t   n = a->size < b->size ? a->size : b->size;
  ListVal *result = MK_LIST(n);
  for (size_t i = 0; i < n; i++) {
    ListVal *pair = MK_LIST(2);
    list_append_val(pair, a->items[i]);
    list_append_val(pair, b->items[i]);
    ZoxVal pv = ZOX_OBJ(pair);
    list_append_val(result, pv);
    release(pv);
  }
  return ZOX_OBJ(result);
}

static ZoxVal col_flatten(Environment *env, ZoxVal *args, size_t argc) {
  (void)env;
  if (argc != 1 || !zox_is_list(args[0])) {
    fprintf(stderr, "collections.flatten: expects one list\n");
    return MK_NIL();
  }
  ListVal *src    = zox_as_list(args[0]);
  size_t   total  = 0;
  for (size_t i = 0; i < src->size; i++) {
    if (zox_is_list(src->items[i])) total += zox_as_list(src->items[i])->size;
    else total++;
  }

  ListVal *result = MK_LIST(total);
  for (size_t i = 0; i < src->size; i++) {
    if (zox_is_list(src->items[i])) {
      ListVal *inner = zox_as_list(src->items[i]);
      for (size_t j = 0; j < inner->size; j++) {
        list_append_val(result, inner->items[j]);
      }
    } else {
      list_append_val(result, src->items[i]);
    }
  }
  return ZOX_OBJ(result);
}

static int rval_eq(ZoxVal a, ZoxVal b) {
  if (zox_same(a, b)) return 1;
  ValueType ta = zox_type(a);
  if (ta != zox_type(b)) return 0;
  if (ta == NIL_T) return 1;
  if (ta == NUMBER_T) return zox_as_num(a) == zox_as_num(b);
  if (ta == BOOLEAN_T) return zox_as_bool(a) == zox_as_bool(b);
  if (ta == STRING_T) return strcmp(zox_as_string(a)->value, zox_as_string(b)->value) == 0;
  return 0;
}

static ZoxVal col_unique(Environment *env, ZoxVal *args, size_t argc) {
  (void)env;
  if (argc != 1 || !zox_is_list(args[0])) {
    fprintf(stderr, "collections.unique: expects one list\n");
    return MK_NIL();
  }
  ListVal *src    = zox_as_list(args[0]);
  ListVal *result = MK_LIST(src->size);
  for (size_t i = 0; i < src->size; i++) {
    int found = 0;
    for (size_t j = 0; j < result->size; j++) {
      if (rval_eq(src->items[i], result->items[j])) { found = 1; break; }
    }
    if (!found) list_append_val(result, src->items[i]);
  }
  return ZOX_OBJ(result);
}

static ZoxVal col_chunk(Environment *env, ZoxVal *args, size_t argc) {
  (void)env;
  if (argc != 2 || !zox_is_list(args[0]) || !zox_is_num(args[1])) {
    fprintf(stderr, "collections.chunk: expects (list, number)\n");
    return MK_NIL();
  }
  ListVal *src  = zox_as_list(args[0]);
  size_t   n    = (size_t)zox_as_num(args[1]);
  if (n == 0) { fprintf(stderr, "collections.chunk: size must be > 0\n"); return MK_NIL(); }
  size_t   chunks = (src->size + n - 1) / n;
  ListVal *result = MK_LIST(chunks);
  for (size_t i = 0; i < src->size; i += n) {
    size_t   end   = i + n < src->size ? i + n : src->size;
    ListVal *chunk = MK_LIST(end - i);
    for (size_t j = i; j < end; j++) list_append_val(chunk, src->items[j]);
    ZoxVal cv = ZOX_OBJ(chunk);
    list_append_val(result, cv);
    release(cv);
  }
  return ZOX_OBJ(result);
}

static ZoxVal col_count(Environment *env, ZoxVal *args, size_t argc) {
  (void)env;
  if (argc != 2 || !zox_is_list(args[0])) {
    fprintf(stderr, "collections.count: expects (list, value)\n");
    return MK_NIL();
  }
  ListVal *src = zox_as_list(args[0]);
  double   n   = 0;
  for (size_t i = 0; i < src->size; i++)
    if (rval_eq(src->items[i], args[1])) n++;
  return MK_NUMBER(n);
}

static void group_key_to_string(ZoxVal key_val, char *buf, size_t size) {
  if (zox_is_string(key_val))
    snprintf(buf, size, "%s", zox_as_string(key_val)->value);
  else if (zox_is_num(key_val))
    snprintf(buf, size, "%g", zox_as_num(key_val));
  else if (zox_is_bool(key_val))
    snprintf(buf, size, "%s", zox_as_bool(key_val) ? "true" : "false");
  else
    snprintf(buf, size, "nil");
}

static ZoxVal col_group_by(Environment *env, ZoxVal *args, size_t argc) {
  if (argc != 2 || !zox_is_list(args[0]) || !zox_is_func(args[1])) {
    fprintf(stderr, "collections.group_by: expects (list, function)\n");
    return MK_NIL();
  }
  ListVal    *src  = zox_as_list(args[0]);
  FunctionVal *f   = zox_as_func(args[1]);
  size_t      initial_cap = src->size > 8 ? src->size / 2 : 8;
  DictVal    *dict = MK_DICT(initial_cap);

  for (size_t i = 0; i < src->size; i++) {
    ZoxVal item    = src->items[i];
    ZoxVal fargs[] = {item};
    ZoxVal key_val = zox_call_function(f, env, fargs, 1);

    char key_buf[64];
    const char *key_ptr;
    if (zox_is_string(key_val)) {
      key_ptr = zox_as_string(key_val)->value;
    } else {
      group_key_to_string(key_val, key_buf, sizeof(key_buf));
      key_ptr = key_buf;
    }

    Entry *entry = dict_find_entry(dict, key_ptr);
    if (!entry) {
      ListVal *bucket = MK_LIST(4);
      ZoxVal bv = ZOX_OBJ(bucket);
      dict_set_val(dict, key_ptr, bv);
      list_append_val(bucket, item);
      release(bv);
    } else {
      list_append_val(zox_as_list(entry->value), item);
    }
    release(key_val);
  }
  return ZOX_OBJ(dict);
}

ZOX_MODULE_INIT {
  char *p1[]  = {"value"};
  char *p2[]  = {"a", "b"};
  char *p3[]  = {"start", "end", "step"};

  declare_owned(env, "range",    ZOX_OBJ(MK_FUNCTION(p3, 3, NULL, 0, NULL, col_range)));
  declare_owned(env, "zip",      ZOX_OBJ(MK_FUNCTION(p2, 2, NULL, 0, NULL, col_zip)));
  declare_owned(env, "flatten",  ZOX_OBJ(MK_FUNCTION(p1, 1, NULL, 0, NULL, col_flatten)));
  declare_owned(env, "unique",   ZOX_OBJ(MK_FUNCTION(p1, 1, NULL, 0, NULL, col_unique)));
  declare_owned(env, "chunk",    ZOX_OBJ(MK_FUNCTION(p2, 2, NULL, 0, NULL, col_chunk)));
  declare_owned(env, "count",    ZOX_OBJ(MK_FUNCTION(p2, 2, NULL, 0, NULL, col_count)));
  declare_owned(env, "group_by", ZOX_OBJ(MK_FUNCTION(p2, 2, NULL, 0, NULL, col_group_by)));
}
