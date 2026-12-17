#ifndef NM_INTERNAL_H
#define NM_INTERNAL_H

/* Internal native_modules header. */

#include <ctype.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../env.h"
#include "../eval.h"
#include "../global.h"
#include "../native_modules.h"
#include "../values.h"
#include "../zox_alloc.h"

typedef struct {
  ZoxObj base;
  FILE *fp;
  char *mode;
} FileHandle;

/* Natives receive raw ZoxVal slots: checking the type before zox_as_* is
   mandatory, since NaN-boxed numbers and nil would be read as pointers. */
#define NM_CHECK(cond, msg) \
  do { if (!(cond)) { error(msg); return MK_NIL(); } } while (0)
#define NM_IS_FILE(v) zox_is_obj_type((v), FILE_T)

#endif /* NM_INTERNAL_H */
