#include <stddef.h>

#ifndef AST_H
#define AST_H

struct Expr;
struct Stmt;
struct Program;
struct IfExpr;

typedef enum {
  ProgramAst,         // 0
  BooleanLiteralAst,  // 1
  NilAst,             // 2
  NumericLiteralAst,  // 3
  IdentifierAst,      // 4
  UnaryExprAst,       // 5
  BinaryExprAst,      // 6
  VarDeclarationAst,  // 7
  AssignVarAst,       // 8
  IfAst,              // 9
  WhileAst,           // 10
  ForAst,             // 11
  StringLiteralAst,   // 12
  FuncDefAst,         // 13
  CallExprAst,        // 14
  ListLiteralAst,     // 15
  DictLiteralAst,     // 16
  ListIndexAst,       // 17
  DictKeyAst,         // 18
  AssignListVarAst,   // 19
  AssignDictVarAst,   // 20
  /* TableLiteralAst reserved for future reintroduction. */
  ImportAst,          // 22
  AssignListExprAst,  // 26 expr[i] = v
  AssignDictExprAst,  // 27 expr{k} = v
  BreakAst,           // 23
  ContinueAst,        // 24
  ReturnAst,          // 25
  ScopedBlockAst,      // 28
  ReturnSuccessAst,   // 29
  ReturnErrorAst,     // 30
  UnwrapAst,          // 31
  MatchAst,           // 32
  TypeDeclarationAst, // 33
  MemberExprAst,      // 34
  AssignMemberExprAst // 35 obj.field = val
} NodeType;

typedef struct Stmt {
  NodeType kind;
  int line;
  short column;
} Stmt;

typedef struct {
  Stmt base;
  Stmt **body;
  size_t body_count;
  char *source_name; /* owned; function bodies borrow this name */
} Program;

typedef struct {
  Stmt stmt;
} Expr;

typedef struct {
  Expr base;
  const char *operator;
  Expr *expr;
} UnaryExpr;

typedef struct {
  Expr base;
  Expr *left;
  Expr *right;
  const char *operator;
} BinaryExpr;

typedef struct {
  Expr base;
  char *symbol;
} Identifier;

typedef struct {
  Expr base;
  double value;
} NumericLiteral;

typedef struct {
  Expr base;
  char *value;
} StringLiteral;

typedef struct {
  Expr base;
  unsigned int value;
} BooleanLiteral;

typedef struct {
  Expr base;
} NilLiteral;

typedef struct {
  Expr base;
  Expr *value;
  char *varname;
} VarDeclaration;

typedef struct {
  Expr base;
  Expr *value;
  char *varname;
} AssignVar;

typedef struct {
  Expr base;
  Expr *value;
  Expr *index;
  char *varname;
} AssignListVar;

typedef struct {
  Expr base;
  Expr *value;
  Expr *key;
  char *varname;
} AssignDictVar;

typedef struct {
  Expr base;
  Expr *condition;
  Stmt **body;
  size_t body_count;
  Stmt **else_body;
  size_t else_body_count;
  struct IfExpr *else_if;
} IfExpr;

typedef struct {
  Expr base;
  Expr *condition;
  Stmt **body;
  size_t body_count;
} WhileExpr;

typedef struct {
  Expr base;
  Expr *initialization;
  Expr *condition;
  Expr *increment;
  Stmt **body;
  size_t body_count;
} ForExpr;

typedef struct {
  Expr base;
  char *name;
  char **params;
  size_t param_count;
  Stmt **body;
  size_t body_count;
} FuncDef;

typedef struct {
  Expr base;
  Expr *callee;
  Expr **arguments;
  size_t arg_count;
} CallExpr;

typedef struct {
  Expr base;
  Expr **elements;
  size_t element_count;
} ListLiteral;

typedef struct {
  Expr base;
  Expr **keys;
  Expr **values;
  size_t element_count;
} DictLiteral;

typedef struct {
  Expr base;
  Expr *dict;
  Expr *key;
} DictKey;

typedef struct {
  char *name;
  char *alias;
} ImportItem;

typedef struct {
  Stmt base;
  char *module_name;
  ImportItem **imports;
  size_t import_count;
} ImportStmt;

typedef struct { Stmt base; } BreakStmt;
typedef struct { Stmt base; } ContinueStmt;

typedef struct {
  Expr base;
  Expr *value;
} ReturnStmt;

typedef struct {
  Expr base;
  Expr *expr;
} UnwrapExpr;

typedef struct {
  Expr *condition;
  Expr *branch;
} MatchCase;

typedef struct {
  Expr base;
  Expr *target;
  MatchCase **cases;
  size_t case_count;
} MatchExpr;

typedef struct {
  Stmt base;
  char *name;
  char **fields;
  size_t field_count;
} TypeDeclaration;

typedef struct {
  Expr base;
  Expr *object;
  char *member;
} MemberExpr;

typedef struct {
  Expr base;
  Expr *object;
  char *member;
  Expr *value;
} AssignMemberExpr;

typedef struct {
  Expr base;

  Expr *list;
  Expr *index;
  Expr *start;
  Expr *end;
  int is_slice;
} ListIndex;

typedef struct {
  Expr base;
  Expr *target;
  Expr *index;
  Expr *value;
} AssignListExpr;

typedef struct {
  Expr base;
  Expr *target;
  Expr *key;
  Expr *value;
} AssignDictExpr;

typedef struct {
  Expr base;
  Stmt **body;
  size_t body_count;
} ScopedBlockExpr;

Program *create_program(Stmt **body, size_t body_count);
BinaryExpr *create_binary_expr(Expr *left, Expr *right, const char *operator);
UnaryExpr *create_unary_expr(const char *operator, Expr *expr);
Identifier *create_identifier(const char *symbol);
NumericLiteral *create_numeric_literal(double value);
BooleanLiteral *create_boolean_literal(unsigned short int value);
VarDeclaration *create_var_expr(const char *varname, Expr *value);
AssignVar *assign_var_expr(const char *varname, Expr *value);
AssignListVar *assign_list_expr(const char *varname, Expr *index, Expr *value);
AssignDictVar *assign_dict_expr(const char *varname, Expr *key, Expr *value);
NilLiteral *create_nil_literal();
IfExpr *create_if(Expr *condition, Stmt **body, size_t body_count,
                  IfExpr *else_if, Stmt **else_body, size_t else_body_count);
WhileExpr *create_while(Expr *condition, Stmt **body, size_t body_count);
ForExpr *create_for_expr(Expr *initialization, Expr *condition, Expr *increment,
                         Stmt **body, size_t body_count);
StringLiteral *create_string_literal(const char *value);
FuncDef *create_func_def(char *name, char **params, size_t param_count,
                         Stmt **body, size_t body_count);
CallExpr *create_call_expr(Expr *callee, Expr **arguments, size_t arg_count);
ListLiteral *create_list_literal(Expr **elements, size_t element_count);
ListIndex *create_list_index(Expr *list, Expr *start, Expr *end,
                             short int is_slice);
DictLiteral *create_dict_literal(Expr **keys, Expr **values,
                                 size_t element_count);
DictKey *create_dict_key(Expr *dict, Expr *key);
AssignListExpr *assign_list_expr_node(Expr *target, Expr *index, Expr *value);
AssignDictExpr *assign_dict_expr_node(Expr *target, Expr *key, Expr *value);
ScopedBlockExpr *create_scoped_block(Stmt **body, size_t body_count);

BreakStmt *create_break();
ContinueStmt *create_continue();
ReturnStmt *create_return(Expr *value);
ReturnStmt *create_return_success(Expr *value);
ReturnStmt *create_return_error(Expr *value);
UnwrapExpr *create_unwrap_expr(Expr *expr);
MatchExpr  *create_match_expr(Expr *target, MatchCase **cases, size_t case_count);
MatchCase  *create_match_case(Expr *condition, Expr *branch);
TypeDeclaration *create_type_declaration(char *name, char **fields, size_t field_count);
MemberExpr *create_member_expr(Expr *object, char *member);
AssignMemberExpr *create_assign_member_expr(Expr *object, char *member, Expr *value);

void free_expr(Expr *expr);
void free_stmt(Stmt *stmt);
void free_program(Program *program);

#endif  // AST_H

/* ast_serial.c */
#include <stdint.h>
#include <stdio.h>
void     ast_serialize(Program *program, FILE *f, uint64_t source_mtime);
Program *ast_deserialize(FILE *f, uint64_t source_mtime);
