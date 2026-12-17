/* Blocks, control flow, functions and declarations. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

/* Assigns the block's value to the already declared t<result>, or discards
   every value when result < 0. */
void gen_block(Codegen *cg, Stmt **body, size_t body_count, int result, BlockKind kind) {
  if (result >= 0) cg_line(cg, "t%d = MK_NIL();", result);
  if (body_count == 0) return;

  int saved_ret_ok = cg->ret_ok;
  int end_label = cg_id(cg);
  int has_goto = 0;

  for (size_t i = 0; i < body_count; i++) {
    int last = i == body_count - 1;
    int want = last && result >= 0;
    int direct_ret = saved_ret_ok && cg->ret_label >= 0 &&
                     (body[i]->kind == ReturnAst ||
                      body[i]->kind == ReturnSuccessAst ||
                      body[i]->kind == ReturnErrorAst);
    cg_open(cg);
    cg->ret_ok = saved_ret_ok;
    int t = gen_expr(cg, (Expr *)body[i], direct_ret ? 0 : want);
    cg->ret_ok = 0;
    if (want && t >= 0) cg_line(cg, "t%d = t%d;", result, t);
    cg_close(cg);

    if (direct_ret) continue; /* already jumped to zret_<ret_label> */
    /* A signal may already be pending after evaluating call arguments. Check
       the first statement even when it cannot produce a signal itself. */
    if (i > 0 && !an_has_signal(body[i])) continue;
    if (kind == BLOCK_FUNC) {
      if (last) {
        cg_line(cg, "(void)zrt_fn_cf(&t%d);", result);
      } else {
        cg_line(cg, "if (zrt_fn_cf(&t%d)) goto zret_%d;", result, cg->ret_label);
        cg->ret_used = 1;
      }
    } else if (!last) {
      cg_line(cg, "if (zrt_block_cf()) goto zb_%d;", end_label);
      has_goto = 1;
    }
  }
  if (has_goto) cg_line(cg, "zb_%d: ;", end_label);
  cg->ret_ok = saved_ret_ok;
}

/* Emits the code that computes cond and returns a C expression for its truth. */
static char *gen_test(Codegen *cg, Expr *cond, const char *message);

static int is_cmp(const char *op, const char **name) {
  static const struct { const char *op, *name; } table[] = {
    {"<", "lt"}, {"<=", "le"}, {">", "gt"}, {">=", "ge"}, {"==", "eq"}, {"!=", "ne"},
  };
  for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
    if (!strcmp(op, table[i].op)) {
      *name = table[i].name;
      return 1;
    }
  }
  return 0;
}

static char *gen_test(Codegen *cg, Expr *cond, const char *message) {
  char *msg = cg_string(message);
  char *test = malloc(256);
  const char *cmp;

  if (cond->stmt.kind == BinaryExprAst && is_cmp(((BinaryExpr *)cond)->operator, &cmp)) {
    BinaryExpr *bin = (BinaryExpr *)cond;
    Opnd a = gen_opnd(cg, bin->left, an_is_pure((Stmt *)bin->right));
    Opnd b = gen_opnd(cg, bin->right, 1);
    cg_location(cg, (Stmt *)cond);
    snprintf(test, 256, "zrt_test_%s(%s, %s, %d, %d, %s)", cmp, a.code, b.code, a.owned, b.owned, msg);
  } else {
    Opnd a = gen_opnd(cg, cond, 1);
    cg_location(cg, cg->node);
    snprintf(test, 256, "zrt_cond(%s, %d, %s)", a.code, a.owned, msg);
  }
  free(msg);
  return test;
}

int gen_if(Codegen *cg, IfExpr *node, int want, int ret_ok) {
  int result = want ? cg_id(cg) : -1;

  if (want) cg_line(cg, "ZoxVal t%d;", result);
  cg_open(cg);

  int is_env = an_needs_env((Stmt *)node->condition, 0) ||
               an_needs_env_list(node->body, node->body_count);
  Scope *sc = cg_push_scope(cg, is_env, "if_env");
  char *test = gen_test(cg, node->condition, "Condition of '?' must be a boolean.\n");
  int   cond_vars = sc->nvars;

  cg_line(cg, "if (%s) {", test);
  free(test);
  cg->indent++;
  cg->ret_ok = ret_ok;
  gen_block(cg, node->body, node->body_count, result, BLOCK_PLAIN);
  cg->ret_ok = 0;
  cg_scope_cleanup(cg, sc, sc->nvars);
  cg->indent--;
  cg_line(cg, "} else {");
  cg->indent++;
  cg_scope_cleanup(cg, sc, cond_vars);
  cg_pop_scope(cg);

  if (node->else_if != NULL) {
    int t = gen_if(cg, (IfExpr *)node->else_if, want, ret_ok);
    if (want) cg_line(cg, "t%d = t%d;", result, t);
  } else if (node->else_body != NULL) {
    Scope *else_sc = cg_push_scope(cg, an_needs_env_list(node->else_body, node->else_body_count),
                                   "else_env");
    cg->ret_ok = ret_ok;
    gen_block(cg, node->else_body, node->else_body_count, result, BLOCK_PLAIN);
    cg->ret_ok = 0;
    cg_scope_cleanup(cg, else_sc, else_sc->nvars);
    cg_pop_scope(cg);
  } else if (want) {
    cg_line(cg, "t%d = MK_NIL();", result);
  }
  cg->indent--;
  cg_line(cg, "}");
  cg_close(cg);
  return result;
}

/* One pass of a loop body, in a scope of its own. */
static void gen_loop_body(Codegen *cg, Stmt **body, size_t body_count, int result,
                          const char *scope_name, int ret_ok) {
  Scope *sc = cg_push_scope(cg, an_needs_env_list(body, body_count), scope_name);
  /* Drop the previous pass's value first: holding it would make a list the
     body appends to look shared and force a copy every pass. */
  if (result >= 0) cg_line(cg, "zrt_release(t%d);", result);
  cg->ret_ok = ret_ok;
  gen_block(cg, body, body_count, result, BLOCK_PLAIN);
  cg->ret_ok = 0;
  cg_scope_cleanup(cg, sc, sc->nvars);
  cg_pop_scope(cg);
  cg_line(cg, "if (zrt_loop_cf()) break;");
}

int gen_while(Codegen *cg, WhileExpr *node, int want, int ret_ok) {
  int result = want ? cg_id(cg) : -1;

  if (want) cg_line(cg, "ZoxVal t%d = MK_NIL();", result);
  cg_open(cg);
  int is_env = an_needs_env((Stmt *)node->condition, 1) ||
               an_needs_env_list(node->body, node->body_count);
  Scope *sc = cg_push_scope(cg, is_env, "while_env");
  cg_line(cg, "for (;;) {");
  cg->indent++;
  char *test = gen_test(cg, node->condition, "Condition of '#' must be a boolean.\n");
  cg_line(cg, "if (!%s) break;", test);
  free(test);
  gen_loop_body(cg, node->body, node->body_count, result, "while_env_loop", want ? 0 : ret_ok);
  cg->indent--;
  cg_line(cg, "}");
  cg_scope_cleanup(cg, sc, sc->nvars);
  cg_pop_scope(cg);
  cg_close(cg);
  return result;
}

int gen_for(Codegen *cg, ForExpr *node, int want, int ret_ok) {
  int result = want ? cg_id(cg) : -1;

  if (want) cg_line(cg, "ZoxVal t%d = MK_NIL();", result);
  cg_open(cg);
  int is_env = an_needs_env((Stmt *)node->initialization, 0) ||
               an_needs_env((Stmt *)node->condition, 1) ||
               an_needs_env((Stmt *)node->increment, 1) ||
               an_needs_env_list(node->body, node->body_count);
  Scope *sc = cg_push_scope(cg, is_env, "for_env");
  cg_open(cg);
  gen_expr(cg, node->initialization, 0);
  cg_close(cg);
  cg_line(cg, "for (;;) {");
  cg->indent++;
  char *test = gen_test(cg, node->condition, "Condition of '@' must be a boolean.\n");
  cg_line(cg, "if (!%s) break;", test);
  free(test);
  gen_loop_body(cg, node->body, node->body_count, result, "for_env_loop", want ? 0 : ret_ok);
  cg_open(cg);
  gen_expr(cg, node->increment, 0);
  cg_close(cg);
  cg->indent--;
  cg_line(cg, "}");
  cg_scope_cleanup(cg, sc, sc->nvars);
  cg_pop_scope(cg);
  cg_close(cg);
  return result;
}

int gen_scoped_block(Codegen *cg, ScopedBlockExpr *node, int want) {
  /* Even an empty block catches an incoming `_>>`, including when unused. */
  int result = cg_id(cg);
  int block_label = cg_id(cg);
  int saved_ret_label = cg->ret_label, saved_ret_var = cg->ret_var;
  int saved_ret_used = cg->ret_used, saved_ret_ok = cg->ret_ok;
  Scope *saved_ret_scope = cg->ret_scope;

  cg_line(cg, "ZoxVal t%d;", result);
  cg_open(cg);
  Scope *sc = cg_push_scope(cg, an_needs_env_list(node->body, node->body_count), "block_env");
  cg->ret_label = block_label;
  cg->ret_var   = result;
  cg->ret_scope = sc;
  cg->ret_used  = 0;
  cg->ret_ok    = 1;
  gen_block(cg, node->body, node->body_count, result, BLOCK_PLAIN);
  if (cg->ret_used) cg_line(cg, "zret_%d: ;", block_label);
  cg->ret_label = saved_ret_label;
  cg->ret_var   = saved_ret_var;
  cg->ret_scope = saved_ret_scope;
  cg->ret_used  = saved_ret_used;
  cg->ret_ok    = saved_ret_ok;
  cg_line(cg, "zrt_block_catch(&t%d);", result);
  cg_scope_cleanup(cg, sc, sc->nvars);
  cg_pop_scope(cg);
  cg_close(cg);
  if (!want) {
    cg_line(cg, "zrt_release(t%d);", result);
    return -1;
  }
  return result;
}

int gen_match(Codegen *cg, MatchExpr *node, int want) {
  int result = want ? cg_id(cg) : -1;
  int end_label = cg_id(cg);
  int has_goto = 0;

  if (want) cg_line(cg, "ZoxVal t%d = MK_NIL();", result);
  cg_open(cg);
  int target = gen_expr(cg, node->target, 1);
  for (size_t i = 0; i < node->case_count; i++) {
    MatchCase *c = node->cases[i];
    int is_last = (i == node->case_count - 1) || (c->condition == NULL);
    cg_open(cg);
    if (c->condition != NULL) {
      Opnd o = gen_opnd(cg, c->condition, 1);
      int m = cg_id(cg);
      cg_line(cg, "int m%d = zrt_match(t%d, %s);", m, target, o.code);
      opnd_drop(cg, &o);
      cg_line(cg, "if (m%d) {", m);
      cg->indent++;
    }
    int branch = gen_expr(cg, node->cases[i]->branch, want);
    if (want) cg_line(cg, "t%d = t%d;", result, branch);
    if (!is_last) {
      cg_line(cg, "goto zm_%d;", end_label); /* first match wins */
      has_goto = 1;
    }
    if (c->condition != NULL) {
      cg->indent--;
      cg_line(cg, "}");
    }
    cg_close(cg);
    if (c->condition == NULL) break; /* cases after a wildcard never run */
  }
  if (has_goto) cg_line(cg, "zm_%d: ;", end_label);
  cg_line(cg, "zrt_release(t%d);", target);
  cg_close(cg);
  return result;
}

/* ---- Functions --------------------------------------------------------------

   Every function becomes zd_<N>(closure_env, params...), which takes over the
   caller's reference to each argument, and a zf_<N>(closure_env, args) adapter
   with the signature FunctionVal.compiled expects.

   A function defined by the program body whose body needs no Environment keeps
   its parameters and locals in C locals. Any other function runs in a func_env
   exactly like the interpreter's. */

static void write_string_array(FILE *f, const char *name, char **items, size_t count) {
  fprintf(f, "static char *%s[] = {", name);
  for (size_t i = 0; i < count; i++) {
    cg_write_string(f, items[i]);
    fputs(", ", f);
  }
  fputs("NULL};\n", f);
}

static int distinct_params(FuncDef *node) {
  for (size_t i = 0; i < node->param_count; i++) {
    for (size_t j = i + 1; j < node->param_count; j++) {
      if (!strcmp(node->params[i], node->params[j])) return 0;
    }
  }
  return 1;
}

int gen_func_def(Codegen *cg, FuncDef *node, int top_level, int want) {
  size_t    n = node->param_count;
  NameInfo *ni = top_level ? an_find_name(cg, node->name) : NULL;
  int       is_global = ni && ni->is_top_fn;
  int       fn = is_global ? ni->fn_id : cg_id(cg);
  int       ce = cg_id(cg);
  int       result = cg_id(cg);
  int       is_static = (top_level || !an_writes_outer(node)) && distinct_params(node) &&
                        !an_needs_env_list(node->body, node->body_count);
  char      params_name[64];
  int      *param_ids = calloc(n ? n : 1, sizeof(int));

  snprintf(params_name, sizeof(params_name), "zf_%d_params", fn);
  write_string_array(cg->decls, params_name, node->params, n);

  /* Prototype of the direct entry; the parameters are named as the body will
     use them. Global functions already emitted their forward prototype. */
  char *proto_buf = NULL;
  size_t proto_len = 0;
  FILE *proto = open_memstream(&proto_buf, &proto_len);
  fprintf(proto, "static ZoxVal zd_%d(Environment *e%d", fn, ce);
  for (size_t i = 0; i < n; i++) {
    param_ids[i] = cg_id(cg);
    fprintf(proto, ", ZoxVal %c%d", is_static ? 'v' : 'p', param_ids[i]);
  }
  fputc(')', proto);
  fclose(proto);
  if (!is_global) fprintf(cg->decls, "%s;\n", proto_buf);

  /* The body, into buffers of its own. */
  FILE  *saved_out = cg->out, *saved_hoist = cg->hoist;
  int    saved_indent = cg->indent, saved_self = cg->self_fn, saved_in_fn = cg->in_fn;
  int    saved_lazy = cg->top_lazy, saved_used = cg->top_used;
  int    saved_ret_label = cg->ret_label, saved_ret_var = cg->ret_var;
  int    saved_ret_used = cg->ret_used, saved_ret_ok = cg->ret_ok;
  Scope *saved_ret_scope = cg->ret_scope;
  char   saved_top[sizeof(cg->top_code)];
  memcpy(saved_top, cg->top_code, sizeof(saved_top));
  Scope *saved_scope = cg->scope;
  char  *body_buf = NULL, *hoist_buf = NULL;
  size_t body_len = 0, hoist_len = 0;

  cg->out    = open_memstream(&body_buf, &body_len);
  cg->hoist  = open_memstream(&hoist_buf, &hoist_len);
  cg->indent = 1;
  cg->in_fn++;
  if (is_global) cg->self_fn = (int)(ni - cg->names);
  /* A function defined by the program body closes over the global (or module)
     scope itself; any other finds it by walking up from its closure. */
  if (top_level) {
    snprintf(cg->top_code, sizeof(cg->top_code), "e%d", ce);
    cg->top_lazy = 0;
  } else {
    snprintf(cg->top_code, sizeof(cg->top_code), "zt%d", fn);
    cg->top_lazy = 1;
    cg->top_used = 0;
  }

  /* Names resolve against this function alone: what it does not declare is
     looked up at run time in its closure environment. */
  cg->scope     = NULL;
  cg->ret_label = fn;
  cg->ret_var   = result;
  cg->ret_used  = 0;
  cg->ret_ok    = 1;
  cg_line(cg, "ErrorCursor zcaller = error_cursor;");
  cg_location(cg, (Stmt *)node);
  cg_line(cg, "(void)e%d;", ce);
  cg_line(cg, "ZoxVal t%d;", result);
  if (is_static) {
    cg_push_closure_scope(cg, ce);
    Scope *root = cg_push_scope(cg, 0, NULL);
    cg->ret_scope = root;
    for (size_t i = 0; i < n; i++) {
      Var *v = cg_declare_static(cg, node->params[i], 1);
      v->id = param_ids[i];
    }
    gen_block(cg, node->body, node->body_count, result, BLOCK_FUNC);
    if (cg->ret_used) cg_line(cg, "zret_%d: ;", fn);
    cg_scope_cleanup(cg, root, root->nvars);
  } else {
    int env = cg_id(cg);
    cg_line(cg, "Environment *e%d = create_environment(e%d, \"func_env\");", env, ce);
    for (size_t i = 0; i < n; i++) {
      char *name = cg_string(node->params[i]);
      cg_line(cg, "declare_var(e%d, %s, p%d);", env, name, param_ids[i]);
      cg_line(cg, "zrt_release(p%d);", param_ids[i]);
      free(name);
    }
    Scope *root = cg_push_closure_scope(cg, env); /* the func_env itself */
    cg->ret_scope = root;
    gen_block(cg, node->body, node->body_count, result, BLOCK_FUNC);
    if (cg->ret_used) cg_line(cg, "zret_%d: ;", fn);
    cg_line(cg, "free_environment(e%d);", env);
  }
  cg_line(cg, "error_cursor = zcaller;");
  cg_line(cg, "return t%d;", result);
  if (cg->top_lazy && cg->top_used) {
    fprintf(cg->hoist, "  Environment *zt%d = zrt_top(e%d);\n", fn, ce);
  }
  fclose(cg->out);
  fclose(cg->hoist);
  cg->top_lazy  = saved_lazy;
  cg->top_used  = saved_used;
  memcpy(cg->top_code, saved_top, sizeof(saved_top));

  cg->out       = saved_out;
  cg->hoist     = saved_hoist;
  cg->indent    = saved_indent;
  cg->scope     = saved_scope;
  cg->in_fn     = saved_in_fn;
  cg->self_fn   = saved_self;
  cg->ret_label = saved_ret_label;
  cg->ret_var   = saved_ret_var;
  cg->ret_scope = saved_ret_scope;
  cg->ret_used  = saved_ret_used;
  cg->ret_ok    = saved_ret_ok;

  fprintf(cg->funcs, "/* %s */\n%s {\n%s%s}\n\n", node->name, proto_buf, hoist_buf, body_buf);
  fprintf(cg->funcs, "static ZoxVal zf_%d(Environment *e, ZoxVal *args) {\n", fn);
  fprintf(cg->funcs, "  %sreturn zd_%d(e", n ? "" : "(void)args; ", fn);
  for (size_t i = 0; i < n; i++) fprintf(cg->funcs, ", args[%zu]", i);
  fputs(");\n}\n\n", cg->funcs);
  free(proto_buf);
  free(body_buf);
  free(hoist_buf);
  free(param_ids);

  int   t = cg_id(cg);
  cg_line(cg, "ZoxVal t%d = zrt_func_def(e%d, \"%s\", %s, %zu, zf_%d);",
          t, cg_cur_env(cg), node->name, params_name, n, fn);
  if (is_global && ni->needs_def_flag) {
    fprintf(cg->decls, "static int zdef_%d = 0;\n", fn);
    cg_line(cg, "zdef_%d = 1;", fn);
  }
  if (!want) {
    cg_line(cg, "zrt_release(t%d);", t);
    return -1;
  }
  return t;
}

/* Declarations without sub-expressions run through the evaluator itself, on a
   static copy of their AST node. */
int gen_type_declaration(Codegen *cg, TypeDeclaration *node, int top_level, int want) {
  int  id = cg_id(cg);
  char fields_name[64];

  snprintf(fields_name, sizeof(fields_name), "ztype_%d_fields", id);
  write_string_array(cg->decls, fields_name, node->fields, node->field_count);
  fprintf(cg->decls, "static TypeDeclaration ztype_%d = {{TypeDeclarationAst}, ", id);
  cg_write_string(cg->decls, node->name);
  fprintf(cg->decls, ", %s, %zu};\n", fields_name, node->field_count);

  int t = cg_id(cg);
  cg_line(cg, "ZoxVal t%d = eval_type_declaration(&ztype_%d, e%d);", t, id, cg_cur_env(cg));
  if (top_level) {
    NameInfo *ni = an_find_name(cg, node->name);
    if (ni && ni->is_top_type) {
      cg_line(cg, "zty_%d = zox_as_type(t%d);", ni->type_id, t);
    }
  }
  if (!want) {
    cg_line(cg, "zrt_release(t%d);", t);
    return -1;
  }
  return t;
}

int gen_import(Codegen *cg, ImportStmt *node, int want) {
  int id = cg_id(cg);

  for (size_t i = 0; i < node->import_count; i++) {
    fprintf(cg->decls, "static ImportItem zimport_%d_%zu = {", id, i);
    cg_write_string(cg->decls, node->imports[i]->name);
    fputs(", ", cg->decls);
    cg_write_string(cg->decls, node->imports[i]->alias);
    fputs("};\n", cg->decls);
  }
  fprintf(cg->decls, "static ImportItem *zimport_%d_items[] = {", id);
  for (size_t i = 0; i < node->import_count; i++) {
    fprintf(cg->decls, "&zimport_%d_%zu, ", id, i);
  }
  fputs("NULL};\n", cg->decls);
  fprintf(cg->decls, "static ImportStmt zimport_%d = {{ImportAst}, ", id);
  cg_write_string(cg->decls, node->module_name);
  fprintf(cg->decls, ", zimport_%d_items, %zu};\n", id, node->import_count);

  int t = cg_id(cg);
  int module = cg_module_index(cg, node->module_name);
  if (module >= 0) {
    cg_line(cg, "ZoxVal t%d = eval_import_compiled(&zimport_%d, e%d, zmod_%d);",
            t, id, cg_cur_env(cg), module);
  } else {
    cg_line(cg, "ZoxVal t%d = eval_import_stmt(&zimport_%d, e%d);", t, id, cg_cur_env(cg));
  }
  if (!want) {
    cg_line(cg, "zrt_release(t%d);", t);
    return -1;
  }
  return t;
}
