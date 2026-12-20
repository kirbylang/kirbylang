#include "type_info.h"

#include <stdlib.h>

void typeInfoInit(TypeInfo *info) { *info = (TypeInfo){0}; }

void typeInfoFree(TypeInfo *info) {
  free(info->exprs);
  free(info->pats);
  free(info->defs);
  free(info->uses);
  *info = (TypeInfo){0};
}
