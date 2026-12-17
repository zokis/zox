/* List/dict creation, indexing, slicing, key access. */
#include "eval_internal.h"

void list_append_val(ListVal *list, ZoxVal item) {
  retain(item);
  if (list->size >= list->capacity) {
    list_reserve(list, list->capacity * 2 + 1);
  }
  list->items[list->size++] = item;
}

static char *value_to_string_with_kind(ZoxVal val, ZoxBufKind kind) {
  char *result = NULL;
  switch (zox_type(val)) {
    case NIL_T: result = zox_strdup_buf(kind, "nil"); break;
    case BOOLEAN_T:
      result = zox_strdup_buf(kind, zox_as_bool(val) ? "true" : "false");
      break;
    case NUMBER_T: {
      double n = zox_as_num(val);
      int needed = snprintf(NULL, 0, "%.17g", n);
      if (needed >= 0) {
        result = zox_alloc_buf(kind, (size_t)needed + 1, "value_to_string");
        snprintf(result, (size_t)needed + 1, "%.17g", n);
      }
      break;
    }
    case STRING_T:
      result = zox_strdup_buf(kind, zox_as_string(val)->value);
      break;
    default: break;
  }
  return result;
}

char *dict_key_to_string(ZoxVal val) {
  return value_to_string_with_kind(val, ZOX_BUF_DICT_KEY);
}

const char *dict_key_borrow(ZoxVal val, char **owned_out) {
  if (zox_is_string(val)) {
    *owned_out = NULL;
    return zox_as_string(val)->value;
  }
  *owned_out = dict_key_to_string(val);
  return *owned_out;
}

ZoxVal dict_get_val(DictVal *dict, const char *key) {
  Entry *entry = dict_find_entry(dict, key);
  if (entry == NULL) return ZOX_EMPTY;
  retain(entry->value);
  return entry->value;
}

ZoxVal eval_list_literal(ListLiteral *list_lit, Environment *env) {
  ListVal *list = MK_LIST(list_lit->element_count > 0 ? list_lit->element_count : 1);
  for (size_t i = 0; i < list_lit->element_count; i++) {
    ZoxVal elem = evaluate(&(list_lit->elements[i]->stmt), env);
    list_append_val(list, elem);
    release(elem);
  }
  return ZOX_OBJ(list);
}

void resize_dict(DictVal *dict) {
  dict_reserve(dict, dict->capacity * 2);
}

void dict_set_val(DictVal *dict, const char *key, ZoxVal value) {
  if (dict->size * 4 > dict->capacity * 3) resize_dict(dict);
  size_t mask = dict->capacity - 1;
  size_t index = hash_fnv1a(key) & mask;
  while (dict->entries[index].key != NULL) {
    if (strcmp(dict->entries[index].key, key) == 0) {
      retain(value);
      release(dict->entries[index].value);
      dict->entries[index].value = value;
      return;
    }
    index = (index + 1) & mask;
  }
  dict->entries[index].key = zox_strdup_buf(ZOX_BUF_DICT_KEY, key);
  dict->entries[index].value = value;
  retain(value);
  dict->size++;
}

static char *append_str(char **buf, size_t *len, size_t *cap, const char *s) {
  size_t slen = strlen(s);
  while (*len + slen + 1 > *cap) {
    *cap = (*cap) * 2 + 64;
    *buf = zox_realloc_buf(ZOX_BUF_TEMP, *buf, *cap, "runtime_value_to_string buf");
  }
  memcpy(*buf + *len, s, slen + 1);
  *len += slen;
  return *buf;
}

static char *val_to_repr(ZoxVal val);

static void list_to_repr(ListVal *list, char **buf, size_t *len, size_t *cap) {
  append_str(buf, len, cap, "{");
  for (size_t i = 0; i < list->size; i++) {
    if (i > 0) append_str(buf, len, cap, ", ");
    char *item = val_to_repr(list->items[i]);
    append_str(buf, len, cap, item ? item : "nil");
    zox_free_buf(ZOX_BUF_TEMP, item);
  }
  append_str(buf, len, cap, "}");
}

static void dict_to_repr(DictVal *dict, char **buf, size_t *len, size_t *cap) {
  int first = 1;
  append_str(buf, len, cap, "[");
  for (size_t i = 0; i < dict->capacity; i++) {
    if (!dict->entries[i].key) continue;
    if (!first) append_str(buf, len, cap, "; ");
    first = 0;
    append_str(buf, len, cap, "\"");
    append_str(buf, len, cap, dict->entries[i].key);
    append_str(buf, len, cap, "\" -> ");
    char *v = val_to_repr(dict->entries[i].value);
    append_str(buf, len, cap, v ? v : "nil");
    zox_free_buf(ZOX_BUF_TEMP, v);
  }
  append_str(buf, len, cap, "]");
}

static char *type_to_repr(TypeVal *tv) {
  size_t needed = strlen("type<>") + strlen(tv->name) + 1;
  char *buf = zox_alloc_buf(ZOX_BUF_TEMP, needed, "type repr");
  snprintf(buf, needed, "type<%s>", tv->name);
  return buf;
}

static void struct_to_repr(StructVal *sv, char **buf, size_t *len, size_t *cap) {
  append_str(buf, len, cap, sv->type_def->name);
  append_str(buf, len, cap, "(");
  for (size_t i = 0; i < sv->type_def->field_count; i++) {
    if (i > 0) append_str(buf, len, cap, ", ");
    char *v = val_to_repr(sv->values[i]);
    append_str(buf, len, cap, v ? v : "nil");
    zox_free_buf(ZOX_BUF_TEMP, v);
  }
  append_str(buf, len, cap, ")");
}

static char *val_to_repr(ZoxVal val) {
  char *prim = value_to_string_with_kind(val, ZOX_BUF_TEMP);
  if (prim) return prim;

  char *buf = NULL;
  size_t len = 0, cap = 16;

  switch (zox_type(val)) {
    case PROCESS_T:
      return zox_strdup_buf(ZOX_BUF_TEMP, "<process>");
    case LIST_T:
      buf = zox_alloc_buf(ZOX_BUF_TEMP, cap, "list repr");
      list_to_repr(zox_as_list(val), &buf, &len, &cap);
      break;

    case DICT_T:
      buf = zox_alloc_buf(ZOX_BUF_TEMP, cap, "dict repr");
      dict_to_repr(zox_as_dict(val), &buf, &len, &cap);
      break;

    case TYPE_T:
      return type_to_repr(zox_as_type(val));

    case STRUCT_T:
      buf = zox_alloc_buf(ZOX_BUF_TEMP, cap, "struct repr");
      struct_to_repr(zox_as_struct(val), &buf, &len, &cap);
      break;

    default:
      break;
  }

  return buf;
}

char *runtime_value_to_string(ZoxVal val) {
  return val_to_repr(val);
}

ZoxVal eval_dict_literal(DictLiteral *dict_lit, Environment *env) {
  DictVal *dict = MK_DICT(dict_lit->element_count > 0 ? dict_lit->element_count * 2 : 1);
  for (size_t i = 0; i < dict_lit->element_count; i++) {
    ZoxVal key   = evaluate(&(dict_lit->keys[i]->stmt), env);
    ZoxVal value = evaluate(&(dict_lit->values[i]->stmt), env);
    char *owned_key = NULL;
    const char *key_str = dict_key_borrow(key, &owned_key);
    if (key_str == NULL) error("Dict key must be convertible to a string.\n");
    dict_set_val(dict, key_str, value);
    if (owned_key) zox_free_buf(ZOX_BUF_DICT_KEY, owned_key);
    release(key);
    release(value);
  }
  return ZOX_OBJ(dict);
}

ZoxVal get_list_slice(ListVal *list, int start, int end) {
  if (start < 0) start = list->size + start;
  if (end   < 0) end   = list->size + end;
  start = (start < 0) ? 0 : (start > (int)list->size) ? (int)list->size : start;
  end   = (end   < 0) ? 0 : (end   > (int)list->size) ? (int)list->size : end;
  if (start >= end) return ZOX_OBJ(MK_LIST(0));
  ListVal *slice = MK_LIST(end - start);
  for (int i = start; i < end; i++) list_append_val(slice, list->items[i]);
  return ZOX_OBJ(slice);
}

ZoxVal get_string_slice(StringVal *str, int start, int end) {
  size_t size = strlen(str->value);
  if (start < 0) start = size + start;
  if (start < 0 || start >= (int)size) error("String index out of bounds.\n");
  if (end   < 0) end   = size + end;
  if (end   < 0 || end > (int)size)   error("String index out of bounds.\n");
  if (start >= end) return ZOX_OBJ(MK_STRING(""));
  char *slice = zox_alloc_buf(ZOX_BUF_TEMP, (size_t)(end - start + 1), "get_string_slice");
  strncpy(slice, str->value + start, end - start);
  slice[end - start] = '\0';
  ZoxVal result = ZOX_OBJ(MK_STRING(slice));
  zox_free_buf(ZOX_BUF_TEMP, slice);
  return result;
}

static ZoxVal eval_string_index(StringVal *str, int start, ListIndex *list_index, Environment *env) {
  if (!list_index->is_slice) {
    if (start < 0) start = strlen(str->value) + start;
    if (start < 0 || start >= (int)strlen(str->value)) error("String index out of bounds.\n");
    char single_char[2] = {str->value[start], '\0'};
    return ZOX_OBJ(MK_STRING(single_char));
  } else {
    int end = strlen(str->value);
    if (list_index->end != NULL) {
      ZoxVal end_val = evaluate(&(list_index->end->stmt), env);
      end = (int)zox_as_num(end_val);
      release(end_val);
    }
    return get_string_slice(str, start, end);
  }
}

static ZoxVal eval_struct_index(StructVal *sv, int start, ListIndex *list_index) {
  if (list_index->is_slice) error("Slicing not supported for structs.");
  if (start < 0 || (size_t)start >= sv->type_def->field_count) error("Struct index out of bounds.");
  ZoxVal result = sv->values[start];
  retain(result);
  return result;
}

static ZoxVal eval_list_collection_index(ListVal *list, int start, ListIndex *list_index, Environment *env) {
  if (!list_index->is_slice) {
    if (start < 0) start = list->size + start;
    if (start < 0 || start >= (int)list->size) error("List index out of bounds.\n");
    ZoxVal result = list->items[start];
    if (zox_is_empty(result) || zox_is_nil(result)) {
      fprintf(stderr, "DEBUG: list[%d] is nil (size=%zu, items=%p)\n",
              start, list->size, (void *)list->items);
    }
    retain(result);
    return result;
  } else {
    int end = list->size;
    if (list_index->end != NULL) {
      ZoxVal end_val = evaluate(&(list_index->end->stmt), env);
      end = (int)zox_as_num(end_val);
      release(end_val);
    }
    return get_list_slice(list, start, end);
  }
}

ZoxVal eval_list_index(ListIndex *list_index, Environment *env) {
  ZoxVal list_val  = evaluate(&(list_index->list->stmt), env);
  ZoxVal start_val = evaluate(&(list_index->start->stmt), env);

  ValueType lt = zox_type(list_val);
  if (lt != LIST_T && lt != STRING_T && lt != STRUCT_T) {
    error("Attempted to index a non-collection value.\n");
  }
  if (!zox_is_num(start_val)) error("Start index must be a number.\n");
  int start = (int)zox_as_num(start_val);
  release(start_val);

  ZoxVal result = ZOX_EMPTY;
  switch (lt) {
    case STRING_T: result = eval_string_index(zox_as_string(list_val), start, list_index, env); break;
    case STRUCT_T: result = eval_struct_index(zox_as_struct(list_val), start, list_index); break;
    case LIST_T:   result = eval_list_collection_index(zox_as_list(list_val), start, list_index, env); break;
    default: break;
  }

  release(list_val);
  return result;
}

ZoxVal eval_dict_key(DictKey *dict_key, Environment *env) {
  ZoxVal dict_val = evaluate(&(dict_key->dict->stmt), env);
  if (!zox_is_dict(dict_val)) error("Attempted to key a non-dict value.\n");
  DictVal *dict = zox_as_dict(dict_val);

  ZoxVal key_val = evaluate(&(dict_key->key->stmt), env);
  char *owned_key = NULL;
  const char *key = dict_key_borrow(key_val, &owned_key);
  if (key == NULL) error("Dict key must be convertible to a string.\n");
  ZoxVal result = dict_get_val(dict, key);

  if (owned_key) zox_free_buf(ZOX_BUF_DICT_KEY, owned_key);
  release(key_val);
  release(dict_val);
  if (zox_is_empty(result)) return MK_NIL();
  return result;
}

/* Values are shared between owners until one of them writes. These two are the
   copy-on-write step: one level is copied, children stay shared. */
ZoxVal value_shallow_copy(ZoxVal val) {
  switch (zox_type(val)) {
    case LIST_T: {
      ListVal *old = zox_as_list(val);
      ListVal *copy = MK_LIST(old->size);
      for (size_t i = 0; i < old->size; i++) {
        copy->items[i] = old->items[i];
        retain(copy->items[i]);
      }
      copy->size = old->size;
      return ZOX_OBJ(copy);
    }
    case DICT_T: {
      DictVal *old = zox_as_dict(val);
      DictVal *copy = MK_DICT(old->capacity);
      for (size_t i = 0; i < old->capacity; i++) {
        if (old->entries[i].key) {
          dict_set_val(copy, old->entries[i].key, old->entries[i].value);
        }
      }
      return ZOX_OBJ(copy);
    }
    case STRUCT_T: {
      StructVal *old = zox_as_struct(val);
      size_t count = old->type_def->field_count;
      ZoxVal inline_values[4];
      ZoxVal *values = count <= 4
          ? inline_values
          : zox_alloc_buf(ZOX_BUF_STRUCT_VALUES, sizeof(ZoxVal) * count,
                          "struct copy values");
      for (size_t i = 0; i < count; i++) {
        values[i] = old->values[i];
        retain(values[i]);
      }
      ZoxVal copy = ZOX_OBJ(MK_STRUCT_COPY_VALUES(old->type_def, values));
      if (count > 4) zox_free_buf(ZOX_BUF_STRUCT_VALUES, values);
      return copy;
    }
    default:
      retain(val);
      return val;
  }
}

/* After this the value in *slot has exactly one owner and may be written. */
void slot_make_unique(ZoxVal *slot) {
  ZoxVal val = *slot;
  if (!zox_is_obj(val)) return;
  ZoxObj *obj = zox_as_obj(val);
  if (obj->ref_count <= 1) return; /* unique, or static singleton */
  if (obj->type != LIST_T && obj->type != DICT_T && obj->type != STRUCT_T) return;
  *slot = value_shallow_copy(val);
  release(val);
}
