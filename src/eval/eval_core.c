/* Evaluator core: ControlFlow, eval_program, evaluate. */
#include "eval_internal.h"

/* Lightweight break/continue/return propagation without longjmp. */
ControlFlowKind cf_signal     = CF_NONE;
ZoxVal          cf_return_val = ZOX_EMPTY_INIT;

void cf_set_return(ZoxVal val) {
  cf_signal = CF_RETURN;
  release(cf_return_val);
  cf_return_val = val;
}

ZoxVal cf_take_return_val(void) {
  ZoxVal v = zox_is_empty(cf_return_val) ? MK_NIL() : cf_return_val;
  cf_return_val = ZOX_EMPTY;
  return v;
}

ZoxVal eval_program(Program *program, Environment *env) {
  if (program->body_count == 0) {
    return MK_NIL();
  }
  ErrorCursor caller = error_cursor;
  error_cursor.file = program->source_name;
  ZoxVal lastEvaluated = ZOX_EMPTY;
  for (size_t i = 0; i < program->body_count; i++) {
    ZoxVal result = evaluate(program->body[i], env);
    ZoxVal old = lastEvaluated;
    lastEvaluated = result;
    release(old);
  }
  error_cursor = caller;
  return lastEvaluated;
}

static ZoxVal eval_append_node(BinaryExpr *binop, Environment *env) {
  ZoxVal lhs, rhs;
  if (is_lvalue_expr(binop->left)) {
    /* `xs << v` appends in place to the variable (or element) xs names. */
    rhs = evaluate(&(binop->right->stmt), env);
    ZoxVal *slot = resolve_slot(binop->left, env);
    if (zox_is_list(*slot)) slot_make_unique(slot);
    lhs = *slot;
    retain(lhs);
  } else {
    lhs = evaluate(&(binop->left->stmt), env);
    rhs = evaluate(&(binop->right->stmt), env);
    if (zox_is_list(lhs)) slot_make_unique(&lhs);
  }
  ZoxVal result = eval_binary_expr_evaluated(lhs, rhs, binop->operator);
  release(lhs);
  release(rhs);
  return result;
}

static ZoxVal eval_binary_node(BinaryExpr *binop, Environment *env) {
  if (!strcmp(binop->operator, "<<")) return eval_append_node(binop, env);

  ZoxVal lhs = evaluate(&(binop->left->stmt), env);
  ZoxVal rhs = evaluate(&(binop->right->stmt), env);
  ZoxVal result;
  /* A temporary nobody else holds can absorb the right side instead of copying. */
  if (zox_is_unique_obj(lhs) && zox_type(lhs) == zox_type(rhs) && !strcmp(binop->operator, "+") &&
      (zox_is_list(lhs) || zox_is_dict(lhs))) {
    result = eval_concat_into_owned(lhs, rhs);
  } else {
    result = eval_binary_expr_evaluated(lhs, rhs, binop->operator);
  }
  release(lhs);
  release(rhs);
  return result;
}

static ZoxVal eval_return_node(ReturnStmt *ret, Environment *env) {
  ZoxVal val = ret->value ? evaluate(&(ret->value->stmt), env) : MK_NIL();
  cf_set_return(val);
  return MK_NIL();
}

static ZoxVal eval_result_return_node(ReturnStmt *ret, Environment *env, const char *key) {
  ZoxVal val = ret->value ? evaluate(&(ret->value->stmt), env) : MK_NIL();
  DictVal *res = MK_DICT(1);
  dict_set_val(res, key, val);
  cf_set_return(ZOX_OBJ(res));
  release(val);
  return MK_NIL();
}

static ZoxVal eval_unwrap_node(UnwrapExpr *u, Environment *env) {
  ZoxVal val = evaluate(&(u->expr->stmt), env);
  if (!zox_is_dict(val)) error("Unwrap operator !? expects a result dictionary {ok: v} or {err: v}.");
  DictVal *d = zox_as_dict(val);
  ZoxVal err_val = dict_get_val(d, "err");
  if (!zox_is_empty(err_val)) {
    /* Propagate early return: the value IS the result dict. */
    cf_set_return(val);
    release(err_val);
    return MK_NIL();
  }
  ZoxVal ok_val = dict_get_val(d, "ok");
  if (zox_is_empty(ok_val)) error("Unwrap operator !? expects a result dictionary with 'ok' or 'err' key.");
  release(val); /* dict_get_val already gave us our own reference */
  return ok_val; /* caller takes ownership */
}

ZoxVal evaluate(Stmt *astNode, Environment *env) {
  ZoxVal result = ZOX_EMPTY;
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
    result = MK_BOOL(((BooleanLiteral *)astNode)->value);
    break;
  case NilAst:
    result = MK_NIL();
    break;
  case NumericLiteralAst:
    result = MK_NUMBER(((NumericLiteral *)astNode)->value);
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
    result = MK_NIL();
    break;
  case ContinueAst:
    cf_signal = CF_CONTINUE;
    result = MK_NIL();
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
