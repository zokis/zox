/* Binary/unary operations: number, string, list, dict. */
#include "eval_internal.h"

typedef enum {
  OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_POW,
  OP_GT, OP_GTE, OP_LT, OP_LTE, OP_EQ, OP_NEQ,
  OP_AND, OP_OR,
  OP_BIT_AND, OP_BIT_OR, OP_BIT_XOR, OP_SHL, OP_SHR,
  OP_UNKNOWN
} OpKind;

static OpKind get_op_kind(const char *operator) {
  OpKind kind = OP_UNKNOWN;
  if (operator == NULL || operator[0] == '\0') return OP_UNKNOWN;

  switch (operator[0]) {
    case '+': kind = (operator[1] == '\0') ? OP_ADD : OP_UNKNOWN; break;
    case '-': kind = (operator[1] == '\0') ? OP_SUB : OP_UNKNOWN; break;
    case '*':
      if (operator[1] == '\0') kind = OP_MUL;
      else if (operator[1] == '*' && operator[2] == '\0') kind = OP_POW;
      break;
    case '/': kind = (operator[1] == '\0') ? OP_DIV : OP_UNKNOWN; break;
    case '%': kind = (operator[1] == '\0') ? OP_MOD : OP_UNKNOWN; break;
    case '>':
      if (operator[1] == '\0') kind = OP_GT;
      else if (operator[1] == '=' && operator[2] == '\0') kind = OP_GTE;
      else if (operator[1] == '>' && operator[2] == '\0') kind = OP_SHR;
      break;
    case '<':
      if (operator[1] == '\0') kind = OP_LT;
      else if (operator[1] == '=' && operator[2] == '\0') kind = OP_LTE;
      else if (operator[1] == '<' && operator[2] == '\0') kind = OP_SHL;
      break;
    case '=': kind = (operator[1] == '=' && operator[2] == '\0') ? OP_EQ : OP_UNKNOWN; break;
    case '!': kind = (operator[1] == '=' && operator[2] == '\0') ? OP_NEQ : OP_UNKNOWN; break;
    case '&':
      if (operator[1] == '\0') kind = OP_BIT_AND;
      else if (operator[1] == '&' && operator[2] == '\0') kind = OP_AND;
      break;
    case '|':
      if (operator[1] == '\0') kind = OP_BIT_OR;
      else if (operator[1] == '|' && operator[2] == '\0') kind = OP_OR;
      break;
    case '^': kind = (operator[1] == '\0') ? OP_BIT_XOR : OP_UNKNOWN; break;
    default: break;
  }
  return kind;
}

ZoxVal eval_numeric_binary_expr(double lhs, double rhs, const char *operator) {
  double result = 0;
  unsigned short int isComparison = 0;
  OpKind kind = get_op_kind(operator);

  switch (kind) {
    case OP_ADD: result = lhs + rhs; break;
    case OP_SUB: result = lhs - rhs; break;
    case OP_MUL: result = lhs * rhs; break;
    case OP_DIV:
      if (rhs == 0) error("Error: Division by zero\n");
      result = lhs / rhs;
      break;
    case OP_MOD: {
      int divisor = (int)rhs;
      if (divisor == 0) error("Error: Modulo by zero\n");
      /* INT_MIN % -1 traps on x86; the mathematical result is 0. */
      result = divisor == -1 ? 0 : (int)lhs % divisor;
      break;
    }
    case OP_POW: result = pow(lhs, rhs); break;
    case OP_GT:  result = lhs > rhs;  isComparison = 1; break;
    case OP_GTE: result = lhs >= rhs; isComparison = 1; break;
    case OP_LT:  result = lhs < rhs;  isComparison = 1; break;
    case OP_LTE: result = lhs <= rhs; isComparison = 1; break;
    case OP_EQ:  result = lhs == rhs; isComparison = 1; break;
    case OP_NEQ: result = lhs != rhs; isComparison = 1; break;
    case OP_AND: result = lhs && rhs; isComparison = 1; break;
    case OP_OR:  result = lhs || rhs; isComparison = 1; break;
    case OP_BIT_AND: result = (int)lhs & (int)rhs; break;
    case OP_BIT_OR:  result = (int)lhs | (int)rhs; break;
    case OP_BIT_XOR: result = (int)lhs ^ (int)rhs; break;
    case OP_SHL: result = (int)lhs << (int)rhs; break;
    case OP_SHR: result = (int)lhs >> (int)rhs; break;
    default: {
      char error_message[100];
      snprintf(error_message, sizeof(error_message), "Error: Unknown operator '%s'\n", operator);
      error(error_message);
    }
  }

  if (isComparison) return MK_BOOL(result != 0);
  return MK_NUMBER(result);
}

static ListVal *eval_list_cross_product(ListVal *lhs, ListVal *rhs) {
  size_t result_size = lhs->size * rhs->size;
  ListVal *new_list = MK_LIST(result_size);
  size_t index = 0;
  for (size_t i = 0; i < lhs->size; i++) {
    for (size_t j = 0; j < rhs->size; j++) {
      ListVal *pair = MK_LIST(2);
      pair->items[0] = lhs->items[i]; retain(pair->items[0]);
      pair->items[1] = rhs->items[j]; retain(pair->items[1]);
      pair->size = 2;
      new_list->items[index] = ZOX_OBJ(pair);
      index++;
    }
  }
  new_list->size = result_size;
  return new_list;
}

static ListVal *eval_list_concat(ListVal *lhs, ListVal *rhs) {
  ListVal *new_list = MK_LIST(lhs->size + rhs->size);
  new_list->size = lhs->size + rhs->size;
  for (size_t i = 0; i < lhs->size; i++) {
    new_list->items[i] = lhs->items[i]; retain(new_list->items[i]);
  }
  for (size_t i = 0; i < rhs->size; i++) {
    new_list->items[lhs->size + i] = rhs->items[i]; retain(new_list->items[lhs->size + i]);
  }
  return new_list;
}

static ListVal *eval_list_set_op(ListVal *lhs, ListVal *rhs, const char *operator) {
  ListVal *new_list = MK_LIST(lhs->capacity + rhs->capacity);
  new_list->size = 0;
  if (!strcmp(operator, "-") || !strcmp(operator, "^")) {
    for (size_t i = 0; i < lhs->size; i++) {
      if (!contains(ZOX_OBJ(rhs), lhs->items[i]) &&
          !contains(ZOX_OBJ(new_list), lhs->items[i])) {
        new_list->items[new_list->size++] = lhs->items[i]; retain(new_list->items[new_list->size - 1]);
      }
    }
    if (!strcmp(operator, "^")) {
      for (size_t i = 0; i < rhs->size; i++) {
        if (!contains(ZOX_OBJ(lhs), rhs->items[i]) &&
            !contains(ZOX_OBJ(new_list), rhs->items[i])) {
          new_list->items[new_list->size++] = rhs->items[i]; retain(new_list->items[new_list->size - 1]);
        }
      }
    }
  } else if (!strcmp(operator, "|")) {
    for (size_t i = 0; i < lhs->size; i++) {
      if (!contains(ZOX_OBJ(new_list), lhs->items[i])) {
        new_list->items[new_list->size++] = lhs->items[i]; retain(new_list->items[new_list->size - 1]);
      }
    }
    for (size_t i = 0; i < rhs->size; i++) {
      if (!contains(ZOX_OBJ(new_list), rhs->items[i])) {
        new_list->items[new_list->size++] = rhs->items[i]; retain(new_list->items[new_list->size - 1]);
      }
    }
  } else if (!strcmp(operator, "&")) {
    for (size_t i = 0; i < lhs->size; i++) {
      if (contains(ZOX_OBJ(rhs), lhs->items[i]) &&
          !contains(ZOX_OBJ(new_list), lhs->items[i])) {
        new_list->items[new_list->size++] = lhs->items[i]; retain(new_list->items[new_list->size - 1]);
      }
    }
  }
  return new_list;
}

ListVal *eval_list_binary_expr(ListVal *lhs, ListVal *rhs, const char *operator) {
  if (!strcmp(operator, "*")) return eval_list_cross_product(lhs, rhs);
  if (!strcmp(operator, "+")) return eval_list_concat(lhs, rhs);
  if (!strcmp(operator, "-") || !strcmp(operator, "^") ||
      !strcmp(operator, "|") || !strcmp(operator, "&")) {
    return eval_list_set_op(lhs, rhs, operator);
  }
  return NULL;
}

static const char *remove_prefix(const char *operator) {
  return (operator[0] == '&') ? operator + 1 : operator;
}

static int is_mapped_op(const char *operator) {
  if (operator[0] != '&') return 0;
  char op = operator[1];
  return (op == '+' || op == '*' || op == '/' || op == '-' || op == '%');
}

ZoxVal eval_list_any_binary_expr(const char *operator, ListVal *lhs, ZoxVal rhs) {
  if (!strcmp(operator, "<<")) {
    if (lhs->size >= lhs->capacity) {
      list_reserve(lhs, lhs->capacity * 2 + 1);
    }
    retain(rhs);
    lhs->items[lhs->size++] = rhs;
    ZoxVal lv = ZOX_OBJ(lhs);
    retain(lv);
    return lv;
  } else if (!strcmp(operator, "*") && zox_is_num(rhs)) {
    size_t repeat = (size_t)zox_as_num(rhs);
    ListVal *new_list = MK_LIST(lhs->size * repeat);
    for (size_t i = 0; i < lhs->size * repeat; i++) {
      new_list->items[i] = lhs->items[i % lhs->size]; retain(new_list->items[i]);
    }
    new_list->size = lhs->size * repeat;
    return ZOX_OBJ(new_list);
  } else if (is_mapped_op(operator)) {
    const char *op = remove_prefix(operator);
    ListVal *new_list = MK_LIST(lhs->capacity);
    for (size_t i = 0; i < lhs->size; i++) {
      new_list->items[new_list->size++] = eval_binary_expr_evaluated(lhs->items[i], rhs, op);
    }
    return ZOX_OBJ(new_list);
  }
  return ZOX_EMPTY;
}

static void dict_merge_entries(DictVal *dest, DictVal *src) {
  for (size_t i = 0; i < src->capacity; i++) {
    if (src->entries[i].key != NULL) {
      dict_set_val(dest, src->entries[i].key, src->entries[i].value);
    }
  }
}

DictVal *eval_dict_binary_expr(DictVal *lhs, DictVal *rhs, const char *operator) {
  if (strcmp(operator, "+") != 0) return NULL;

  DictVal *new_dict = MK_DICT(lhs->size + rhs->size);
  dict_merge_entries(new_dict, lhs);
  dict_merge_entries(new_dict, rhs);
  return new_dict;
}

/* `lhs + rhs` where the caller is the only owner of lhs (list or dict, same
   type as rhs): lhs absorbs rhs. Returns lhs with ref +1. */
ZoxVal eval_concat_into_owned(ZoxVal lhs, ZoxVal rhs) {
  if (zox_is_list(lhs)) {
    ListVal *l = zox_as_list(lhs);
    ListVal *r = zox_as_list(rhs);
    size_t count = r->size; /* fixed first: rhs may be lhs's own element */
    size_t needed = l->size + count;
    if (needed > l->capacity) {
      list_reserve(l, needed > l->capacity * 2 ? needed : l->capacity * 2);
    }
    for (size_t i = 0; i < count; i++) {
      l->items[l->size + i] = r->items[i];
      retain(l->items[l->size + i]);
    }
    l->size = needed;
  } else {
    dict_merge_entries(zox_as_dict(lhs), zox_as_dict(rhs));
  }
  retain(lhs);
  return lhs;
}

static ZoxVal eval_string_binary_expr(StringVal *lhs, StringVal *rhs,
                                      const char *operator) {
  if (!strcmp(operator, "+")) {
    size_t new_size = strlen(lhs->value) + strlen(rhs->value);
    char *new_value = zox_alloc_buf(ZOX_BUF_TEMP, new_size + 1, "eval_string_binary_expr");
    strcpy(new_value, lhs->value);
    strcat(new_value, rhs->value);
    ZoxVal result = ZOX_OBJ(MK_STRING(new_value));
    zox_free_buf(ZOX_BUF_TEMP, new_value);
    return result;
  } else if (!strcmp(operator, "-")) {
    int len_a = strlen(lhs->value);
    int len_b = strlen(rhs->value);
    char *result = zox_alloc_buf(ZOX_BUF_TEMP, len_a + 1, "eval_string_binary_expr result");
    int result_index = 0;
    for (int i = 0; i < len_a;) {
      int j;
      for (j = 0; j < len_b && lhs->value[i + j] == rhs->value[j]; j++);
      if (j == len_b) i += len_b;
      else result[result_index++] = lhs->value[i++];
    }
    result[result_index] = '\0';
    ZoxVal r = ZOX_OBJ(MK_STRING(result));
    zox_free_buf(ZOX_BUF_TEMP, result);
    return r;
  }
  if (!strcmp(operator, "==")) return MK_BOOL(!strcmp(lhs->value, rhs->value));
  if (!strcmp(operator, "!=")) return MK_BOOL(strcmp(lhs->value, rhs->value) != 0);
  error("Unsupported operator for string binary expression");
  return ZOX_EMPTY;
}

ZoxVal eval_string_repeat(StringVal *str, double num) {
  int repeat_count = (int)num;
  if (repeat_count < 0) error("Cannot repeat string a negative number of times");
  char *new_value = zox_alloc_buf(
      ZOX_BUF_TEMP, strlen(str->value) * repeat_count + 1, "eval_string_repeat");
  new_value[0] = '\0';
  for (int i = 0; i < repeat_count; i++) strcat(new_value, str->value);
  ZoxVal result = ZOX_OBJ(MK_STRING(new_value));
  zox_free_buf(ZOX_BUF_TEMP, new_value);
  return result;
}

Expr *runtime_value_to_expr(ZoxVal val) {
  if (zox_is_num(val))    return (Expr *)create_numeric_literal(zox_as_num(val));
  if (zox_is_bool(val))   return (Expr *)create_boolean_literal(zox_as_bool(val));
  if (zox_is_string(val)) return (Expr *)create_string_literal(zox_as_string(val)->value);
  if (zox_is_nil(val))    return (Expr *)create_nil_literal();
  return NULL;
}

static ZoxVal eval_list_equality(ListVal *lhs, ListVal *rhs, const char *operator) {
  int eq = (lhs->size == rhs->size);
  for (size_t i = 0; i < lhs->size && eq; i++) {
    ZoxVal res = eval_binary_expr_evaluated(lhs->items[i], rhs->items[i], "==");
    eq = (zox_is_bool(res) && zox_as_bool(res));
    release(res);
  }
  return MK_BOOL(!strcmp(operator, "==") ? eq : !eq);
}

static ZoxVal eval_dict_equality(DictVal *lhs, DictVal *rhs, const char *operator) {
  if (lhs->size != rhs->size) return MK_BOOL(!strcmp(operator, "!="));
  int eq = 1;
  for (size_t i = 0; i < lhs->capacity && eq; i++) {
    if (lhs->entries[i].key != NULL) {
      Entry *found = dict_find_entry(rhs, lhs->entries[i].key);
      if (!found) { eq = 0; break; }
      ZoxVal cmp = eval_binary_expr_evaluated(lhs->entries[i].value, found->value, "==");
      eq = (zox_is_bool(cmp) && zox_as_bool(cmp));
      release(cmp);
    }
  }
  return MK_BOOL(!strcmp(operator, "==") ? eq : !eq);
}

static ZoxVal eval_struct_equality(StructVal *lhs, StructVal *rhs, const char *operator) {
  if (lhs->type_def != rhs->type_def)
    return MK_BOOL(!strcmp(operator, "!="));
  int eq = 1;
  for (size_t i = 0; i < lhs->type_def->field_count && eq; i++) {
    ZoxVal cmp = eval_binary_expr_evaluated(lhs->values[i], rhs->values[i], "==");
    eq = (zox_is_bool(cmp) && zox_as_bool(cmp));
    release(cmp);
  }
  return MK_BOOL(!strcmp(operator, "==") ? eq : !eq);
}

static ZoxVal eval_number_boolean_binary(ZoxVal lhs, ZoxVal rhs, const char *operator) {
  if (zox_is_num(rhs) || zox_is_bool(rhs)) {
    double lhs_num = zox_is_num(lhs) ? zox_as_num(lhs) : (zox_as_bool(lhs) ? 1.0 : 0.0);
    double rhs_num = zox_is_num(rhs) ? zox_as_num(rhs) : (zox_as_bool(rhs) ? 1.0 : 0.0);
    return eval_numeric_binary_expr(lhs_num, rhs_num, operator);
  }
  return ZOX_EMPTY;
}

static ZoxVal eval_string_binary(ZoxVal lhs, ZoxVal rhs, const char *operator) {
  if (zox_is_string(rhs))
    return eval_string_binary_expr(zox_as_string(lhs), zox_as_string(rhs), operator);
  if (zox_is_num(rhs) && !strcmp(operator, "*"))
    return eval_string_repeat(zox_as_string(lhs), zox_as_num(rhs));
  return ZOX_EMPTY;
}

static ZoxVal eval_list_any_binary(ZoxVal lhs, ZoxVal rhs, const char *operator) {
  if (!strcmp(operator, "<<"))
    return eval_list_any_binary_expr(operator, zox_as_list(lhs), rhs);
  if (zox_is_list(rhs)) {
    if (!strcmp(operator, "==") || !strcmp(operator, "!="))
      return eval_list_equality(zox_as_list(lhs), zox_as_list(rhs), operator);
    return ZOX_OBJ(eval_list_binary_expr(zox_as_list(lhs), zox_as_list(rhs), operator));
  }
  return eval_list_any_binary_expr(operator, zox_as_list(lhs), rhs);
}

static ZoxVal eval_dict_any_binary(ZoxVal lhs, ZoxVal rhs, const char *operator) {
  if (zox_is_dict(rhs)) {
    if (!strcmp(operator, "==") || !strcmp(operator, "!="))
      return eval_dict_equality(zox_as_dict(lhs), zox_as_dict(rhs), operator);
    return ZOX_OBJ(eval_dict_binary_expr(zox_as_dict(lhs), zox_as_dict(rhs), operator));
  }
  return ZOX_EMPTY;
}

static ZoxVal eval_struct_any_binary(ZoxVal lhs, ZoxVal rhs, const char *operator) {
  if (zox_is_struct(rhs)) {
    if (!strcmp(operator, "==") || !strcmp(operator, "!="))
      return eval_struct_equality(zox_as_struct(lhs), zox_as_struct(rhs), operator);
  }
  return ZOX_EMPTY;
}

/* lhs/rhs arrive ref+1; caller releases them. */
ZoxVal eval_binary_expr_evaluated(ZoxVal lhs, ZoxVal rhs, const char *operator) {
  ZoxVal res = ZOX_EMPTY;
  ValueType lt = zox_type(lhs);
  ValueType rt = zox_type(rhs);

  switch (lt) {
    case NUMBER_T:
    case BOOLEAN_T: res = eval_number_boolean_binary(lhs, rhs, operator); break;
    case STRING_T:  res = eval_string_binary(lhs, rhs, operator); break;
    case LIST_T:    res = eval_list_any_binary(lhs, rhs, operator); break;
    case DICT_T:    res = eval_dict_any_binary(lhs, rhs, operator); break;
    case STRUCT_T:  res = eval_struct_any_binary(lhs, rhs, operator); break;
    default: break;
  }
  if (!zox_is_empty(res)) return res;

  if (rt == LIST_T && lt != LIST_T && !strcmp(operator, "*"))
    return eval_list_any_binary_expr(operator, zox_as_list(rhs), lhs);

  if (lt != rt) {
    if (!strcmp(operator, "==")) return MK_BOOL(0);
    if (!strcmp(operator, "!=")) return MK_BOOL(1);
    return MK_BOOL(0);
  }

  if (!strcmp(operator, "==")) return MK_BOOL(zox_same(lhs, rhs));
  if (!strcmp(operator, "!=")) return MK_BOOL(!zox_same(lhs, rhs));

  char error_message[100];
  snprintf(error_message, sizeof(error_message),
           "Unsupported types (%s, %s) for operator %s\n",
           type_to_string(lt), type_to_string(rt), operator);
  error(error_message);
  return ZOX_EMPTY;
}

ZoxVal eval_unary_expr(UnaryExpr *unary_expr, Environment *env) {
  ZoxVal value = evaluate(&(unary_expr->expr->stmt), env);
  if (!zox_is_num(value)) error("Unary operator not applicable to non-number type");
  double result = zox_as_num(value);
  if (strcmp(unary_expr->operator, "-") == 0) result = -result;
  release(value);
  return MK_NUMBER(result);
}
