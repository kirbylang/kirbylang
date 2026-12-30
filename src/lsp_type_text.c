#include <string.h>

#include "lsp_type_text.h"
#include "types.h"

// The declaration's name. It is read from the declaration, not from the open
// file, because the declaration can be in another file.
static void appendName(StrBuf *out, const InfoDef *def) {
  sb_appendf(out, "%.*s", def->name.length, internedNameChars(def->name));
}

// `Owner::` when the declaration is inside a struct, an enum or a built-in
// type, or the type a list, array or tuple impl is written for
static void appendOwnerPath(StrBuf *out, const TypeInfo *info,
                            const InfoDef *def) {
  if (def->owner != NULL) {
    sb_appendf(out, "%s::", def->owner);
    return;
  }

  if (def->parent.table != INFO_DEF || def->parent.index < 0)
    return;

  appendName(out, &info->defs[def->parent.index]);
  sb_append(out, "::");
}

// `type parameter T: Display + Source[U]`. A parameter that is a length reads
// `const parameter N`.
static void appendGenericParam(StrBuf *out, const InfoDef *def) {
  const Type *param = def->type;

  sb_append(out, param != NULL && param->as.genericParam.isLength
                     ? "const parameter "
                     : "type parameter ");
  appendName(out, def);

  for (int i = 0; param != NULL && i < param->as.genericParam.boundCount; i++) {
    InternedName trait = param->as.genericParam.boundTraits[i];

    sb_append(out, i == 0 ? ": " : " + ");
    sb_appendf(out, "%.*s", trait.length, internedNameChars(trait));

    int argCount = param->as.genericParam.boundArgCounts == NULL
                       ? 0
                       : param->as.genericParam.boundArgCounts[i];

    for (int j = 0; j < argCount; j++)
      sb_appendf(out, "%s%s%s", j == 0 ? "[" : ", ",
                 typeToString(param->as.genericParam.boundArgs[i][j]),
                 j == argCount - 1 ? "]" : "");
  }
}

void lspAppendDeclaration(StrBuf *out, const TypeInfo *info,
                          const InfoDef *def) {
  switch (def->kind) {
  case DEF_STRUCT:
    sb_append(out, "struct ");
    appendName(out, def);
    return;
  case DEF_ENUM:
    sb_append(out, "enum ");
    appendName(out, def);
    return;
  case DEF_TRAIT:
    sb_append(out, "trait ");
    appendName(out, def);
    return;
  case DEF_TYPE_ALIAS:
    sb_append(out, "type alias ");
    appendName(out, def);
    sb_appendf(out, " = %s", typeToString(def->type));
    return;
  case DEF_GENERIC_PARAM:
    appendGenericParam(out, def);
    return;
  case DEF_BUILTIN:
    sb_appendf(out, "builtin type %.*s", def->name.length,
               internedNameChars(def->name));
    return;
  case DEF_VARIANT:
    sb_append(out, "variant ");
    appendOwnerPath(out, info, def);
    appendName(out, def);
    return;
  case DEF_FIELD:
    sb_append(out, "field ");
    break;
  case DEF_FUNCTION:
    sb_append(out, "fun ");
    break;
  case DEF_METHOD:
    sb_append(out, "method ");
    appendOwnerPath(out, info, def);
    break;
  default:
    break;
  }

  appendName(out, def);
  sb_appendf(out, ": %s", typeToString(def->type));
}

void lspHideUnknownTypes(StrBuf *text) {
  size_t length = strlen(UNKNOWN_TYPE_NAME);
  char *found;

  while ((found = strstr(text->data, UNKNOWN_TYPE_NAME)) != NULL) {
    *found = '_';
    memmove(found + 1, found + length, strlen(found + length) + 1);
    text->len -= length - 1;
  }
}
