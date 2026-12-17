/* Expressions, calls and writes. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

/* RuntimeVal *t<N> = <fmt>; */
static int emit_value(Codegen *cg, const char *fmt, ...) {
  va_list args;
  int     t = cg_id(cg);
  cg_location(cg, cg->node);

  for (int i = 0; i < cg->indent; i++) fputs("  ", cg->out);
  fprintf(cg->out, "RuntimeVal *t%d = ", t);
  va_start(args, fmt);
  vfprintf(cg->out, fmt, args);
  va_end(args);
  fputs(";\n", cg->out);
  return t;
}

/* Ends an expression whose value is in t: keeps it, or releases it. */
static int done(Codegen *cg, int t, int want) {
  if (want) return t;
  cg_line(cg, "zrt_release(t%d);", t);
  return -1;
}

void opnd_drop(Codegen *cg, Opnd *o) {
  if (o->owned) cg_line(cg, "zrt_release(%s);", o->code);
}

/* Evaluates e as an operand. With borrow_ok, a variable is read in place
   instead of being copied: the caller promises that whatever runs before the
   operand is used cannot write to it. A number literal is a constant object
   shared by every evaluation (its reference count is STATIC_REF). */
static Opnd gen_operand(Codegen *cg, Expr *e, int borrow_ok) {
  Opnd o = {{0}, 0};

  if (e->stmt.kind == NumericLiteralAst) {
    int k = cg_id(cg);
    fprintf(cg->decls, "static NumberVal zk_%d = {{NUMBER_T, STATIC_REF}, ", k);
    cg_write_number(cg->decls, ((NumericLiteral *)e)->value);
    fputs("};\n", cg->decls);
    snprintf(o.code, sizeof(o.code), "((RuntimeVal *)&zk_%d)", k);
    return o;
  }

  if (e->stmt.kind == IdentifierAst) {
    Identifier *id = (Identifier *)e;
    Res r = cg_resolve(cg, id->symbol);
    if (r.kind == RES_LOCAL) {
      if (borrow_ok) {
        snprintf(o.code, sizeof(o.code), "v%d", r.id);
      } else {
        int t = emit_value(cg, "v%d", r.id);
        cg_line(cg, "zrt_retain(t%d);", t);
        snprintf(o.code, sizeof(o.code), "t%d", t);
        o.owned = 1;
      }
      return o;
    }
    char *name = cg_string(id->symbol);
    if (borrow_ok) {
      int t = emit_value(cg, "lookup_var(e%d, %s)", r.id, name);
      snprintf(o.code, sizeof(o.code), "t%d", t);
    } else {
      int t = emit_value(cg, "zrt_ident(e%d, %s)", r.id, name);
      snprintf(o.code, sizeof(o.code), "t%d", t);
      o.owned = 1;
    }
    free(name);
    return o;
  }

  int t = gen_expr(cg, e, 1);
  snprintf(o.code, sizeof(o.code), "t%d", t);
  o.owned = 1;
  return o;
}

static int gen_string_literal(Codegen *cg, StringLiteral *node) {
  /* Literals have no length limit, so this one is written straight out. */
  int t = cg_id(cg);
  for (int i = 0; i < cg->indent; i++) fputs("  ", cg->out);
  fprintf(cg->out, "RuntimeVal *t%d = (RuntimeVal *)MK_STRING(", t);
  cg_write_string(cg->out, node->value);
  fputs(");\n", cg->out);
  return t;
}

static int gen_identifier(Codegen *cg, Identifier *node, int want) {
  Res r = cg_resolve(cg, node->symbol);

  if (!want) {
    if (r.kind == RES_ENV) {
      char *name = cg_string(node->symbol);
      cg_line(cg, "(void)lookup_var(e%d, %s);", r.id, name); /* undefined names still fail */
      free(name);
    }
    return -1;
  }
  if (r.kind == RES_LOCAL) {
    int t = emit_value(cg, "v%d", r.id);
    cg_line(cg, "zrt_retain(t%d);", t);
    return t;
  }
  char *name = cg_string(node->symbol);
  int   t = emit_value(cg, "zrt_ident(e%d, %s)", r.id, name);
  free(name);
  return t;
}

static int gen_unary(Codegen *cg, UnaryExpr *node, int want) {
  Opnd  a = gen_opnd(cg, node->expr, 1);
  char *op = cg_string(node->operator);
  int   t;

  if (!strcmp(node->operator, "-")) t = emit_value(cg, "zrt_neg(%s, %d)", a.code, a.owned);
  else                              t = emit_value(cg, "zrt_unary_op(%s, %d, %s)", a.code, a.owned, op);
  free(op);
  return done(cg, t, want);
}

static const char *binary_fn(const char *op) {
  static const struct { const char *op, *fn; } table[] = {
    {"+", "zrt_add"}, {"-", "zrt_sub"}, {"*", "zrt_mul"}, {"/", "zrt_div"}, {"%", "zrt_mod"},
    {"<", "zrt_lt"},  {"<=", "zrt_le"}, {">", "zrt_gt"},  {">=", "zrt_ge"},
    {"==", "zrt_eq"}, {"!=", "zrt_ne"},
  };
  for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
    if (!strcmp(op, table[i].op)) return table[i].fn;
  }
  return NULL;
}

static int gen_binary(Codegen *cg, BinaryExpr *node, int want) {
  char *op = cg_string(node->operator);
  int   t;

  if (!strcmp(node->operator, "<<")) {
    if (cg_is_lvalue(node->left)) {
      /* `xs << v` appends in place to the variable (or element) xs names. */
      int rhs  = gen_expr(cg, node->right, 1);
      int slot = gen_slot(cg, node->left);
      t = emit_value(cg, "zrt_append_place(s%d, t%d, %s)", slot, rhs, op);
    } else {
      int lhs = gen_expr(cg, node->left, 1);
      int rhs = gen_expr(cg, node->right, 1);
      t = emit_value(cg, "zrt_append_value(t%d, t%d, %s)", lhs, rhs, op);
    }
  } else {
    Opnd a = gen_opnd(cg, node->left, an_is_pure((Stmt *)node->right));
    Opnd b = gen_opnd(cg, node->right, 1);
    const char *fn = binary_fn(node->operator);
    if (fn) t = emit_value(cg, "%s(%s, %s, %d, %d)", fn, a.code, b.code, a.owned, b.owned);
    else    t = emit_value(cg, "zrt_binop(%s, %s, %d, %d, %s)", a.code, b.code, a.owned, b.owned, op);
  }
  free(op);
  return done(cg, t, want);
}

/* ---- Declarations and assignments ------------------------------------------ */

static int gen_var_declaration(Codegen *cg, VarDeclaration *node, int want) {
  int   t = gen_expr(cg, node->value, 1);
  char *name = cg_string(node->varname);

  if (cg_cur_env(cg) >= 0 && cg->scope->is_env) {
    cg_line(cg, "declare_var(e%d, %s, t%d);", cg->scope->env_id, name, t);
    free(name);
    return done(cg, t, want);
  }
  Var *v = cg_declare_static(cg, node->varname, 0);
  if (!v) {
    cg_line(cg, "error(\"Cannot declare variable %s. It is already defined.\\n\");", node->varname);
    free(name);
    return done(cg, t, want);
  }
  free(name);
  /* The variable takes over this reference; the value gets its own if wanted. */
  cg_line(cg, "v%d = t%d;", v->id, t);
  if (want) {
    cg_line(cg, "zrt_retain(t%d);", t);
    return t;
  }
  return -1;
}

static int gen_assign_var(Codegen *cg, AssignVar *node, int want) {
  int t = gen_expr(cg, node->value, 1);
  Res r = cg_resolve(cg, node->varname);

  if (r.kind == RES_LOCAL) {
    if (want) {
      cg_line(cg, "if (v%d != t%d) { zrt_release(v%d); v%d = t%d; zrt_retain(t%d); }",
              r.id, t, r.id, r.id, t, t);
      return t;
    }
    cg_line(cg, "if (v%d != t%d) { zrt_release(v%d); v%d = t%d; } else { zrt_release(t%d); }",
            r.id, t, r.id, r.id, t, t);
    return -1;
  }
  char *name = cg_string(node->varname);
  cg_line(cg, "assign_var(e%d, %s, t%d);", r.id, name, t);
  free(name);
  return done(cg, t, want);
}

static int gen_list_literal(Codegen *cg, ListLiteral *node, int want) {
  int t = emit_value(cg, "(RuntimeVal *)MK_LIST(%zu)",
                     node->element_count > 0 ? node->element_count : (size_t)1);
  for (size_t i = 0; i < node->element_count; i++) {
    Opnd e = gen_opnd(cg, node->elements[i], 1);
    cg_line(cg, "list_append_val((ListVal *)t%d, %s);", t, e.code);
    opnd_drop(cg, &e);
  }
  return done(cg, t, want);
}

static int gen_dict_literal(Codegen *cg, DictLiteral *node, int want) {
  int t = emit_value(cg, "(RuntimeVal *)MK_DICT(%zu)",
                     node->element_count > 0 ? node->element_count * 2 : (size_t)1);
  for (size_t i = 0; i < node->element_count; i++) {
    Opnd key   = gen_opnd(cg, node->keys[i], an_is_pure((Stmt *)node->values[i]));
    Opnd value = gen_opnd(cg, node->values[i], 1);
    cg_line(cg, "zrt_dict_literal_set((DictVal *)t%d, %s, %s);", t, key.code, value.code);
    opnd_drop(cg, &value);
    opnd_drop(cg, &key);
  }
  return done(cg, t, want);
}

static int gen_list_index(Codegen *cg, ListIndex *node, int want) {
  int pure_rest = an_is_pure((Stmt *)node->start) && an_is_pure((Stmt *)node->end);
  Opnd coll  = gen_opnd(cg, node->list, pure_rest);
  Opnd start = gen_opnd(cg, node->start, 1);
  int  idx   = cg_id(cg);
  int  t;

  cg_line(cg, "int i%d = zrt_index_idx(%s, %s, %d);", idx, coll.code, start.code,
          node->is_slice ? 1 : 0);
  opnd_drop(cg, &start);
  if (!node->is_slice) {
    t = emit_value(cg, "zrt_index_get(%s, i%d)", coll.code, idx);
  } else if (node->end == NULL) {
    t = emit_value(cg, "zrt_slice(%s, i%d, 0, 0)", coll.code, idx);
  } else {
    Opnd end = gen_opnd(cg, node->end, 1);
    int  j = cg_id(cg);
    cg_line(cg, "int i%d = zrt_num_int(%s);", j, end.code);
    opnd_drop(cg, &end);
    t = emit_value(cg, "zrt_slice(%s, i%d, 1, i%d)", coll.code, idx, j);
  }
  opnd_drop(cg, &coll);
  return done(cg, t, want);
}

static int gen_dict_key(Codegen *cg, DictKey *node, int want) {
  Opnd dict = gen_opnd(cg, node->dict, an_is_pure((Stmt *)node->key));
  cg_line(cg, "zrt_check_dict(%s);", dict.code);
  Opnd key = gen_opnd(cg, node->key, 1);
  int  t = emit_value(cg, "zrt_dict_get(%s, %s)", dict.code, key.code);
  opnd_drop(cg, &key);
  opnd_drop(cg, &dict);
  return done(cg, t, want);
}

static int gen_member(Codegen *cg, MemberExpr *node, int want) {
  Opnd  obj = gen_opnd(cg, node->object, 1);
  char *member = cg_string(node->member);
  int   t = emit_value(cg, "zrt_member_get(%s, %s)", obj.code, member);
  free(member);
  opnd_drop(cg, &obj);
  return done(cg, t, want);
}

/* ---- Places ----------------------------------------------------------------
   A write through `a[i]`, `a{k}`, `a.f` or `a << x` changes only the variable
   at the root of the path: every container on the way down is made uniquely
   owned before its slot is handed out. Index and key expressions are evaluated
   before any slot is taken. Only valid when cg_is_lvalue(expr). */

static int gen_unique_container(Codegen *cg, Expr *expr) {
  int slot = gen_slot(cg, expr);
  cg_line(cg, "slot_make_unique(s%d);", slot);
  return slot;
}

static int gen_place(Codegen *cg, Expr *expr) {
  int s = cg_id(cg);

  switch (expr->stmt.kind) {
    case IdentifierAst: {
      Identifier *id = (Identifier *)expr;
      Res r = cg_resolve(cg, id->symbol);
      if (r.kind == RES_LOCAL) {
        cg_line(cg, "RuntimeVal **s%d = &v%d;", s, r.id);
      } else {
        char *name = cg_string(id->symbol);
        cg_line(cg, "RuntimeVal **s%d = lookup_slot_mut(e%d, %s);", s, r.id, name);
        free(name);
      }
      break;
    }
    case ListIndexAst: {
      ListIndex *li = (ListIndex *)expr;
      Opnd index = gen_opnd(cg, li->start, 1);
      int  idx = cg_id(cg);
      cg_line(cg, "int i%d = zrt_index_num(%s);", idx, index.code);
      opnd_drop(cg, &index);
      int container = gen_unique_container(cg, li->list);
      cg_line(cg, "RuntimeVal **s%d = indexed_slot(*s%d, i%d);", s, container, idx);
      break;
    }
    case DictKeyAst: {
      DictKey *dk = (DictKey *)expr;
      Opnd key = gen_opnd(cg, dk->key, 1);
      int  k = cg_id(cg);
      cg_line(cg, "char *k%d = zrt_key_string(%s);", k, key.code);
      opnd_drop(cg, &key);
      int container = gen_unique_container(cg, dk->dict);
      cg_line(cg, "RuntimeVal **s%d = zrt_dict_slot(*s%d, k%d);", s, container, k);
      break;
    }
    case MemberExprAst: {
      MemberExpr *me = (MemberExpr *)expr;
      int   container = gen_unique_container(cg, me->object);
      char *member = cg_string(me->member);
      cg_line(cg, "RuntimeVal **s%d = member_slot(*s%d, %s);", s, container, member);
      free(member);
      break;
    }
    default:
      cg_line(cg, "error(\"Expression is not assignable.\\n\");");
      cg_line(cg, "RuntimeVal **s%d = NULL;", s);
      break;
  }
  return s;
}

/* Container for a write target that may or may not be a place. Declares
   RuntimeVal *w<N> (borrowed) and returns N; *tmp is the temporary to release
   afterwards, or -1. */
static int gen_writable_target(Codegen *cg, Expr *target, int *tmp) {
  int w = cg_id(cg);
  if (cg_is_lvalue(target)) {
    int slot = gen_unique_container(cg, target);
    cg_line(cg, "RuntimeVal *w%d = *s%d;", w, slot);
    *tmp = -1;
  } else {
    *tmp = gen_expr(cg, target, 1);
    cg_line(cg, "slot_make_unique(&t%d);", *tmp);
    cg_line(cg, "RuntimeVal *w%d = t%d;", w, *tmp);
  }
  return w;
}

static int gen_assign_list_var(Codegen *cg, AssignListVar *node, int want) {
  int   value = gen_expr(cg, node->value, 1);
  Opnd  index = gen_opnd(cg, node->index, 1);
  int   idx = cg_id(cg);
  int   s = cg_id(cg);
  Res   r = cg_resolve(cg, node->varname);

  cg_line(cg, "int i%d = zrt_index_num(%s);", idx, index.code);
  opnd_drop(cg, &index);
  if (r.kind == RES_LOCAL) {
    cg_line(cg, "RuntimeVal **s%d = &v%d;", s, r.id);
  } else {
    char *name = cg_string(node->varname);
    cg_line(cg, "RuntimeVal **s%d = lookup_slot_mut(e%d, %s);", s, r.id, name);
    free(name);
  }
  cg_line(cg, "slot_make_unique(s%d);", s);
  cg_line(cg, "store_in_slot(indexed_slot(*s%d, i%d), t%d);", s, idx, value);
  return done(cg, value, want);
}

static int gen_assign_dict_var(Codegen *cg, AssignDictVar *node, int want) {
  int   value = gen_expr(cg, node->value, 1);
  Opnd  key = gen_opnd(cg, node->key, 1);
  int   k = cg_id(cg);
  int   s = cg_id(cg);
  Res   r = cg_resolve(cg, node->varname);

  cg_line(cg, "char *k%d = zrt_key_string(%s);", k, key.code);
  opnd_drop(cg, &key);
  if (r.kind == RES_LOCAL) {
    cg_line(cg, "RuntimeVal **s%d = &v%d;", s, r.id);
  } else {
    char *name = cg_string(node->varname);
    cg_line(cg, "RuntimeVal **s%d = lookup_slot_mut(e%d, %s);", s, r.id, name);
    free(name);
  }
  cg_line(cg, "if ((*s%d)->type != DICT_T) error(\"Target is not a dictionary.\\n\");", s);
  cg_line(cg, "slot_make_unique(s%d);", s);
  cg_line(cg, "zrt_dict_store(*s%d, k%d, t%d, \"Target is not a dictionary.\\n\");", s, k, value);
  return done(cg, value, want);
}

static int gen_assign_list_expr(Codegen *cg, AssignListExpr *node, int want) {
  int  value = gen_expr(cg, node->value, 1);
  Opnd index = gen_opnd(cg, node->index, 1);
  int  idx = cg_id(cg);
  int  tmp;

  cg_line(cg, "int i%d = zrt_index_num(%s);", idx, index.code);
  opnd_drop(cg, &index);
  int w = gen_writable_target(cg, node->target, &tmp);
  cg_line(cg, "zrt_check_index_target(w%d);", w);
  cg_line(cg, "store_in_slot(indexed_slot(w%d, i%d), t%d);", w, idx, value);
  if (tmp >= 0) cg_line(cg, "zrt_release(t%d);", tmp);
  return done(cg, value, want);
}

static int gen_assign_dict_expr(Codegen *cg, AssignDictExpr *node, int want) {
  int  value = gen_expr(cg, node->value, 1);
  Opnd key = gen_opnd(cg, node->key, 1);
  int  k = cg_id(cg);
  int  tmp;

  cg_line(cg, "char *k%d = zrt_key_string(%s);", k, key.code);
  opnd_drop(cg, &key);
  int w = gen_writable_target(cg, node->target, &tmp);
  cg_line(cg, "zrt_dict_store(w%d, k%d, t%d, \"Attempted to key-assign a non-dict value.\\n\");",
          w, k, value);
  if (tmp >= 0) cg_line(cg, "zrt_release(t%d);", tmp);
  return done(cg, value, want);
}

static int gen_assign_member(Codegen *cg, AssignMemberExpr *node, int want) {
  int   value = gen_expr(cg, node->value, 1);
  int   tmp;
  int   w = gen_writable_target(cg, node->object, &tmp);
  char *member = cg_string(node->member);

  cg_line(cg, "store_in_slot(member_slot(w%d, %s), t%d);", w, member, value);
  if (tmp >= 0) cg_line(cg, "zrt_release(t%d);", tmp);
  free(member);
  return done(cg, value, want);
}

/* ---- Calls ----------------------------------------------------------------- */

/* A call to a function defined by the program body, made from code that can
   only run once that definition has: it needs no lookup and no FunctionVal. */
static NameInfo *direct_callee(Codegen *cg, CallExpr *node) {
  if (node->callee->stmt.kind != IdentifierAst) return NULL;
  Identifier *id = (Identifier *)node->callee;
  NameInfo   *ni = an_find_name(cg, id->symbol);

  if (!ni || !ni->is_top_fn || !ni->generated || ni->param_count != node->arg_count) return NULL;
  if (cg_resolve(cg, id->symbol).kind == RES_LOCAL) return NULL;
  if (cg->self_fn == (int)(ni - cg->names) || ni->def_index < cg->top_index) return ni;
  return NULL;
}

static int gen_call(Codegen *cg, CallExpr *node, int want) {
  size_t    n = node->arg_count;
  NameInfo *direct = direct_callee(cg, node);

  if (direct) {
    int *args = malloc((n ? n : 1) * sizeof(int));
    char list[512] = "";
    for (size_t i = 0; i < n; i++) args[i] = gen_expr(cg, node->arguments[i], 1);
    for (size_t i = 0; i < n; i++) {
      char one[32];
      snprintf(one, sizeof(one), ", t%d", args[i]);
      strncat(list, one, sizeof(list) - strlen(list) - 1);
    }
    free(args);
    if (cg->top_lazy) cg->top_used = 1;
    return done(cg, emit_value(cg, "zd_%d(%s%s)", direct->fn_id, cg->top_code, list), want);
  }

  int callee = gen_expr(cg, node->callee, 1);
  int args = cg_id(cg);
  int place = cg_id(cg);
  /* A builtin that updates its first argument in place gets that argument
     resolved as a place, after the other arguments. Whether the callee is one
     is only known when the call runs. */
  int arg0_may_be_place = n > 0 && cg_is_lvalue(node->arguments[0]);

  cg_line(cg, "RuntimeVal *a%d[%zu];", args, n > 0 ? n : (size_t)1);
  cg_line(cg, "int p%d = zrt_call_prepare(t%d, %zu);", place, callee, n);
  if (!arg0_may_be_place) cg_line(cg, "(void)p%d;", place);

  for (size_t i = 0; i < n; i++) {
    if (i == 0 && arg0_may_be_place) {
      cg_line(cg, "if (!p%d) {", place);
      cg->indent++;
      int t = gen_expr(cg, node->arguments[0], 1);
      cg_line(cg, "a%d[0] = t%d;", args, t);
      cg->indent--;
      cg_line(cg, "}");
      continue;
    }
    int t = gen_expr(cg, node->arguments[i], 1);
    cg_line(cg, "a%d[%zu] = t%d;", args, i, t);
  }
  if (arg0_may_be_place) {
    cg_line(cg, "if (p%d) {", place);
    cg->indent++;
    int slot = gen_unique_container(cg, node->arguments[0]);
    cg_line(cg, "a%d[0] = *s%d;", args, slot);
    cg_line(cg, "zrt_retain(a%d[0]);", args);
    cg->indent--;
    cg_line(cg, "}");
    return done(cg, emit_value(cg, "zrt_call(t%d, e%d, a%d, %zu, p%d)",
                               callee, cg_cur_env(cg), args, n, place), want);
  }
  return done(cg, emit_value(cg, "zrt_call(t%d, e%d, a%d, %zu, 0)",
                             callee, cg_cur_env(cg), args, n), want);
}

/* ---- Returns --------------------------------------------------------------- */

static int gen_return(Codegen *cg, ReturnStmt *node, const char *result_key, int want) {
  char value[32] = "NULL";
  if (node->value) {
    int t = gen_expr(cg, node->value, 1);
    snprintf(value, sizeof(value), "t%d", t);
  }
  if (result_key) cg_line(cg, "zrt_result_return(%s, \"%s\");", value, result_key);
  else            cg_line(cg, "zrt_return(%s);", value);
  if (!want) return -1;
  return emit_value(cg, "(RuntimeVal *)MK_NIL()");
}

static int gen_signal(Codegen *cg, const char *signal, int want) {
  cg_line(cg, "cf_signal = %s;", signal);
  if (!want) return -1;
  return emit_value(cg, "(RuntimeVal *)MK_NIL()");
}

static int gen_value(Codegen *cg, Expr *expr, int want) {
  switch (expr->stmt.kind) {
    case BooleanLiteralAst:
      if (!want) return -1;
      return emit_value(cg, "(RuntimeVal *)MK_BOOL(%u)", ((BooleanLiteral *)expr)->value);
    case NilAst:
      if (!want) return -1;
      return emit_value(cg, "(RuntimeVal *)MK_NIL()");
    case NumericLiteralAst: {
      if (!want) return -1;
      Opnd o = gen_opnd(cg, expr, 1);
      return emit_value(cg, "%s", o.code);
    }
    case StringLiteralAst:
      if (!want) return -1;
      return gen_string_literal(cg, (StringLiteral *)expr);
    case IdentifierAst:       return gen_identifier(cg, (Identifier *)expr, want);
    case UnaryExprAst:        return gen_unary(cg, (UnaryExpr *)expr, want);
    case BinaryExprAst:       return gen_binary(cg, (BinaryExpr *)expr, want);
    case VarDeclarationAst:   return gen_var_declaration(cg, (VarDeclaration *)expr, want);
    case AssignVarAst:        return gen_assign_var(cg, (AssignVar *)expr, want);
    case IfAst:               return gen_if(cg, (IfExpr *)expr, want);
    case WhileAst:            return gen_while(cg, (WhileExpr *)expr, want);
    case ForAst:              return gen_for(cg, (ForExpr *)expr, want);
    case ScopedBlockAst:      return gen_scoped_block(cg, (ScopedBlockExpr *)expr, want);
    case MatchAst:            return gen_match(cg, (MatchExpr *)expr, want);
    case FuncDefAst:          return gen_func_def(cg, (FuncDef *)expr, 0, want);
    case TypeDeclarationAst:  return gen_type_declaration(cg, (TypeDeclaration *)expr, want);
    case ImportAst:           return gen_import(cg, (ImportStmt *)expr, want);
    case CallExprAst:         return gen_call(cg, (CallExpr *)expr, want);
    case MemberExprAst:       return gen_member(cg, (MemberExpr *)expr, want);
    case AssignMemberExprAst: return gen_assign_member(cg, (AssignMemberExpr *)expr, want);
    case ListLiteralAst:      return gen_list_literal(cg, (ListLiteral *)expr, want);
    case DictLiteralAst:      return gen_dict_literal(cg, (DictLiteral *)expr, want);
    case ListIndexAst:        return gen_list_index(cg, (ListIndex *)expr, want);
    case DictKeyAst:          return gen_dict_key(cg, (DictKey *)expr, want);
    case AssignListVarAst:    return gen_assign_list_var(cg, (AssignListVar *)expr, want);
    case AssignDictVarAst:    return gen_assign_dict_var(cg, (AssignDictVar *)expr, want);
    case AssignListExprAst:   return gen_assign_list_expr(cg, (AssignListExpr *)expr, want);
    case AssignDictExprAst:   return gen_assign_dict_expr(cg, (AssignDictExpr *)expr, want);
    case BreakAst:            return gen_signal(cg, "CF_BREAK", want);
    case ContinueAst:         return gen_signal(cg, "CF_CONTINUE", want);
    case ReturnAst:           return gen_return(cg, (ReturnStmt *)expr, NULL, want);
    case ReturnSuccessAst:    return gen_return(cg, (ReturnStmt *)expr, "ok", want);
    case ReturnErrorAst:      return gen_return(cg, (ReturnStmt *)expr, "err", want);
    case UnwrapAst: {
      int v = gen_expr(cg, ((UnwrapExpr *)expr)->expr, 1);
      return done(cg, emit_value(cg, "zrt_unwrap(t%d)", v), want);
    }
    default:
      cg_line(cg, "error(\"This AST Node has not yet been setup for compilation.\\n\");");
      if (!want) return -1;
      return emit_value(cg, "(RuntimeVal *)MK_NIL()");
  }
}

/* Restore the enclosing operation after evaluating a child. A failing child
   keeps its own location; a later failure in the parent uses the parent's. */
int gen_expr(Codegen *cg, Expr *expr, int want) {
  Stmt *parent = cg->node;
  cg->node = expr->stmt.line ? (Stmt *)expr : parent;
  cg_location(cg, cg->node);
  int result = gen_value(cg, expr, want);
  cg->node = parent;
  cg_location(cg, parent);
  return result;
}

Opnd gen_opnd(Codegen *cg, Expr *expr, int borrow_ok) {
  Stmt *parent = cg->node;
  cg->node = expr->stmt.line ? (Stmt *)expr : parent;
  cg_location(cg, cg->node);
  Opnd result = gen_operand(cg, expr, borrow_ok);
  cg->node = parent;
  cg_location(cg, parent);
  return result;
}

int gen_slot(Codegen *cg, Expr *expr) {
  Stmt *parent = cg->node;
  cg->node = expr->stmt.line ? (Stmt *)expr : parent;
  cg_location(cg, cg->node);
  int result = gen_place(cg, expr);
  cg->node = parent;
  cg_location(cg, parent);
  return result;
}
