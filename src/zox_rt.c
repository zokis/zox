/* Runtime support for binaries produced by zoxc. See zox_rt.h. */
#include "zox_rt.h"

#include "builtins.h"

ExecutionContext global_context = {0};

/* ---- Control flow -------------------------------------------------------- */

void zrt_return(RuntimeVal *v) {
  cf_set_return(v ? v : (RuntimeVal *)MK_NIL());
}

void zrt_result_return(RuntimeVal *v, const char *key) {
  if (!v) v = (RuntimeVal *)MK_NIL();
  DictVal *res = MK_DICT(1);
  dict_set_val(res, key, v);
  cf_set_return((RuntimeVal *)res);
  release(v);
}

RuntimeVal *zrt_unwrap(RuntimeVal *v) {
  if (v->type != DICT_T) error("Unwrap operator !? expects a result dictionary {ok: v} or {err: v}.");
  DictVal *d = (DictVal *)v;
  RuntimeVal *err_val = dict_get_val(d, "err");
  if (err_val) {
    /* Propagate early return: the value IS the result dict. */
    cf_set_return(v);
    release(err_val);
    return (RuntimeVal *)MK_NIL();
  }
  RuntimeVal *ok_val = dict_get_val(d, "ok");
  if (!ok_val) error("Unwrap operator !? expects a result dictionary with 'ok' or 'err' key.");
  release(v);
  return ok_val;
}

int zrt_match(RuntimeVal *target, RuntimeVal *cond) {
  return cond->type == BOOLEAN_T ? ((BooleanVal *)cond)->value
                                 : compare_runtimeval(target, cond);
}

/* ---- Values and operators ------------------------------------------------ */

RuntimeVal *zrt_unary_op(RuntimeVal *v, int vo, const char *op) {
  if (v->type != NUMBER_T) error("Unary operator not applicable to non-number type");
  double result = ((NumberVal *)v)->value;
  if (strcmp(op, "-") == 0) result = -result;
  if (vo) release(v);
  return (RuntimeVal *)MK_NUMBER(result);
}

RuntimeVal *zrt_binop(RuntimeVal *lhs, RuntimeVal *rhs, int lo, int ro, const char *op) {
  RuntimeVal *result;
  /* A temporary nobody else holds can absorb the right side instead of copying.
     A borrowed operand is shared with its variable, so it never qualifies. */
  if (lo && lhs->ref_count == 1 && lhs->type == rhs->type && !strcmp(op, "+") &&
      (lhs->type == LIST_T || lhs->type == DICT_T)) {
    result = eval_concat_into_owned(lhs, rhs);
  } else {
    result = eval_binary_expr_evaluated(lhs, rhs, op);
  }
  if (lo) release(lhs);
  if (ro) release(rhs);
  return result;
}

RuntimeVal *zrt_append_place(RuntimeVal **slot, RuntimeVal *rhs, const char *op) {
  if ((*slot)->type == LIST_T) slot_make_unique(slot);
  RuntimeVal *lhs = *slot;
  retain(lhs);
  RuntimeVal *result = eval_binary_expr_evaluated(lhs, rhs, op);
  release(lhs);
  release(rhs);
  return result;
}

RuntimeVal *zrt_append_value(RuntimeVal *lhs, RuntimeVal *rhs, const char *op) {
  if (lhs->type == LIST_T) slot_make_unique(&lhs);
  RuntimeVal *result = eval_binary_expr_evaluated(lhs, rhs, op);
  release(lhs);
  release(rhs);
  return result;
}

/* ---- Collections --------------------------------------------------------- */

void zrt_dict_literal_set(DictVal *dict, RuntimeVal *key, RuntimeVal *value) {
  char *key_str = dict_key_to_string(key);
  if (key_str == NULL) error("Dict key must be convertible to a string.\n");
  dict_set_val(dict, key_str, value);
  zox_free_buf(ZOX_BUF_DICT_KEY, key_str);
}

int zrt_index_idx(RuntimeVal *coll, RuntimeVal *start, int is_slice) {
  if (coll->type != LIST_T && coll->type != STRING_T && coll->type != STRUCT_T) {
    error("Attempted to index a non-collection value.\n");
  }
  if (start->type != NUMBER_T) error("Start index must be a number.\n");
  if (is_slice && coll->type == STRUCT_T) error("Slicing not supported for structs.");
  return (int)((NumberVal *)start)->value;
}

int zrt_num_int(RuntimeVal *v) {
  return (int)((NumberVal *)v)->value;
}

RuntimeVal *zrt_index_get(RuntimeVal *coll, int start) {
  switch (coll->type) {
    case STRING_T: {
      StringVal *str = (StringVal *)coll;
      if (start < 0) start = strlen(str->value) + start;
      if (start < 0 || start >= (int)strlen(str->value)) error("String index out of bounds.\n");
      char single_char[2] = {str->value[start], '\0'};
      return (RuntimeVal *)MK_STRING(single_char);
    }
    case STRUCT_T: {
      StructVal *sv = (StructVal *)coll;
      if (start < 0 || (size_t)start >= sv->type_def->field_count) error("Struct index out of bounds.");
      retain(sv->values[start]);
      return sv->values[start];
    }
    default: {
      ListVal *list = (ListVal *)coll;
      if (start < 0) start = list->size + start;
      if (start < 0 || start >= (int)list->size) error("List index out of bounds.\n");
      retain(list->items[start]);
      return list->items[start];
    }
  }
}

RuntimeVal *zrt_slice(RuntimeVal *coll, int start, int has_end, int end) {
  if (coll->type == STRING_T) {
    StringVal *str = (StringVal *)coll;
    if (!has_end) end = strlen(str->value);
    return get_string_slice(str, start, end);
  }
  ListVal *list = (ListVal *)coll;
  if (!has_end) end = list->size;
  return get_list_slice(list, start, end);
}

void zrt_check_dict(RuntimeVal *v) {
  if (v->type != DICT_T) error("Attempted to key a non-dict value.\n");
}

RuntimeVal *zrt_dict_get(RuntimeVal *dict, RuntimeVal *key) {
  char *key_str = dict_key_to_string(key);
  if (key_str == NULL) error("Dict key must be convertible to a string.\n");
  RuntimeVal *result = dict_get_val((DictVal *)dict, key_str);
  zox_free_buf(ZOX_BUF_DICT_KEY, key_str);
  if (result == NULL) return (RuntimeVal *)MK_NIL();
  return result;
}

RuntimeVal *zrt_member_get(RuntimeVal *obj, const char *member) {
  if (obj->type != STRUCT_T) {
    fprintf(stderr, "DEBUG: Member access '%s' on non-struct type: %s\n",
            member, type_to_string(obj->type));
    error("Accessing member of non-struct value.");
  }

  StructVal *sv = (StructVal *)obj;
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
  return (RuntimeVal *)MK_NIL();
}

/* ---- Writes -------------------------------------------------------------- */

int zrt_index_num(RuntimeVal *v) {
  if (v->type != NUMBER_T) error("Index must be a number.\n");
  return (int)((NumberVal *)v)->value;
}

char *zrt_key_string(RuntimeVal *v) {
  char *key = dict_key_to_string(v);
  if (key == NULL) error("Dict key must be convertible to a string.\n");
  return key;
}

RuntimeVal **zrt_dict_slot(RuntimeVal *dict, char *key) {
  if (dict->type != DICT_T) error("Attempted to key a non-dict value.\n");
  Entry *entry = dict_find_entry((DictVal *)dict, key);
  zox_free_buf(ZOX_BUF_DICT_KEY, key);
  if (entry == NULL) error("Dict key not found in assignment target.\n");
  return &entry->value;
}

void zrt_dict_store(RuntimeVal *target, char *key, RuntimeVal *value,
                    const char *error_message) {
  if (target->type != DICT_T) error(error_message);
  dict_set_val((DictVal *)target, key, value);
  zox_free_buf(ZOX_BUF_DICT_KEY, key);
}

void zrt_check_index_target(RuntimeVal *target) {
  if (target->type != LIST_T && target->type != STRUCT_T)
    error("Attempted to index-assign a non-collection value.\n");
}

/* ---- Functions ----------------------------------------------------------- */

RuntimeVal *zrt_func_def(Environment *env, const char *name, char **params,
                         size_t param_count, ZoxCompiledFn compiled) {
  FunctionVal *func_val = MK_FUNCTION(params, param_count, NULL, 0, env, NULL);
  func_val->compiled = compiled;
  /* Lets a local function call itself; a capture never owns its function. */
  capture_set_self(func_val->env, name, (RuntimeVal *)func_val);
  declare_var(env, name, (RuntimeVal *)func_val);
  return (RuntimeVal *)func_val;
}

int zrt_call_prepare(RuntimeVal *callee, size_t arg_count) {
  if (callee->type == TYPE_T) {
    if (arg_count != ((TypeVal *)callee)->field_count) {
      error("Struct constructor argument count mismatch.");
    }
    return 0;
  }

  if (callee->type != FUNCTION_T) error("Attempted to call a non-function value.\n");
  FunctionVal *func = (FunctionVal *)callee;

  if (arg_count != func->param_count) {
    char error_message[100];
    snprintf(error_message, sizeof(error_message),
             "Function expected %zu arguments but got %zu.\n",
             func->param_count, arg_count);
    error(error_message);
  }
  return func->builtin_func != NULL && func->mutates_arg0;
}

RuntimeVal *zrt_call(RuntimeVal *callee, Environment *env, RuntimeVal **args,
                     size_t arg_count, int arg0_is_place) {
  RuntimeVal *result;
  if (callee->type == TYPE_T) {
    result = (RuntimeVal *)MK_STRUCT_COPY_VALUES((TypeVal *)callee, args);
  } else {
    FunctionVal *func = (FunctionVal *)callee;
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
  RuntimeVal *result = eval_program(program, env);
  release(result);
}

static void declare_const(Environment *env, const char *name, RuntimeVal *val) {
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
  declare_const(env, "nil",   (RuntimeVal *)MK_NIL());
  declare_const(env, "true",  (RuntimeVal *)MK_BOOL(1));
  declare_const(env, "false", (RuntimeVal *)MK_BOOL(0));
  declare_const(env, "PI",    (RuntimeVal *)MK_NUMBER(3.14159265359));

  zox_main(env);

  break_env_cycles(env);
  zox_alloc_cleanup();
  return 0;
}
