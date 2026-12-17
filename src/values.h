#ifndef VALUE_H
#define VALUE_H

#include "ast.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Forward declaration to avoid circular dependency with env.h */
typedef struct Environment Environment;

/* ref_count = -1 -> static singleton, retain/release no-op. */
#define STATIC_REF (-1)

/* Value representation:
   - ZOX_NAN_BOXING=1 (default on 64-bit): 8-byte IEEE-754 NaN-boxed uint64_t.
   - ZOX_NAN_BOXING=0: 16-byte portable C11 tagged struct. */
#ifndef ZOX_NAN_BOXING
#  if defined(__x86_64__) || defined(_M_X64) || defined(__aarch64__) || defined(_M_ARM64)
#    define ZOX_NAN_BOXING 1
#  else
#    define ZOX_NAN_BOXING 0
#  endif
#endif

typedef enum {
  NIL_T,
  NUMBER_T,
  BOOLEAN_T,
  STRING_T,
  FUNCTION_T,
  LIST_T,
  DICT_T,
  TYPE_T,
  STRUCT_T,
  MODULE_T,
  PROCESS_T,
  FILE_T,
  EMPTY_T
} ValueType;

/* Heap object header. Every heap-allocated Zox value starts with `ZoxObj base`. */
typedef struct ZoxObj {
  ValueType type;
  int ref_count;
} ZoxObj;

void free_zox_obj(ZoxObj *obj);

#if ZOX_NAN_BOXING

_Static_assert(sizeof(void *) == 8 && sizeof(double) == 8,
               "ZOX_NAN_BOXING requires 64-bit pointers and IEEE-754 doubles");

/* Bits 62..50 all 1 (0x7ffc...): never produced by hardware FP arithmetic
   (hardware QNaNs set bit 51 and leave bit 50 clear).
   - Sign bit 0: tagged immediates (EMPTY=0, NIL=1, FALSE=2, TRUE=3).
   - Sign bit 1: heap ZoxObj* pointer in bits 49..0.
   - Everything else: raw IEEE-754 double. */
#define ZOX_QNAN       ((uint64_t)0x7ffc000000000000ULL)
#define ZOX_SIGN_BIT   ((uint64_t)0x8000000000000000ULL)
#define ZOX_OBJ_TAG    (ZOX_SIGN_BIT | ZOX_QNAN)
#define ZOX_EMPTY_BITS (ZOX_QNAN | 0ULL)
#define ZOX_NIL_BITS   (ZOX_QNAN | 1ULL)
#define ZOX_FALSE_BITS (ZOX_QNAN | 2ULL)
#define ZOX_TRUE_BITS  (ZOX_QNAN | 3ULL)

typedef uint64_t ZoxVal;

#define ZOX_EMPTY_INIT ZOX_EMPTY_BITS
#define ZOX_EMPTY      ((ZoxVal)ZOX_EMPTY_BITS)
#define ZOX_NIL        ((ZoxVal)ZOX_NIL_BITS)
#define ZOX_FALSE      ((ZoxVal)ZOX_FALSE_BITS)
#define ZOX_TRUE       ((ZoxVal)ZOX_TRUE_BITS)

static inline ZoxVal zox_num(double n) {
  uint64_t bits;
  memcpy(&bits, &n, sizeof(bits));
  if (__builtin_expect((bits & ZOX_QNAN) == ZOX_QNAN, 0)) {
    bits = 0x7ff8000000000000ULL;
  }
  return bits;
}

static inline double zox_as_num(ZoxVal v) {
  double n;
  memcpy(&n, &v, sizeof(n));
  return n;
}

static inline ZoxVal zox_bool(int b) {
  return b ? ZOX_TRUE : ZOX_FALSE;
}

static inline ZoxVal zox_obj(ZoxObj *obj) {
  if (!obj) return ZOX_EMPTY;
  return (ZoxVal)(ZOX_OBJ_TAG | (uint64_t)(uintptr_t)obj);
}

static inline int zox_is_empty(ZoxVal v) { return v == ZOX_EMPTY; }
static inline int zox_is_nil(ZoxVal v)   { return v == ZOX_NIL; }
static inline int zox_is_bool(ZoxVal v)  { return (v | 1ULL) == ZOX_TRUE; }
static inline int zox_as_bool(ZoxVal v)  { return v == ZOX_TRUE; }
static inline int zox_is_num(ZoxVal v)   { return (v & ZOX_QNAN) != ZOX_QNAN; }
static inline int zox_is_obj(ZoxVal v)   { return (v & ZOX_OBJ_TAG) == ZOX_OBJ_TAG; }
static inline ZoxObj *zox_as_obj(ZoxVal v) {
  return (ZoxObj *)(uintptr_t)(v & ~ZOX_OBJ_TAG);
}

static inline ValueType zox_type(ZoxVal v) {
  if (zox_is_num(v)) return NUMBER_T;
  if (zox_is_obj(v)) return zox_as_obj(v)->type;
  if (zox_is_nil(v)) return NIL_T;
  if (zox_is_empty(v)) return EMPTY_T;
  return BOOLEAN_T;
}

static inline int zox_same(ZoxVal a, ZoxVal b) {
  return a == b;
}

#else /* !ZOX_NAN_BOXING: portable 16-byte tagged struct */

typedef struct {
  ValueType type;
  union {
    double num;
    int boolean;
    ZoxObj *obj;
  } as;
} ZoxVal;

#define ZOX_EMPTY_INIT { EMPTY_T, { 0.0 } }
#define ZOX_EMPTY      ((ZoxVal){ EMPTY_T, { 0.0 } })
#define ZOX_NIL        ((ZoxVal){ NIL_T, { 0.0 } })
#define ZOX_FALSE      ((ZoxVal){ BOOLEAN_T, { .boolean = 0 } })
#define ZOX_TRUE       ((ZoxVal){ BOOLEAN_T, { .boolean = 1 } })

static inline ZoxVal zox_num(double n) {
  ZoxVal v;
  v.type = NUMBER_T;
  v.as.num = n;
  return v;
}

static inline double zox_as_num(ZoxVal v) { return v.as.num; }

static inline ZoxVal zox_bool(int b) {
  ZoxVal v;
  v.type = BOOLEAN_T;
  v.as.boolean = b ? 1 : 0;
  return v;
}

static inline ZoxVal zox_obj(ZoxObj *obj) {
  if (!obj) return ZOX_EMPTY;
  ZoxVal v;
  v.type = obj->type;
  v.as.obj = obj;
  return v;
}

static inline int zox_is_empty(ZoxVal v) { return v.type == EMPTY_T; }
static inline int zox_is_nil(ZoxVal v)   { return v.type == NIL_T; }
static inline int zox_is_bool(ZoxVal v)  { return v.type == BOOLEAN_T; }
static inline int zox_as_bool(ZoxVal v)  { return v.as.boolean; }
static inline int zox_is_num(ZoxVal v)   { return v.type == NUMBER_T; }
static inline int zox_is_obj(ZoxVal v)   {
  return v.type >= STRING_T && v.type <= FILE_T;
}
static inline ZoxObj *zox_as_obj(ZoxVal v) { return v.as.obj; }
static inline ValueType zox_type(ZoxVal v) { return v.type; }

static inline int zox_same(ZoxVal a, ZoxVal b) {
  if (a.type != b.type) return 0;
  switch (a.type) {
    case NUMBER_T: {
      uint64_t ba, bb;
      memcpy(&ba, &a.as.num, sizeof(ba));
      memcpy(&bb, &b.as.num, sizeof(bb));
      return ba == bb;
    }
    case BOOLEAN_T: return a.as.boolean == b.as.boolean;
    case NIL_T:
    case EMPTY_T:   return 1;
    default:        return a.as.obj == b.as.obj;
  }
}

#endif /* ZOX_NAN_BOXING */

#define ZOX_OBJ(ptr) zox_obj((ZoxObj *)(ptr))

static inline int zox_is_obj_type(ZoxVal v, ValueType t) {
  return zox_is_obj(v) && zox_as_obj(v)->type == t;
}

static inline int zox_is_unique_obj(ZoxVal v) {
  return zox_is_obj(v) && zox_as_obj(v)->ref_count == 1;
}

static inline ZoxVal MK_NIL(void)        { return ZOX_NIL; }
static inline ZoxVal MK_BOOL(int value)  { return zox_bool(value); }
static inline ZoxVal MK_NUMBER(double n) { return zox_num(n); }

/* Reference counting (primitives and EMPTY are no-ops). */
static inline void retain(ZoxVal val) {
  if (zox_is_obj(val)) {
    ZoxObj *obj = zox_as_obj(val);
    if (obj->ref_count != STATIC_REF) obj->ref_count++;
  }
}

static inline void release(ZoxVal val) {
  if (zox_is_obj(val)) {
    ZoxObj *obj = zox_as_obj(val);
    if (obj->ref_count > 1) obj->ref_count--;
    else if (obj->ref_count != STATIC_REF) free_zox_obj(obj);
  }
}

typedef struct {
  ZoxObj base;
  size_t len;
  char *value;
  char inline_buf[24];
} StringVal;

typedef struct {
  ZoxObj base;
  char **params;
  size_t param_count;
  Stmt **body;
  size_t body_count;
  const char *source_name; /* borrowed from the owning AST or generated C */
  Environment *env;
  ZoxVal (*builtin_func)(Environment *env, ZoxVal *args, size_t arg_count);
  int mutates_arg0; /* builtin updates its first argument in place (e.g. setdefault) */
  /* Body compiled ahead of time by zoxc, or NULL for an interpreted function.
     closure_env is `env`; the callee takes over the caller's reference to
     every argument and binds the parameters itself. */
  ZoxVal (*compiled)(Environment *closure_env, ZoxVal *args);
} FunctionVal;

typedef struct {
  ZoxObj base;
  ZoxVal *items;
  size_t size;
  size_t capacity;
  ZoxVal inline_items[4];
} ListVal;

typedef struct {
  char *key;
  ZoxVal value;
} Entry;

typedef struct {
  ZoxObj base;
  Entry *entries;
  size_t size;
  size_t capacity;
  Entry inline_entries[8];
} DictVal;

typedef struct {
  ZoxObj base;
  uint64_t type_id;
  char *name;
  char **fields;
  size_t field_count;
} TypeVal;

typedef struct {
  ZoxObj base;
  TypeVal *type_def;
  ZoxVal *values;
  ZoxVal inline_values[4];
} StructVal;

typedef struct {
  ZoxObj base;
  Environment *env;
} ModuleVal;

/* Opaque process identity. Copies retain the same handle; the native module
   owns its platform data and supplies the destructor. */
typedef struct {
  ZoxObj base;
  void *handle;
  void (*destroy)(void *handle);
} ProcessVal;

typedef ZoxVal (*NativeFn)(Environment *env, ZoxVal *args, int arg_count);

static inline int zox_is_string(ZoxVal v)   { return zox_is_obj_type(v, STRING_T); }
static inline int zox_is_func(ZoxVal v)     { return zox_is_obj_type(v, FUNCTION_T); }
static inline int zox_is_list(ZoxVal v)     { return zox_is_obj_type(v, LIST_T); }
static inline int zox_is_dict(ZoxVal v)     { return zox_is_obj_type(v, DICT_T); }
static inline int zox_is_type_def(ZoxVal v) { return zox_is_obj_type(v, TYPE_T); }
static inline int zox_is_struct(ZoxVal v)   { return zox_is_obj_type(v, STRUCT_T); }
static inline int zox_is_module(ZoxVal v)   { return zox_is_obj_type(v, MODULE_T); }
static inline int zox_is_process(ZoxVal v)  { return zox_is_obj_type(v, PROCESS_T); }

static inline StringVal   *zox_as_string(ZoxVal v)  { return (StringVal *)zox_as_obj(v); }
static inline FunctionVal *zox_as_func(ZoxVal v)    { return (FunctionVal *)zox_as_obj(v); }
static inline ListVal     *zox_as_list(ZoxVal v)    { return (ListVal *)zox_as_obj(v); }
static inline DictVal     *zox_as_dict(ZoxVal v)    { return (DictVal *)zox_as_obj(v); }
static inline TypeVal     *zox_as_type(ZoxVal v)    { return (TypeVal *)zox_as_obj(v); }
static inline StructVal   *zox_as_struct(ZoxVal v)  { return (StructVal *)zox_as_obj(v); }
static inline ModuleVal   *zox_as_module(ZoxVal v)  { return (ModuleVal *)zox_as_obj(v); }
static inline ProcessVal  *zox_as_process(ZoxVal v) { return (ProcessVal *)zox_as_obj(v); }

StringVal *MK_STRING(const char *str);
FunctionVal *MK_FUNCTION(char **params, size_t param_count, Stmt **body,
                         size_t body_count, Environment *env,
                         ZoxVal (*builtin_func)(Environment *env,
                                                ZoxVal *args,
                                                size_t arg_count));
ZoxVal create_native_fn(char **params, size_t param_count,
                        ZoxVal (*fn)(Environment *env,
                                     ZoxVal *args,
                                     size_t arg_count));

ListVal *MK_LIST(size_t capacity);
DictVal *MK_DICT(size_t capacity);
TypeVal *MK_TYPE(const char *name, char **fields, size_t field_count);
StructVal *MK_STRUCT(TypeVal *type_def, ZoxVal *values);
StructVal *MK_STRUCT_COPY_VALUES(TypeVal *type_def, ZoxVal *values);
ModuleVal *MK_MODULE(Environment *env);
void list_reserve(ListVal *list, size_t capacity);
void dict_reserve(DictVal *dict, size_t capacity);

char *dict_key_to_string(ZoxVal val);
Entry *dict_find_entry(DictVal *dict, const char *key);
ZoxVal dict_get_val(DictVal *dict, const char *key);

const char *type_to_string(ValueType type);

#define MK_NATIVE_FN(params, param_count, fn_ptr) \
  create_native_fn(params, param_count, fn_ptr)

#endif  // VALUE_H
