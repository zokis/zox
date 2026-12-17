/* Runtime support for binaries produced by zoxc. See zox_rt.h. */
#include "zox_rt.h"

#include "builtins.h"
#include "native_modules.h"

ExecutionContext global_context = {0};

/* ---- Control flow -------------------------------------------------------- */

void zrt_return(ZoxVal v) {
  cf_set_return(zox_is_empty(v) ? MK_NIL() : v);
}

ZoxVal zrt_make_result(ZoxVal v, const char *key) {
  if (zox_is_empty(v)) v = MK_NIL();
  DictVal *res = MK_DICT(1);
  dict_set_val(res, key, v);
  release(v);
  return ZOX_OBJ(res);
}

void zrt_result_return(ZoxVal v, const char *key) {
  cf_set_return(zrt_make_result(v, key));
}

ZoxVal zrt_unwrap(ZoxVal v) {
  if (!zox_is_dict(v)) error("Unwrap operator !? expects a result dictionary {ok: v} or {err: v}.");
  DictVal *d = zox_as_dict(v);
  ZoxVal err_val = dict_get_val(d, "err");
  if (!zox_is_empty(err_val)) {
    /* Propagate early return: the value IS the result dict. */
    cf_set_return(v);
    release(err_val);
    return MK_NIL();
  }
  ZoxVal ok_val = dict_get_val(d, "ok");
  if (zox_is_empty(ok_val)) error("Unwrap operator !? expects a result dictionary with 'ok' or 'err' key.");
  release(v);
  return ok_val;
}

int zrt_match(ZoxVal target, ZoxVal cond) {
  return zox_is_bool(cond) ? zox_as_bool(cond) : compare_runtimeval(target, cond);
}

/* ---- Values and operators ------------------------------------------------ */

ZoxVal zrt_unary_op(ZoxVal v, int vo, const char *op) {
  if (!zox_is_num(v)) error("Unary operator not applicable to non-number type");
  double result = zox_as_num(v);
  if (strcmp(op, "-") == 0) result = -result;
  if (vo) release(v);
  return MK_NUMBER(result);
}

ZoxVal zrt_binop(ZoxVal lhs, ZoxVal rhs, int lo, int ro, const char *op) {
  ZoxVal result;
  /* A temporary nobody else holds can absorb the right side instead of copying.
     A borrowed operand is shared with its variable, so it never qualifies. */
  if (lo && zox_is_unique_obj(lhs) && zox_type(lhs) == zox_type(rhs) && !strcmp(op, "+") &&
      (zox_is_list(lhs) || zox_is_dict(lhs))) {
    result = eval_concat_into_owned(lhs, rhs);
  } else {
    result = eval_binary_expr_evaluated(lhs, rhs, op);
  }
  if (lo) release(lhs);
  if (ro) release(rhs);
  return result;
}

ZoxVal zrt_append_place(ZoxVal *slot, ZoxVal rhs, const char *op) {
  if (zox_is_list(*slot)) slot_make_unique(slot);
  ZoxVal lhs = *slot;
  retain(lhs);
  ZoxVal result = eval_binary_expr_evaluated(lhs, rhs, op);
  release(lhs);
  release(rhs);
  return result;
}

ZoxVal zrt_append_value(ZoxVal lhs, ZoxVal rhs, const char *op) {
  if (zox_is_list(lhs)) slot_make_unique(&lhs);
  ZoxVal result = eval_binary_expr_evaluated(lhs, rhs, op);
  release(lhs);
  release(rhs);
  return result;
}

/* ---- Collections --------------------------------------------------------- */

void zrt_dict_literal_set(DictVal *dict, ZoxVal key, ZoxVal value) {
  char *owned_key = NULL;
  const char *key_str = dict_key_borrow(key, &owned_key);
  if (key_str == NULL) error("Dict key must be convertible to a string.\n");
  dict_set_val(dict, key_str, value);
  if (owned_key) zox_free_buf(ZOX_BUF_DICT_KEY, owned_key);
}

int zrt_index_idx(ZoxVal coll, ZoxVal start, int is_slice) {
  ValueType ct = zox_type(coll);
  if (ct != LIST_T && ct != STRING_T && ct != STRUCT_T) {
    error("Attempted to index a non-collection value.\n");
  }
  if (!zox_is_num(start)) error("Start index must be a number.\n");
  if (is_slice && ct == STRUCT_T) error("Slicing not supported for structs.");
  return (int)zox_as_num(start);
}

int zrt_num_int(ZoxVal v) {
  return (int)zox_as_num(v);
}

ZoxVal zrt_index_get(ZoxVal coll, int start) {
  switch (zox_type(coll)) {
    case STRING_T: {
      StringVal *str = zox_as_string(coll);
      if (start < 0) start = strlen(str->value) + start;
      if (start < 0 || start >= (int)strlen(str->value)) error("String index out of bounds.\n");
      char single_char[2] = {str->value[start], '\0'};
      return ZOX_OBJ(MK_STRING(single_char));
    }
    case STRUCT_T: {
      StructVal *sv = zox_as_struct(coll);
      if (start < 0 || (size_t)start >= sv->type_def->field_count) error("Struct index out of bounds.");
      retain(sv->values[start]);
      return sv->values[start];
    }
    default: {
      ListVal *list = zox_as_list(coll);
      if (start < 0) start = list->size + start;
      if (start < 0 || start >= (int)list->size) error("List index out of bounds.\n");
      retain(list->items[start]);
      return list->items[start];
    }
  }
}

ZoxVal zrt_slice(ZoxVal coll, int start, int has_end, int end) {
  if (zox_is_string(coll)) {
    StringVal *str = zox_as_string(coll);
    if (!has_end) end = strlen(str->value);
    return get_string_slice(str, start, end);
  }
  ListVal *list = zox_as_list(coll);
  if (!has_end) end = list->size;
  return get_list_slice(list, start, end);
}

ZoxVal zrt_dict_get(ZoxVal dict, ZoxVal key) {
  char *owned_key = NULL;
  const char *key_str = dict_key_borrow(key, &owned_key);
  if (key_str == NULL) error("Dict key must be convertible to a string.\n");
  ZoxVal result = dict_get_val(zox_as_dict(dict), key_str);
  if (owned_key) zox_free_buf(ZOX_BUF_DICT_KEY, owned_key);
  if (zox_is_empty(result)) return MK_NIL();
  return result;
}

ZoxVal zrt_member_get(ZoxVal obj, const char *member) {
  if (!zox_is_struct(obj)) {
    fprintf(stderr, "DEBUG: Member access '%s' on non-struct type: %s\n",
            member, type_to_string(zox_type(obj)));
    error("Accessing member of non-struct value.");
  }

  StructVal *sv = zox_as_struct(obj);
  for (size_t i = 0; i < sv->type_def->field_count; i++) {
    if (strcmp(sv->type_def->fields[i], member) == 0) {
      retain(sv->values[i]);
      return sv->values[i];
    }
  }

  char error_msg[100];
  snprintf(error_msg, sizeof(error_msg), "Struct 'type<%s>' has no field '%s'.",
           sv->type_def->name, member);
  error(error_msg);
  return MK_NIL();
}

/* ---- Writes -------------------------------------------------------------- */

int zrt_index_num(ZoxVal v) {
  if (!zox_is_num(v)) error("Index must be a number.\n");
  return (int)zox_as_num(v);
}

char *zrt_key_string(ZoxVal v) {
  char *key = dict_key_to_string(v);
  if (key == NULL) error("Dict key must be convertible to a string.\n");
  return key;
}

ZoxVal *zrt_dict_slot(ZoxVal dict, char *key) {
  if (!zox_is_dict(dict)) error("Attempted to key a non-dict value.\n");
  Entry *entry = dict_find_entry(zox_as_dict(dict), key);
  zox_free_buf(ZOX_BUF_DICT_KEY, key);
  if (entry == NULL) error("Dict key not found in assignment target.\n");
  return &entry->value;
}

ZoxVal *zrt_dict_slot_cstr(ZoxVal dict, const char *key) {
  if (!zox_is_dict(dict)) error("Attempted to key a non-dict value.\n");
  Entry *entry = dict_find_entry(zox_as_dict(dict), key);
  if (entry == NULL) error("Dict key not found in assignment target.\n");
  return &entry->value;
}

void zrt_dict_store(ZoxVal target, char *key, ZoxVal value,
                    const char *error_message) {
  if (!zox_is_dict(target)) error(error_message);
  dict_set_val(zox_as_dict(target), key, value);
  zox_free_buf(ZOX_BUF_DICT_KEY, key);
}

void zrt_check_index_target(ZoxVal target) {
  if (!zox_is_list(target) && !zox_is_struct(target))
    error("Attempted to index-assign a non-collection value.\n");
}

/* ---- Functions ----------------------------------------------------------- */

ZoxVal zrt_func_def(Environment *env, const char *name, char **params,
                    size_t param_count, ZoxCompiledFn compiled) {
  FunctionVal *func_val = MK_FUNCTION(params, param_count, NULL, 0, env, NULL);
  func_val->compiled = compiled;
  /* Lets a local function call itself; a capture never owns its function. */
  capture_set_self(func_val->env, name, (ZoxObj *)func_val);
  ZoxVal fv = ZOX_OBJ(func_val);
  declare_var(env, name, fv);
  return fv;
}

int zrt_call_prepare_slow(ZoxVal callee, size_t arg_count) {
  if (zox_is_type_def(callee)) {
    if (arg_count != zox_as_type(callee)->field_count) {
      error("Struct constructor argument count mismatch.");
    }
    return 0;
  }

  if (!zox_is_func(callee)) error("Attempted to call a non-function value.\n");
  FunctionVal *func = zox_as_func(callee);

  if (arg_count != func->param_count) {
    char error_message[100];
    snprintf(error_message, sizeof(error_message),
             "Function expected %zu arguments but got %zu.\n",
             func->param_count, arg_count);
    error(error_message);
  }
  return func->builtin_func != NULL && func->mutates_arg0;
}

ZoxVal zrt_call_slow(ZoxVal callee, Environment *env, ZoxVal *args,
                     size_t arg_count, int arg0_is_place) {
  ZoxVal result;
  if (zox_is_type_def(callee)) {
    result = ZOX_OBJ(MK_STRUCT_COPY_VALUES(zox_as_type(callee), args));
  } else {
    FunctionVal *func = zox_as_func(callee);
    if (func->builtin_func != NULL && func->mutates_arg0 && arg_count > 0 && !arg0_is_place) {
      slot_make_unique(&args[0]);
    }
    result = zox_call_function_owned(func, env, args, arg_count);
  }
  release(callee); /* kept alive for the whole call */
  return result;
}

/* ---- Program entry ------------------------------------------------------- */

/* Used by the run-time import of a .zo module that was not compiled in. */
void run_program(Program *program, Environment *env) {
  ZoxVal result = eval_program(program, env);
  release(result);
}

static void declare_const(Environment *env, const char *name, ZoxVal val) {
  declare_var(env, name, val);
  release(val);
}

int main(int argc, char **argv) {
  zox_argc = argc;
  zox_argv = argv;
  global_context.is_repl = 0;

  Environment *env = create_environment(NULL, "global");
  env->is_toplevel = 1;
  builtins_env = env;
  register_builtins(env);
  declare_const(env, "nil",   MK_NIL());
  declare_const(env, "true",  MK_BOOL(1));
  declare_const(env, "false", MK_BOOL(0));
  declare_const(env, "PI",    MK_NUMBER(3.14159265359));

  zox_main(env);

  break_env_cycles(env);
  process_cleanup_all();
  zox_alloc_cleanup();
  return 0;
}
