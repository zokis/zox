/* External Zox module: higher-order functions.
   Compile: make buildlib LIB=functional
   Use:     ~> "./lib/functional.so" { map, filter, reduce, any, all, take, drop, zip_with, pipe }; */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../zox_module.h"

/* zox_call_function supports builtins and pure Zox functions. */
static ZoxVal call1(Environment *env, FunctionVal *f, ZoxVal arg) {
  ZoxVal args[] = {arg};
  return zox_call_function(f, env, args, 1);
}

static ZoxVal call2(Environment *env, FunctionVal *f, ZoxVal a, ZoxVal b) {
  ZoxVal args[] = {a, b};
  return zox_call_function(f, env, args, 2);
}

static ZoxVal fn_map(Environment *env, ZoxVal *args, size_t argc) {
  if (argc != 2 || !zox_is_list(args[0]) || !zox_is_func(args[1])) {
    fprintf(stderr, "functional.map: expects (list, function)\n");
    return MK_NIL();
  }
  ListVal     *src    = zox_as_list(args[0]);
  FunctionVal *f      = zox_as_func(args[1]);
  ListVal     *result = MK_LIST(src->size);
  for (size_t i = 0; i < src->size; i++) {
    ZoxVal mapped = call1(env, f, src->items[i]);
    list_append_val(result, mapped);
    release(mapped);
  }
  return ZOX_OBJ(result);
}

static ZoxVal fn_filter(Environment *env, ZoxVal *args, size_t argc) {
  if (argc != 2 || !zox_is_list(args[0]) || !zox_is_func(args[1])) {
    fprintf(stderr, "functional.filter: expects (list, function)\n");
    return MK_NIL();
  }
  ListVal     *src    = zox_as_list(args[0]);
  FunctionVal *pred   = zox_as_func(args[1]);
  ListVal     *result = MK_LIST(src->size);
  for (size_t i = 0; i < src->size; i++) {
    ZoxVal res = call1(env, pred, src->items[i]);
    int truthy = (zox_is_bool(res) && zox_as_bool(res)) ||
                 (zox_is_num(res)  && zox_as_num(res) != 0);
    release(res);
    if (truthy) list_append_val(result, src->items[i]);
  }
  return ZOX_OBJ(result);
}

static ZoxVal fn_reduce(Environment *env, ZoxVal *args, size_t argc) {
  if (argc != 3 || !zox_is_list(args[0]) || !zox_is_func(args[1])) {
    fprintf(stderr, "functional.reduce: expects (list, function, init)\n");
    return MK_NIL();
  }
  ListVal     *src = zox_as_list(args[0]);
  FunctionVal *f   = zox_as_func(args[1]);
  ZoxVal       acc = args[2]; retain(acc);
  for (size_t i = 0; i < src->size; i++) {
    ZoxVal next = call2(env, f, acc, src->items[i]);
    release(acc);
    acc = next;
  }
  return acc;
}

static ZoxVal fn_any(Environment *env, ZoxVal *args, size_t argc) {
  if (argc != 2 || !zox_is_list(args[0]) || !zox_is_func(args[1])) {
    fprintf(stderr, "functional.any: expects (list, function)\n");
    return MK_NIL();
  }
  ListVal     *src  = zox_as_list(args[0]);
  FunctionVal *pred = zox_as_func(args[1]);
  for (size_t i = 0; i < src->size; i++) {
    ZoxVal res = call1(env, pred, src->items[i]);
    int truthy = (zox_is_bool(res) && zox_as_bool(res)) ||
                 (zox_is_num(res)  && zox_as_num(res) != 0);
    release(res);
    if (truthy) return MK_BOOL(1);
  }
  return MK_BOOL(0);
}

static ZoxVal fn_all(Environment *env, ZoxVal *args, size_t argc) {
  if (argc != 2 || !zox_is_list(args[0]) || !zox_is_func(args[1])) {
    fprintf(stderr, "functional.all: expects (list, function)\n");
    return MK_NIL();
  }
  ListVal     *src  = zox_as_list(args[0]);
  FunctionVal *pred = zox_as_func(args[1]);
  for (size_t i = 0; i < src->size; i++) {
    ZoxVal res = call1(env, pred, src->items[i]);
    int truthy = (zox_is_bool(res) && zox_as_bool(res)) ||
                 (zox_is_num(res)  && zox_as_num(res) != 0);
    release(res);
    if (!truthy) return MK_BOOL(0);
  }
  return MK_BOOL(1);
}

static ZoxVal fn_take(Environment *env, ZoxVal *args, size_t argc) {
  (void)env;
  if (argc != 2 || !zox_is_list(args[0]) || !zox_is_num(args[1])) {
    fprintf(stderr, "functional.take: expects (list, number)\n");
    return MK_NIL();
  }
  ListVal *src    = zox_as_list(args[0]);
  size_t   n      = (size_t)zox_as_num(args[1]);
  if (n > src->size) n = src->size;
  ListVal *result = MK_LIST(n);
  for (size_t i = 0; i < n; i++) list_append_val(result, src->items[i]);
  return ZOX_OBJ(result);
}

static ZoxVal fn_drop(Environment *env, ZoxVal *args, size_t argc) {
  (void)env;
  if (argc != 2 || !zox_is_list(args[0]) || !zox_is_num(args[1])) {
    fprintf(stderr, "functional.drop: expects (list, number)\n");
    return MK_NIL();
  }
  ListVal *src    = zox_as_list(args[0]);
  size_t   n      = (size_t)zox_as_num(args[1]);
  if (n > src->size) n = src->size;
  ListVal *result = MK_LIST(src->size - n);
  for (size_t i = n; i < src->size; i++) list_append_val(result, src->items[i]);
  return ZOX_OBJ(result);
}

static ZoxVal fn_zip_with(Environment *env, ZoxVal *args, size_t argc) {
  if (argc != 3 || !zox_is_list(args[0]) ||
      !zox_is_list(args[1]) || !zox_is_func(args[2])) {
    fprintf(stderr, "functional.zip_with: expects (list, list, function)\n");
    return MK_NIL();
  }
  ListVal     *a      = zox_as_list(args[0]);
  ListVal     *b      = zox_as_list(args[1]);
  FunctionVal *f      = zox_as_func(args[2]);
  size_t       n      = a->size < b->size ? a->size : b->size;
  ListVal     *result = MK_LIST(n);
  for (size_t i = 0; i < n; i++) {
    ZoxVal mapped = call2(env, f, a->items[i], b->items[i]);
    list_append_val(result, mapped);
    release(mapped);
  }
  return ZOX_OBJ(result);
}

static ZoxVal fn_pipe(Environment *env, ZoxVal *args, size_t argc) {
  if (argc != 2 || !zox_is_list(args[1])) {
    fprintf(stderr, "functional.pipe: expects (value, list_of_functions)\n");
    return MK_NIL();
  }
  ListVal *fns = zox_as_list(args[1]);
  ZoxVal   acc = args[0]; retain(acc);
  for (size_t i = 0; i < fns->size; i++) {
    if (!zox_is_func(fns->items[i])) {
      fprintf(stderr, "functional.pipe: all elements must be functions\n");
      release(acc);
      return MK_NIL();
    }
    FunctionVal *f    = zox_as_func(fns->items[i]);
    ZoxVal       next = call1(env, f, acc);
    release(acc);
    acc = next;
  }
  return acc;
}

ZOX_MODULE_INIT {
  char *p2[]  = {"a", "b"};
  char *p3[]  = {"a", "b", "f"};
  char *pp[]  = {"value", "fns"};
  char *pr[]  = {"lst", "f", "init"};

  declare_owned(env, "map",      ZOX_OBJ(MK_FUNCTION(p2, 2, NULL, 0, NULL, fn_map)));
  declare_owned(env, "filter",   ZOX_OBJ(MK_FUNCTION(p2, 2, NULL, 0, NULL, fn_filter)));
  declare_owned(env, "reduce",   ZOX_OBJ(MK_FUNCTION(pr, 3, NULL, 0, NULL, fn_reduce)));
  declare_owned(env, "any",      ZOX_OBJ(MK_FUNCTION(p2, 2, NULL, 0, NULL, fn_any)));
  declare_owned(env, "all",      ZOX_OBJ(MK_FUNCTION(p2, 2, NULL, 0, NULL, fn_all)));
  declare_owned(env, "take",     ZOX_OBJ(MK_FUNCTION(p2, 2, NULL, 0, NULL, fn_take)));
  declare_owned(env, "drop",     ZOX_OBJ(MK_FUNCTION(p2, 2, NULL, 0, NULL, fn_drop)));
  declare_owned(env, "zip_with", ZOX_OBJ(MK_FUNCTION(p3, 3, NULL, 0, NULL, fn_zip_with)));
  declare_owned(env, "pipe",     ZOX_OBJ(MK_FUNCTION(pp, 2, NULL, 0, NULL, fn_pipe)));
}
