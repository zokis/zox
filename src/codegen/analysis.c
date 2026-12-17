/* Static facts about the AST that the code generator relies on. */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

static void each_list(Stmt **list, size_t count, ChildKind kind, ChildFn fn, void *data) {
  for (size_t i = 0; i < count; i++) fn(list[i], kind, data);
}

#define CHILD(x, kind) do { if (x) fn((Stmt *)(x), (kind), data); } while (0)

/* Calls fn on every child of n, saying how the child runs relative to n. */
void an_each_child(Stmt *n, ChildFn fn, void *data) {
  switch (n->kind) {
    case ProgramAst: {
      Program *p = (Program *)n;
      each_list(p->body, p->body_count, CH_SAME, fn, data);
      break;
    }
    case UnaryExprAst: CHILD(((UnaryExpr *)n)->expr, CH_SAME); break;
    case BinaryExprAst: {
      BinaryExpr *b = (BinaryExpr *)n;
      CHILD(b->left, CH_SAME);
      CHILD(b->right, CH_SAME);
      break;
    }
    case VarDeclarationAst: CHILD(((VarDeclaration *)n)->value, CH_SAME); break;
    case AssignVarAst: CHILD(((AssignVar *)n)->value, CH_SAME); break;
    case AssignListVarAst: {
      AssignListVar *a = (AssignListVar *)n;
      CHILD(a->value, CH_SAME);
      CHILD(a->index, CH_SAME);
      break;
    }
    case AssignDictVarAst: {
      AssignDictVar *a = (AssignDictVar *)n;
      CHILD(a->value, CH_SAME);
      CHILD(a->key, CH_SAME);
      break;
    }
    case IfAst: {
      IfExpr *i = (IfExpr *)n;
      CHILD(i->condition, CH_SCOPED);
      each_list(i->body, i->body_count, CH_SCOPED, fn, data);
      CHILD(i->else_if, CH_SAME);
      each_list(i->else_body, i->else_body_count, CH_SCOPED, fn, data);
      break;
    }
    case WhileAst: {
      WhileExpr *w = (WhileExpr *)n;
      CHILD(w->condition, CH_REPEAT);
      each_list(w->body, w->body_count, CH_SCOPED, fn, data);
      break;
    }
    case ForAst: {
      ForExpr *f = (ForExpr *)n;
      CHILD(f->initialization, CH_SCOPED);
      CHILD(f->condition, CH_REPEAT);
      CHILD(f->increment, CH_REPEAT);
      each_list(f->body, f->body_count, CH_SCOPED, fn, data);
      break;
    }
    case FuncDefAst: {
      FuncDef *f = (FuncDef *)n;
      each_list(f->body, f->body_count, CH_FUNC, fn, data);
      break;
    }
    case CallExprAst: {
      CallExpr *c = (CallExpr *)n;
      CHILD(c->callee, CH_SAME);
      for (size_t i = 0; i < c->arg_count; i++) CHILD(c->arguments[i], CH_SAME);
      break;
    }
    case ListLiteralAst: {
      ListLiteral *l = (ListLiteral *)n;
      for (size_t i = 0; i < l->element_count; i++) CHILD(l->elements[i], CH_SAME);
      break;
    }
    case DictLiteralAst: {
      DictLiteral *d = (DictLiteral *)n;
      for (size_t i = 0; i < d->element_count; i++) {
        CHILD(d->keys[i], CH_SAME);
        CHILD(d->values[i], CH_SAME);
      }
      break;
    }
    case ListIndexAst: {
      ListIndex *l = (ListIndex *)n;
      CHILD(l->list, CH_SAME);
      CHILD(l->start, CH_SAME);
      CHILD(l->end, CH_SAME);
      break;
    }
    case DictKeyAst: {
      DictKey *d = (DictKey *)n;
      CHILD(d->dict, CH_SAME);
      CHILD(d->key, CH_SAME);
      break;
    }
    case AssignListExprAst: {
      AssignListExpr *a = (AssignListExpr *)n;
      CHILD(a->target, CH_SAME);
      CHILD(a->index, CH_SAME);
      CHILD(a->value, CH_SAME);
      break;
    }
    case AssignDictExprAst: {
      AssignDictExpr *a = (AssignDictExpr *)n;
      CHILD(a->target, CH_SAME);
      CHILD(a->key, CH_SAME);
      CHILD(a->value, CH_SAME);
      break;
    }
    case AssignMemberExprAst: {
      AssignMemberExpr *a = (AssignMemberExpr *)n;
      CHILD(a->object, CH_SAME);
      CHILD(a->value, CH_SAME);
      break;
    }
    case MemberExprAst: CHILD(((MemberExpr *)n)->object, CH_SAME); break;
    case ScopedBlockAst: {
      ScopedBlockExpr *b = (ScopedBlockExpr *)n;
      each_list(b->body, b->body_count, CH_SCOPED, fn, data);
      break;
    }
    case ReturnAst:
    case ReturnSuccessAst:
    case ReturnErrorAst: CHILD(((ReturnStmt *)n)->value, CH_SAME); break;
    case UnwrapAst: CHILD(((UnwrapExpr *)n)->expr, CH_SAME); break;
    case MatchAst: {
      MatchExpr *m = (MatchExpr *)n;
      CHILD(m->target, CH_SAME);
      for (size_t i = 0; i < m->case_count; i++) {
        CHILD(m->cases[i]->condition, CH_COND);
        CHILD(m->cases[i]->branch, CH_COND);
      }
      break;
    }
    default: break;
  }
}

/* ---- Does a scope need its Environment? -------------------------------------
   Yes when its subtree holds a function definition (the closure captures every
   visible local), an import or a type declaration (both declare into the
   Environment), or a declaration that does not run exactly once per scope
   instance: in a loop condition or increment, or in a match case. */

typedef struct {
  int unsafe;
  int found;
} NeCtx;

static void ne_child(Stmt *child, ChildKind kind, void *data) {
  NeCtx *c = data;
  if (c->found) return;
  int unsafe = kind == CH_SAME ? c->unsafe : kind == CH_SCOPED ? 0 : 1;
  c->found = an_needs_env(child, unsafe);
}

int an_needs_env(Stmt *n, int unsafe) {
  if (!n) return 0;
  switch (n->kind) {
    case FuncDefAst:
    case ImportAst:
    case TypeDeclarationAst: return 1;
    case VarDeclarationAst:
      if (unsafe) return 1;
      break;
    default: break;
  }
  NeCtx c = {unsafe, 0};
  an_each_child(n, ne_child, &c);
  return c.found;
}

int an_needs_env_list(Stmt **list, size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (an_needs_env(list[i], 0)) return 1;
  }
  return 0;
}

/* ---- Can a statement set a control-flow signal? ---------------------------- */

static void sig_child(Stmt *child, ChildKind kind, void *data) {
  int *found = data;
  if (*found || kind == CH_FUNC) return;
  *found = an_has_signal(child);
}

int an_has_signal(Stmt *n) {
  if (!n) return 0;
  switch (n->kind) {
    case BreakAst:
    case ContinueAst:
    case ReturnAst:
    case ReturnSuccessAst:
    case ReturnErrorAst:
    case UnwrapAst:
    case CallExprAst: /* a callee can leave break/continue pending */
    case ImportAst: return 1;
    default: break;
  }
  int found = 0;
  an_each_child(n, sig_child, &found);
  return found;
}

/* ---- Can an expression change a variable or run arbitrary code? ----------- */

static void pure_child(Stmt *child, ChildKind kind, void *data) {
  int *pure = data;
  (void)kind;
  if (*pure) *pure = an_is_pure(child);
}

int an_is_pure(Stmt *n) {
  if (!n) return 1;
  switch (n->kind) {
    case BooleanLiteralAst:
    case NilAst:
    case NumericLiteralAst:
    case StringLiteralAst:
    case IdentifierAst: return 1;
    case BinaryExprAst:
      if (!strcmp(((BinaryExpr *)n)->operator, "<<")) return 0;
      break;
    case UnaryExprAst:
    case ListLiteralAst:
    case DictLiteralAst:
    case ListIndexAst:
    case DictKeyAst:
    case MemberExprAst: break;
    default: return 0;
  }
  int pure = 1;
  an_each_child(n, pure_child, &pure);
  return pure;
}

/* ---- Names ------------------------------------------------------------------ */

NameInfo *an_find_name(Codegen *cg, const char *name) {
  for (size_t i = 0; i < cg->nnames; i++) {
    if (!strcmp(cg->names[i].name, name)) return &cg->names[i];
  }
  return NULL;
}

static NameInfo *name_entry(Codegen *cg, const char *name) {
  NameInfo *ni = an_find_name(cg, name);
  if (ni) return ni;
  if (cg->nnames == cg->names_cap) {
    cg->names_cap = cg->names_cap ? cg->names_cap * 2 : 32;
    cg->names = realloc(cg->names, cg->names_cap * sizeof(NameInfo));
  }
  ni = &cg->names[cg->nnames++];
  memset(ni, 0, sizeof(*ni));
  ni->name = strdup(name);
  return ni;
}

static void scan(Codegen *cg, Stmt *n);

static void scan_child(Stmt *child, ChildKind kind, void *data) {
  (void)kind;
  scan(data, child);
}

/* Counts every place a name is declared or assigned. A global function with a
   single declaration and no assignment can only ever mean that function. */
static void scan(Codegen *cg, Stmt *n) {
  switch (n->kind) {
    case VarDeclarationAst: name_entry(cg, ((VarDeclaration *)n)->varname)->decls++; break;
    case AssignVarAst: name_entry(cg, ((AssignVar *)n)->varname)->assigned = 1; break;
    case TypeDeclarationAst: name_entry(cg, ((TypeDeclaration *)n)->name)->decls++; break;
    case FuncDefAst: {
      FuncDef *f = (FuncDef *)n;
      name_entry(cg, f->name)->decls++;
      for (size_t i = 0; i < f->param_count; i++) name_entry(cg, f->params[i])->decls++;
      break;
    }
    case ImportAst: {
      ImportStmt *im = (ImportStmt *)n;
      for (size_t i = 0; i < im->import_count; i++) {
        ImportItem *item = im->imports[i];
        name_entry(cg, item->alias ? item->alias : item->name)->decls++;
      }
      break;
    }
    default: break;
  }
  an_each_child(n, scan_child, cg);
}

void an_collect_names(Codegen *cg, Program *program) {
  for (size_t i = 0; i < program->body_count; i++) scan(cg, program->body[i]);
  for (size_t i = 0; i < program->body_count; i++) {
    Stmt *s = program->body[i];
    if (s->kind != FuncDefAst) continue;
    FuncDef *f = (FuncDef *)s;
    NameInfo *ni = name_entry(cg, f->name);
    if (ni->decls == 1 && !ni->assigned) {
      ni->is_top_fn = 1;
      ni->param_count = f->param_count;
      ni->def_index = (int)i;
    }
  }
}
