/* Function calls, variables, assignments. */
#include "eval_internal.h"

RuntimeVal *eval_var_expr(VarDeclaration *var, Environment *env) {
  RuntimeVal *value = evaluate(&(var->value->stmt), env);
  declare_var(env, var->varname, value);
  return value;
}

RuntimeVal *eval_string_literal(StringLiteral *str_literal) {
  return (RuntimeVal *)MK_STRING(str_literal->value);
}

RuntimeVal *eval_assign_var_expr(AssignVar *var, Environment *env) {
  RuntimeVal *value = evaluate(&(var->value->stmt), env);
  assign_var(env, var->varname, value);
  return value;
}

/* ---- Mutable places ------------------------------------------------------
   Values have value semantics: a write through `a[i]`, `a{k}`, `a.f` or `a << x`
   must change only the variable named at the root of the path. resolve_slot()
   walks that path from the variable down, giving every container on the way a
   single owner (copying it if it was shared) before handing out the slot. */

int is_lvalue_expr(Expr *expr) {
  switch (expr->stmt.kind) {
    case IdentifierAst: return 1;
    case ListIndexAst: {
      ListIndex *li = (ListIndex *)expr;
      return !li->is_slice && is_lvalue_expr(li->list);
    }
    case DictKeyAst:    return is_lvalue_expr(((DictKey *)expr)->dict);
    case MemberExprAst: return is_lvalue_expr(((MemberExpr *)expr)->object);
    default:            return 0;
  }
}

static int eval_index_number(Expr *index, Environment *env) {
  RuntimeVal *index_val = evaluate(&(index->stmt), env);
  if (index_val->type != NUMBER_T) error("Index must be a number.\n");
  int idx = (int)((NumberVal *)index_val)->value;
  release(index_val);
  return idx;
}

static char *eval_dict_key_string(Expr *key_expr, Environment *env) {
  RuntimeVal *key_val = evaluate(&(key_expr->stmt), env);
  char *key = dict_key_to_string(key_val);
  release(key_val);
  if (key == NULL) error("Dict key must be convertible to a string.\n");
  return key;
}

RuntimeVal **indexed_slot(RuntimeVal *container, int idx) {
  if (container->type == LIST_T) {
    ListVal *list = (ListVal *)container;
    if (idx < 0) idx = (int)list->size + idx;
    if (idx < 0 || (size_t)idx >= list->size) error("List index out of bounds.\n");
    return &list->items[idx];
  }
  if (container->type == STRUCT_T) {
    StructVal *sv = (StructVal *)container;
    if (idx < 0 || (size_t)idx >= sv->type_def->field_count) error("Struct index out of bounds.");
    return &sv->values[idx];
  }
  error("Target is not indexable.\n");
  return NULL;
}

RuntimeVal **member_slot(RuntimeVal *object, const char *member) {
  if (object->type != STRUCT_T) error("Attempted to assign member of a non-struct value.");
  StructVal *sv = (StructVal *)object;
  for (size_t i = 0; i < sv->type_def->field_count; i++) {
    if (strcmp(sv->type_def->fields[i], member) == 0) return &sv->values[i];
  }
  char error_msg[100];
  snprintf(error_msg, sizeof(error_msg), "Struct 'type<%s>' has no field '%s'.",
           sv->type_def->name, member);
  error(error_msg);
  return NULL;
}

/* Only valid when is_lvalue_expr(expr). Index and key expressions are evaluated
   before any slot is taken, so the returned pointer stays valid until the
   caller evaluates something else. */
RuntimeVal **resolve_slot(Expr *expr, Environment *env) {
  switch (expr->stmt.kind) {
    case IdentifierAst:
      return lookup_slot_mut(env, ((Identifier *)expr)->symbol);
    case ListIndexAst: {
      ListIndex *li = (ListIndex *)expr;
      int idx = eval_index_number(li->start, env);
      return indexed_slot(resolve_mut(li->list, env), idx);
    }
    case DictKeyAst: {
      DictKey *dk = (DictKey *)expr;
      char *key = eval_dict_key_string(dk->key, env);
      RuntimeVal *dict = resolve_mut(dk->dict, env);
      if (dict->type != DICT_T) error("Attempted to key a non-dict value.\n");
      Entry *entry = dict_find_entry((DictVal *)dict, key);
      zox_free_buf(ZOX_BUF_DICT_KEY, key);
      if (entry == NULL) error("Dict key not found in assignment target.\n");
      return &entry->value;
    }
    case MemberExprAst: {
      MemberExpr *me = (MemberExpr *)expr;
      return member_slot(resolve_mut(me->object, env), me->member);
    }
    default:
      error("Expression is not assignable.\n");
      return NULL;
  }
}

/* The container at `expr`, uniquely owned and safe to write into (borrowed). */
RuntimeVal *resolve_mut(Expr *expr, Environment *env) {
  RuntimeVal **slot = resolve_slot(expr, env);
  slot_make_unique(slot);
  return *slot;
}

/* Container for a write target that may or may not be a place. A non-place
   (e.g. a call result) is evaluated into *tmp, which the caller releases. */
static RuntimeVal *writable_target(Expr *target, Environment *env, RuntimeVal **tmp) {
  *tmp = NULL;
  if (is_lvalue_expr(target)) return resolve_mut(target, env);
  *tmp = evaluate(&(target->stmt), env);
  slot_make_unique(tmp);
  return *tmp;
}

void store_in_slot(RuntimeVal **slot, RuntimeVal *value) {
  retain(value);
  release(*slot);
  *slot = value;
}

RuntimeVal *eval_assign_list_var_expr(AssignListVar *var, Environment *env) {
  RuntimeVal *value = evaluate(&(var->value->stmt), env);
  int idx = eval_index_number(var->index, env);
  RuntimeVal **target = lookup_slot_mut(env, var->varname);
  slot_make_unique(target);
  store_in_slot(indexed_slot(*target, idx), value);
  return value;
}

RuntimeVal *eval_assign_dict_var_expr(AssignDictVar *var, Environment *env) {
  RuntimeVal *value = evaluate(&(var->value->stmt), env);
  char *key = eval_dict_key_string(var->key, env);
  RuntimeVal **target = lookup_slot_mut(env, var->varname);
  if ((*target)->type != DICT_T) error("Target is not a dictionary.\n");
  slot_make_unique(target);
  dict_set_val((DictVal *)*target, key, value);
  zox_free_buf(ZOX_BUF_DICT_KEY, key);
  return value;
}

RuntimeVal *eval_assign_list_expr(AssignListExpr *node, Environment *env) {
  RuntimeVal *value = evaluate(&(node->value->stmt), env);
  int idx = eval_index_number(node->index, env);
  RuntimeVal *tmp;
  RuntimeVal *target = writable_target(node->target, env, &tmp);
  if (target->type != LIST_T && target->type != STRUCT_T)
    error("Attempted to index-assign a non-collection value.\n");
  store_in_slot(indexed_slot(target, idx), value);
  release(tmp);
  return value;
}

RuntimeVal *eval_assign_dict_expr(AssignDictExpr *node, Environment *env) {
  RuntimeVal *value = evaluate(&(node->value->stmt), env);
  char *key = eval_dict_key_string(node->key, env);
  RuntimeVal *tmp;
  RuntimeVal *target = writable_target(node->target, env, &tmp);
  if (target->type != DICT_T) error("Attempted to key-assign a non-dict value.\n");
  dict_set_val((DictVal *)target, key, value);
  zox_free_buf(ZOX_BUF_DICT_KEY, key);
  release(tmp);
  return value;
}

RuntimeVal *eval_assign_member_expr(AssignMemberExpr *node, Environment *env) {
  RuntimeVal *value = evaluate(&(node->value->stmt), env);
  RuntimeVal *tmp;
  RuntimeVal *target = writable_target(node->object, env, &tmp);
  store_in_slot(member_slot(target, node->member), value);
  release(tmp);
  return value;
}

RuntimeVal *eval_identifier_expr(Identifier *ident, Environment *env) {
  RuntimeVal *val = lookup_var(env, ident->symbol);
  retain(val);
  return val;
}

RuntimeVal *eval_func_def(FuncDef *func_def, Environment *env) {
  FunctionVal *func_val = MK_FUNCTION(func_def->params, func_def->param_count,
                                      func_def->body, func_def->body_count, env, NULL);
  func_val->source_name = error_cursor.file;
  /* Lets a local function call itself; a capture never owns its function. */
  capture_set_self(func_val->env, func_def->name, (RuntimeVal *)func_val);
  declare_var(env, func_def->name, (RuntimeVal *)func_val);
  return (RuntimeVal *)func_val;
}

/* Args arrive ref+1; func_env keeps them after caller release. */
RuntimeVal *eval_type_declaration(TypeDeclaration *type_decl, Environment *env) {
  /* Copy field names to avoid ownership issues if type_decl is freed */
  char **fields = zox_alloc_buf(
      ZOX_BUF_TYPE_FIELDS, sizeof(char *) * type_decl->field_count, "eval_type fields");
  for (size_t i = 0; i < type_decl->field_count; i++) {
    fields[i] = zox_strdup_buf(ZOX_BUF_STRING, type_decl->fields[i]);
  }
  TypeVal *tv = MK_TYPE(type_decl->name, fields, type_decl->field_count);
  declare_var(env, tv->name, (RuntimeVal *)tv);
  return (RuntimeVal *)tv;
}

/* place_arg0: the builtin updates its first argument in place, so when that
   argument is a place it is resolved as one (after the other arguments). */
static RuntimeVal **eval_call_args(CallExpr *call_expr, Environment *env, int place_arg0) {
  RuntimeVal **args = zox_alloc_buf(
      ZOX_BUF_TEMP, sizeof(RuntimeVal *) * call_expr->arg_count, "eval_call_expr args");
  size_t first = 0;
  if (place_arg0 && call_expr->arg_count > 0 && is_lvalue_expr(call_expr->arguments[0])) {
    first = 1;
  }
  for (size_t i = first; i < call_expr->arg_count; i++) {
    args[i] = evaluate(&(call_expr->arguments[i]->stmt), env);
  }
  if (first) {
    args[0] = resolve_mut(call_expr->arguments[0], env);
    retain(args[0]);
  } else if (place_arg0 && call_expr->arg_count > 0) {
    slot_make_unique(&args[0]);
  }
  return args;
}

static void release_call_args(RuntimeVal **args, size_t arg_count) {
  for (size_t i = 0; i < arg_count; i++) {
    release(args[i]);
  }
  zox_free_buf(ZOX_BUF_TEMP, args);
}

static RuntimeVal *eval_function_body(FunctionVal *func, Environment *func_env) {
  RuntimeVal *lastEvaluated = (RuntimeVal *)MK_NIL();
  ErrorCursor caller = error_cursor;
  error_cursor.file = func->source_name;

  for (size_t i = 0; i < func->body_count; i++) {
    RuntimeVal *tmp = evaluate(func->body[i], func_env);
    if (i < func->body_count - 1) {
      release(tmp);
    } else {
      RuntimeVal *old = lastEvaluated;
      lastEvaluated = tmp;
      release(old);
    }
    if (cf_signal == CF_RETURN) {
      RuntimeVal *old = lastEvaluated;
      lastEvaluated = cf_take_return_val();
      release(old);
      cf_signal = CF_NONE;
      break;
    }
    if (cf_signal != CF_NONE) {
      break;
    }
  }

  error_cursor = caller;
  return lastEvaluated;
}

static void bind_call_args(Environment *func_env, char **params,
                           RuntimeVal **args, size_t arg_count, int retain_args) {
  for (size_t i = 0; i < arg_count; i++) {
    declare_var(func_env, params[i], args[i]);
    if (!retain_args) {
      release(args[i]);
    }
  }
}

RuntimeVal *eval_call_expr(CallExpr *call_expr, Environment *env) {
  RuntimeVal *callee = evaluate(&(call_expr->callee->stmt), env);
  
  if (callee->type == TYPE_T) {
    TypeVal *type_def = (TypeVal *)callee;
    if (call_expr->arg_count != type_def->field_count) {
      error("Struct constructor argument count mismatch.");
    }
    RuntimeVal *inline_values[4];
    RuntimeVal **values = type_def->field_count <= 4
        ? inline_values
        : zox_alloc_buf(
            ZOX_BUF_STRUCT_VALUES, sizeof(RuntimeVal *) * type_def->field_count, "struct values");
    for (size_t i = 0; i < type_def->field_count; i++) {
      values[i] = evaluate(&(call_expr->arguments[i]->stmt), env);
    }
    StructVal *sv = MK_STRUCT_COPY_VALUES(type_def, values);
    if (type_def->field_count > 4) {
      zox_free_buf(ZOX_BUF_STRUCT_VALUES, values);
    }
    release(callee);
    return (RuntimeVal *)sv;
  }

  if (callee->type != FUNCTION_T) error("Attempted to call a non-function value.\n");
  FunctionVal *func = (FunctionVal *)callee;

  if (call_expr->arg_count != func->param_count) {
    char error_message[100];
    snprintf(error_message, sizeof(error_message),
             "Function expected %zu arguments but got %zu.\n",
             func->param_count, call_expr->arg_count);
    error(error_message);
  }

  if (func->compiled != NULL) {
    RuntimeVal **args = eval_call_args(call_expr, env, 0);
    RuntimeVal *result = func->compiled(func->env, args);
    zox_free_buf(ZOX_BUF_TEMP, args);
    release(callee);
    return result;
  }

  if (func->builtin_func != NULL) {
    RuntimeVal **args = eval_call_args(call_expr, env, func->mutates_arg0);
    RuntimeVal *result = func->builtin_func(env, args, call_expr->arg_count);
    release(callee);
    release_call_args(args, call_expr->arg_count);
    return result;
  }

  Environment *func_env = create_environment(func->env, "func_env");
  RuntimeVal **args = eval_call_args(call_expr, env, 0);
  bind_call_args(func_env, func->params, args, func->param_count, 1);
  release_call_args(args, call_expr->arg_count);

  RuntimeVal *lastEvaluated = eval_function_body(func, func_env);
  free_environment(func_env);
  release(callee); /* kept alive for the whole call */
  return lastEvaluated;
}

/* Calls builtin or Zox FunctionVal with already-evaluated args. */
RuntimeVal *zox_call_function(FunctionVal *func, Environment *env,
                               RuntimeVal **args, size_t arg_count) {
  if (arg_count != func->param_count) {
    char msg[128];
    snprintf(msg, sizeof(msg),
             "Function expected %zu arguments but got %zu.\n",
             func->param_count, arg_count);
    error(msg);
  }

  if (func->builtin_func)
    return func->builtin_func(env, args, arg_count);

  if (func->compiled) {
    for (size_t i = 0; i < arg_count; i++) retain(args[i]);
    return func->compiled(func->env, args);
  }

  Environment *func_env = create_environment(func->env, "func_env");
  bind_call_args(func_env, func->params, args, arg_count, 1);
  RuntimeVal *result = eval_function_body(func, func_env);
  free_environment(func_env);
  return result;
}

/* zox_call_function, except that the caller's reference to every argument is
   handed over: nothing but the callee's frame holds them while the body runs. */
RuntimeVal *zox_call_function_owned(FunctionVal *func, Environment *env,
                                     RuntimeVal **args, size_t arg_count) {
  if (func->builtin_func) {
    RuntimeVal *result = func->builtin_func(env, args, arg_count);
    for (size_t i = 0; i < arg_count; i++) release(args[i]);
    return result;
  }

  if (func->compiled) return func->compiled(func->env, args);

  Environment *func_env = create_environment(func->env, "func_env");
  bind_call_args(func_env, func->params, args, arg_count, 0);
  RuntimeVal *result = eval_function_body(func, func_env);
  free_environment(func_env);
  return result;
}
