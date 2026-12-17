/* Builtin functions registration. */
#include "builtins.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "env.h"
#include "eval.h"
#include "global.h"
#include "values.h"
#include "zox_alloc.h"

extern char *runtime_value_to_string(ZoxVal val);

static char *builtin_key_arg(ZoxVal arg, int *should_free) {
  if (zox_is_string(arg)) {
    *should_free = 0;
    return zox_as_string(arg)->value;
  }
  *should_free = 1;
  char *key = dict_key_to_string(arg);
  if (!key) error("Dict key must be convertible to string.");
  return key;
}

static ZoxVal result_dict_with_key(const char *key, ZoxVal value) {
  DictVal *res = MK_DICT(1);
  dict_set_val(res, key, value);
  return ZOX_OBJ(res);
}

static ZoxVal result_lookup_or_default(ZoxVal arg, const char *key, ZoxVal default_val) {
  if (!zox_is_dict(arg)) return default_val;
  ZoxVal val = dict_get_val(zox_as_dict(arg), key);
  return zox_is_empty(val) ? default_val : val;
}

ZoxVal builtin_sum(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  if (!zox_is_list(args[0]))
    error("The 'sum' function expects exactly one list argument.");

  ListVal *list = zox_as_list(args[0]);
  double   total = 0;
  for (size_t i = 0; i < list->size; i++) {
    if (!zox_is_num(list->items[i]))
      error("The 'sum' function only supports lists of numbers.");
    total += zox_as_num(list->items[i]);
  }
  return MK_NUMBER(total);
}

static ZoxVal find_in_list(ListVal *list, ZoxVal target) {
  for (size_t i = 0; i < list->size; i++) {
    if (compare_runtimeval(list->items[i], target))
      return MK_NUMBER((double)i);
  }
  return MK_NUMBER(-1.0);
}

static ZoxVal find_in_string(StringVal *str, ZoxVal target) {
  if (!zox_is_string(target))
    error("The 'find' function on a string expects a string search value.");
  const char *haystack = str->value;
  const char *needle   = zox_as_string(target)->value;
  const char *pos = strstr(haystack, needle);
  if (pos) return MK_NUMBER((double)(pos - haystack));
  return MK_NUMBER(-1.0);
}

ZoxVal builtin_find(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  if (zox_is_list(args[0])) {
    return find_in_list(zox_as_list(args[0]), args[1]);
  } else if (zox_is_string(args[0])) {
    return find_in_string(zox_as_string(args[0]), args[1]);
  } else {
    error("The 'find' function is only supported for lists and strings.");
  }
  return MK_NUMBER(-1.0);
}

ZoxVal builtin_keys(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  if (!zox_is_dict(args[0]))
    error("The 'keys' function expects exactly one dictionary argument.");

  return ZOX_OBJ(dict_to_keys(zox_as_dict(args[0])));
}

ZoxVal builtin_values(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  if (!zox_is_dict(args[0]))
    error("The 'values' function expects exactly one dictionary argument.");

  DictVal *dict = zox_as_dict(args[0]);
  ListVal *vals = MK_LIST(dict->size);
  for (size_t i = 0; i < dict->capacity; i++) {
    if (dict->entries[i].key != NULL) {
      vals->items[vals->size++] = dict->entries[i].value;
      retain(dict->entries[i].value);
    }
  }
  return ZOX_OBJ(vals);
}

ZoxVal builtin_has_key(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  if (!zox_is_dict(args[0]))
    error("The 'has_key' function expects a dictionary and a string key.");

  int should_free;
  char *key = builtin_key_arg(args[1], &should_free);
  ZoxVal result = MK_BOOL(dict_find_entry(zox_as_dict(args[0]), key) != NULL);
  if (should_free) zox_free_buf(ZOX_BUF_DICT_KEY, key);
  return result;
}

ZoxVal builtin_get(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  if (!zox_is_dict(args[0]))
    error("The 'get' function expects a dictionary and a string key.");

  int should_free;
  char *key = builtin_key_arg(args[1], &should_free);
  ZoxVal val = dict_get_val(zox_as_dict(args[0]), key);
  if (should_free) zox_free_buf(ZOX_BUF_DICT_KEY, key);
  return zox_is_empty(val) ? MK_NIL() : val;
}

ZoxVal builtin_setdefault(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  if (!zox_is_dict(args[0]))
    error("The 'setdefault' function expects a dictionary, a key, and a default value.");

  int should_free;
  char *key = builtin_key_arg(args[1], &should_free);
  DictVal *dict = zox_as_dict(args[0]);
  ZoxVal val = dict_get_val(dict, key);
  if (zox_is_empty(val)) {
    dict_set_val(dict, key, args[2]);
    val = args[2];
    retain(val);
  }
  if (should_free) zox_free_buf(ZOX_BUF_DICT_KEY, key);
  return val;
}

ZoxVal builtin_len(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  switch (zox_type(args[0])) {
  case LIST_T:   return MK_NUMBER((double)zox_as_list(args[0])->size);
  case DICT_T:   return MK_NUMBER((double)zox_as_dict(args[0])->size);
  case STRUCT_T: return MK_NUMBER((double)zox_as_struct(args[0])->type_def->field_count);
  case STRING_T: return MK_NUMBER((double)strlen(zox_as_string(args[0])->value));
  default:       error("len() is only supported for lists, dictionaries, and strings.");
  }
  return MK_NIL();
}

void _builtin_print_value(Environment *env, ZoxVal *args, size_t arg_count, int newline) {
  (void)env;
  for (size_t i = 0; i < arg_count; i++) {
    char *str = runtime_value_to_string(args[i]);
    if (str) {
      printf("%s", str);
      zox_free_buf(ZOX_BUF_TEMP, str);
    } else {
      printf("nil");
    }
    if (i < arg_count - 1) printf(" ");
  }
  if (newline) printf("\n");
}

ZoxVal builtin_println_value(Environment *env, ZoxVal *args, size_t arg_count) {
  _builtin_print_value(env, args, arg_count, 1);
  return MK_NIL();
}

ZoxVal builtin_typeof(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  if (zox_is_struct(args[0])) {
    StructVal *sv = zox_as_struct(args[0]);
    char buf[256];
    snprintf(buf, sizeof(buf), "type<%s>", sv->type_def->name);
    return ZOX_OBJ(MK_STRING(buf));
  }
  return ZOX_OBJ(MK_STRING(type_to_string(zox_type(args[0]))));
}

static ZoxVal copy_list(ListVal *old) {
  ListVal *new = MK_LIST(old->size);
  for (size_t i = 0; i < old->size; i++) {
    new->items[i] = old->items[i];
    retain(new->items[i]);
  }
  new->size = old->size;
  return ZOX_OBJ(new);
}

static ZoxVal copy_dict(DictVal *old) {
  DictVal *new = MK_DICT(old->capacity);
  for (size_t i = 0; i < old->capacity; i++) {
    if (old->entries[i].key) {
      dict_set_val(new, old->entries[i].key, old->entries[i].value);
    }
  }
  return ZOX_OBJ(new);
}

static ZoxVal copy_struct(StructVal *old) {
  size_t count = old->type_def->field_count;
  ZoxVal inline_values[4];
  ZoxVal *values = count <= 4
      ? inline_values
      : zox_alloc_buf(
          ZOX_BUF_STRUCT_VALUES, sizeof(ZoxVal) * count,
          "struct copy values");
  for (size_t i = 0; i < old->type_def->field_count; i++) {
    values[i] = old->values[i];
    retain(values[i]);
  }
  ZoxVal copy = ZOX_OBJ(MK_STRUCT_COPY_VALUES(old->type_def, values));
  if (count > 4) {
    zox_free_buf(ZOX_BUF_STRUCT_VALUES, values);
  }
  return copy;
}

ZoxVal builtin_copy(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  ZoxVal val = args[0];
  switch (zox_type(val)) {
    case LIST_T:   return copy_list(zox_as_list(val));
    case DICT_T:   return copy_dict(zox_as_dict(val));
    case STRUCT_T: return copy_struct(zox_as_struct(val));
    default:       retain(val); return val;
  }
}

ZoxVal builtin_random(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)args; (void)arg_count;
  return MK_NUMBER((double)rand() / (double)RAND_MAX);
}

ZoxVal builtin_random_int(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  if (!zox_is_num(args[0]) || !zox_is_num(args[1]))
    error("random_int(min, max) expects two numbers");
  int min = (int)zox_as_num(args[0]);
  int max = (int)zox_as_num(args[1]);
  if (min > max) error("min cannot be greater than max in random_int");
  return MK_NUMBER((double)(min + rand() % (max - min + 1)));
}

ZoxVal builtin_print_value(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)arg_count;
  _builtin_print_value(env, args, 1, 0);
  return MK_NIL();
}

ZoxVal builtin_ok(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  return result_dict_with_key("ok", args[0]);
}

ZoxVal builtin_err(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  return result_dict_with_key("err", args[0]);
}

ZoxVal builtin_is_ok(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  if (!zox_is_dict(args[0])) return MK_BOOL(0);
  return MK_BOOL(dict_find_entry(zox_as_dict(args[0]), "ok") != NULL);
}

ZoxVal builtin_is_err(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  if (!zox_is_dict(args[0])) return MK_BOOL(0);
  return MK_BOOL(dict_find_entry(zox_as_dict(args[0]), "err") != NULL);
}

ZoxVal builtin_get_ok(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  return result_lookup_or_default(args[0], "ok", MK_NIL());
}

ZoxVal builtin_get_err(Environment *env, ZoxVal *args, size_t arg_count) {
  (void)env; (void)arg_count;
  return result_lookup_or_default(args[0], "err", MK_NIL());
}

static char *no_params[]     = {NULL};
static char *single_param[]  = {"value"};
static char *double_param[]  = {"param1", "param2"};
static char *triple_param[]  = {"param1", "param2", "param3"};

static void register_collection_builtins(Environment *env) {
  declare_owned(env, "keys", ZOX_OBJ(MK_FUNCTION(single_param, 1, NULL, 0, NULL, builtin_keys)));
  declare_owned(env, "values", ZOX_OBJ(MK_FUNCTION(single_param, 1, NULL, 0, NULL, builtin_values)));
  declare_owned(env, "has_key", ZOX_OBJ(MK_FUNCTION(double_param, 2, NULL, 0, NULL, builtin_has_key)));
  declare_owned(env, "get", ZOX_OBJ(MK_FUNCTION(double_param, 2, NULL, 0, NULL, builtin_get)));
  FunctionVal *setdefault_fn = MK_FUNCTION(triple_param, 3, NULL, 0, NULL, builtin_setdefault);
  setdefault_fn->mutates_arg0 = 1; /* writes the default into the caller's dict */
  declare_owned(env, "setdefault", ZOX_OBJ(setdefault_fn));
  declare_owned(env, "len", ZOX_OBJ(MK_FUNCTION(single_param, 1, NULL, 0, NULL, builtin_len)));
  declare_owned(env, "sum", ZOX_OBJ(MK_FUNCTION(single_param, 1, NULL, 0, NULL, builtin_sum)));
  declare_owned(env, "find", ZOX_OBJ(MK_FUNCTION(double_param, 2, NULL, 0, NULL, builtin_find)));
}

static void register_io_builtins(Environment *env) {
  declare_owned(env, "print", ZOX_OBJ(MK_FUNCTION(single_param, 1, NULL, 0, NULL, builtin_print_value)));
  declare_owned(env, "println", ZOX_OBJ(MK_FUNCTION(single_param, 1, NULL, 0, NULL, builtin_println_value)));
}

static void register_utility_builtins(Environment *env) {
  declare_owned(env, "random_int", ZOX_OBJ(MK_FUNCTION(double_param, 2, NULL, 0, NULL, builtin_random_int)));
  declare_owned(env, "random", ZOX_OBJ(MK_FUNCTION(no_params, 0, NULL, 0, NULL, builtin_random)));
  declare_owned(env, "typeof", ZOX_OBJ(MK_FUNCTION(single_param, 1, NULL, 0, NULL, builtin_typeof)));
  declare_owned(env, "copy", ZOX_OBJ(MK_FUNCTION(single_param, 1, NULL, 0, NULL, builtin_copy)));
}

static void register_result_builtins(Environment *env) {
  declare_owned(env, "ok", ZOX_OBJ(MK_FUNCTION(single_param, 1, NULL, 0, NULL, builtin_ok)));
  declare_owned(env, "err", ZOX_OBJ(MK_FUNCTION(single_param, 1, NULL, 0, NULL, builtin_err)));
  declare_owned(env, "is_ok", ZOX_OBJ(MK_FUNCTION(single_param, 1, NULL, 0, NULL, builtin_is_ok)));
  declare_owned(env, "is_err", ZOX_OBJ(MK_FUNCTION(single_param, 1, NULL, 0, NULL, builtin_is_err)));
  declare_owned(env, "get_ok", ZOX_OBJ(MK_FUNCTION(single_param, 1, NULL, 0, NULL, builtin_get_ok)));
  declare_owned(env, "get_err", ZOX_OBJ(MK_FUNCTION(single_param, 1, NULL, 0, NULL, builtin_get_err)));
}

void register_builtins(Environment *env) {
  register_collection_builtins(env);
  register_io_builtins(env);
  register_utility_builtins(env);
  register_result_builtins(env);
}
