#ifndef ZOX_CODEGEN_H
#define ZOX_CODEGEN_H

#include "ast.h"
#include <stdio.h>

/* Translates a parsed program into one C translation unit that includes
   zox_rt.h and defines zox_main(). Returns 0 on failure. */
int codegen_program(Program *program, const char *source_name, FILE *output);

#endif
