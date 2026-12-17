/* Evaluator core: ControlFlow, eval_program, evaluate. */
#include "eval_internal.h"

/* Lightweight break/continue/return propagation without longjmp. */
ControlFlowKind cf_signal    = CF_NONE;
RuntimeVal     *cf_return_val = NULL;

void cf_set_return(RuntimeVal *val) {
  cf_signal = CF_RETURN;
  if (cf_return_val) release(cf_return_val);
  cf_return_val = val;
}

RuntimeVal *cf_take_return_val(void) {
  RuntimeVal *v = cf_return_val ? cf_return_val : (RuntimeVal *)MK_NIL();
  cf_return_val = NULL;
  return v;
}

RuntimeVal *eval_program(Program *program, Environment *env) {
  if (program->body_count == 0) {
    return (RuntimeVal *)MK_NIL();
  }
  ErrorCursor caller = error_cursor;
  error_cursor.file = program->source_name;
  RuntimeVal *lastEvaluated = NULL;
  for (size_t i = 0; i < program->body_count; i++) {
    RuntimeVal *result = evaluate(program->body[i], env);
    RuntimeVal *old = lastEvaluated;
    lastEvaluated = result;
    if (old != NULL) {
      release(old);
    }
  }
  error_cursor = caller;
  return lastEvaluated;
}

static RuntimeVal *eval_append_node(BinaryExpr *binop, Environment *env) {
  RuntimeVal *lhs, *rhs;
  if (is_lvalue_expr(binop->left)) {
    /* `xs << v` appends in place to the variable (or element) xs names. */
    rhs = evaluate(&(binop->right->stmt), env);
    RuntimeVal **slot = resolve_slot(binop->left, env);
    if ((*slot)->type == LIST_T) slot_make_unique(slot);
    lhs = *slot;
    retain(lhs);
  } else {
    lhs = evaluate(&(binop->left->stmt), env);
    rhs = evaluate(&(binop->right->stmt), env);
    if (lhs->type == LIST_T) slot_make_unique(&lhs);
  }
  RuntimeVal *result = eval_binary_expr_evaluated(lhs, rhs, binop->operator);
  release(lhs);
  release(rhs);
  return result;
}

static RuntimeVal *eval_binary_node(BinaryExpr *binop, Environment *env) {
  if (!strcmp(binop->operator, "<<")) return eval_append_node(binop, env);

  RuntimeVal *lhs = evaluate(&(binop->left->stmt), env);
  RuntimeVal *rhs = evaluate(&(binop->right->stmt), env);
  RuntimeVal *result = NULL;
  /* A temporary nobody else holds can absorb the right side instead of copying. */
  if (lhs->ref_count == 1 && lhs->type == rhs->type && !strcmp(binop->operator, "+") &&
      (lhs->type == LIST_T || lhs->type == DICT_T)) {
    result = eval_concat_into_owned(lhs, rhs);
  } else {
    result = eval_binary_expr_evaluated(lhs, rhs, binop->operator);
  }
  release(lhs);
  release(rhs);
  return result;
}

static RuntimeVal *eval_return_node(ReturnStmt *ret, Environment *env) {
  RuntimeVal *val = ret->value ? evaluate(&(ret->value->stmt), env) : (RuntimeVal *)MK_NIL();
  cf_set_return(val);
  return (RuntimeVal *)MK_NIL();
}

static RuntimeVal *eval_result_return_node(ReturnStmt *ret, Environment *env, const char *key) {
  RuntimeVal *val = ret->value ? evaluate(&(ret->value->stmt), env) : (RuntimeVal *)MK_NIL();
  DictVal *res = MK_DICT(1);
  dict_set_val(res, key, val);
  cf_set_return((RuntimeVal *)res);
  release(val);
  return (RuntimeVal *)MK_NIL();
}

static RuntimeVal *eval_unwrap_node(UnwrapExpr *u, Environment *env) {
  RuntimeVal *val = evaluate(&(u->expr->stmt), env);
  if (val->type != DICT_T) error("Unwrap operator !? expects a result dictionary {ok: v} or {err: v}.");
  DictVal *d = (DictVal *)val;
  RuntimeVal *err_val = dict_get_val(d, "err");
  if (err_val) {
    /* Propagate early return: the value IS the result dict. */
    cf_set_return(val);
    release(err_val);
    return (RuntimeVal *)MK_NIL();
  }
  RuntimeVal *ok_val = dict_get_val(d, "ok");
  if (!ok_val) error("Unwrap operator !? expects a result dictionary with 'ok' or 'err' key.");
  release(val); /* dict_get_val already gave us our own reference */
  return ok_val; /* caller takes ownership */
}

RuntimeVal *evaluate(Stmt *astNode, Environment *env) {
  RuntimeVal *result = NULL;
  ErrorCursor caller = error_cursor;
  if (astNode->line > 0) {
    error_cursor.line = astNode->line;
    error_cursor.column = astNode->column;
  }

  switch (astNode->kind) {
  case ProgramAst:
    result = eval_program((Program *)astNode, env);
    break;
  case BooleanLiteralAst:
    result = (RuntimeVal *)MK_BOOL(((BooleanLiteral *)astNode)->value);
    break;
  case NilAst:
    result = (RuntimeVal *)MK_NIL();
    break;
  case NumericLiteralAst:
    result = (RuntimeVal *)MK_NUMBER(((NumericLiteral *)astNode)->value);
    break;
  case IdentifierAst:
    result = eval_identifier_expr((Identifier *)astNode, env);
    break;
  case BinaryExprAst:
    result = eval_binary_node((BinaryExpr *)astNode, env);
    break;
  case VarDeclarationAst:
    result = eval_var_expr((VarDeclaration *)astNode, env);
    break;
  case AssignVarAst:
    result = eval_assign_var_expr((AssignVar *)astNode, env);
    break;
  case IfAst:
    result = eval_if_expr((IfExpr *)astNode, env);
    break;
  case WhileAst:
    result = eval_while_expr((WhileExpr *)astNode, env);
    break;
  case MatchAst:
    result = eval_match_expr((MatchExpr *)astNode, env);
    break;
  case ForAst:
    result = eval_for_expr((ForExpr *)astNode, env);
    break;
  case ScopedBlockAst:
    result = eval_scoped_block((ScopedBlockExpr *)astNode, env);
    break;
  case StringLiteralAst:
    result = eval_string_literal((StringLiteral *)astNode);
    break;
  case FuncDefAst:
    result = eval_func_def((FuncDef *)astNode, env);
    break;
  case TypeDeclarationAst:
    result = eval_type_declaration((TypeDeclaration *)astNode, env);
    break;
  case CallExprAst:
    result = eval_call_expr((CallExpr *)astNode, env);
    break;
  case MemberExprAst:
    result = eval_member_expr((MemberExpr *)astNode, env);
    break;
  case AssignMemberExprAst:
    result = eval_assign_member_expr((AssignMemberExpr *)astNode, env);
    break;
  case ListLiteralAst:
    result = eval_list_literal((ListLiteral *)astNode, env);
    break;
  case DictLiteralAst:
    result = eval_dict_literal((DictLiteral *)astNode, env);
    break;
  case ListIndexAst:
    result = eval_list_index((ListIndex *)astNode, env);
    break;
  case DictKeyAst:
    result = eval_dict_key((DictKey *)astNode, env);
    break;
  case AssignListVarAst:
    result = eval_assign_list_var_expr((AssignListVar *)astNode, env);
    break;
  case AssignDictVarAst:
    result = eval_assign_dict_var_expr((AssignDictVar *)astNode, env);
    break;
  case ImportAst:
    result = eval_import_stmt((ImportStmt *)astNode, env);
    break;
  case AssignListExprAst:
    result = eval_assign_list_expr((AssignListExpr *)astNode, env);
    break;
  case AssignDictExprAst:
    result = eval_assign_dict_expr((AssignDictExpr *)astNode, env);
    break;
  case UnaryExprAst:
    result = eval_unary_expr((UnaryExpr *)astNode, env);
    break;
  case BreakAst:
    cf_signal = CF_BREAK;
    result = (RuntimeVal *)MK_NIL();
    break;
  case ContinueAst:
    cf_signal = CF_CONTINUE;
    result = (RuntimeVal *)MK_NIL();
    break;
  case ReturnAst:
    result = eval_return_node((ReturnStmt *)astNode, env);
    break;
  case ReturnSuccessAst:
    result = eval_result_return_node((ReturnStmt *)astNode, env, "ok");
    break;
  case ReturnErrorAst:
    result = eval_result_return_node((ReturnStmt *)astNode, env, "err");
    break;
  case UnwrapAst:
    result = eval_unwrap_node((UnwrapExpr *)astNode, env);
    break;
  default: error("This AST Node has not yet been setup for interpretation.\n");
  }
  error_cursor = caller;
  return result;
}

