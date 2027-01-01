#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "common.h"
#include "strbuf.h"

#define SLAB_SIZE 8192
#define SLAB_AND_MIN_SIZE 8
#define SLAB_AND_GROW_SIZE 2

static void printNode(StrBuf *sb, AstNode *node);

typedef struct Slab {
  struct Slab *next;
  size_t capacity;
  uint8_t data[];
} Slab;

static Slab *arenaHead = NULL;
static size_t arenaOffset = 0;

static Slab *allocSlab(size_t capacity) {
  Slab *slab = (Slab *)malloc(sizeof(Slab) + capacity);
  if (slab == NULL) {
    fprintf(stderr, "Out of memory allocating AST arena slab.\n");
    exit(EXIT_CODE_OS_ERR);
  }
  slab->next = arenaHead;
  slab->capacity = capacity;
  arenaHead = slab;
  arenaOffset = 0;

  return slab;
}

void *astAllocRaw(size_t size) {
  // Align to 8 bytes.
  size = (size + 7) & ~(size_t)7;

  if (arenaHead == NULL || arenaOffset + size > arenaHead->capacity) {
    size_t capacity = size > SLAB_SIZE ? size : SLAB_SIZE;
    allocSlab(capacity);
  }

  void *ptr = &arenaHead->data[arenaOffset];
  arenaOffset += size;

  return ptr;
}

void arrayNodeDataInit(ArrayNodeData *and) {
  and->count = 0;
  and->capacity = 0;
  and->data = 0;
}

void arrayNodeDataWrite(ArrayNodeData *and, AstNode *item) {
  if (and->capacity < and->count + 1) {
    and->capacity = and->capacity < SLAB_AND_MIN_SIZE
                        ? SLAB_AND_MIN_SIZE
                        : and->capacity * SLAB_AND_GROW_SIZE;
    and->data = realloc(and->data, sizeof(AstNode *) * and->capacity);

    if (and->data == NULL) {
      fprintf(stderr, "realloc failed in arrayNodeDataWrite");
      exit(EXIT_CODE_OS_ERR);
    }
  }

  and->data[and->count] = item;
  and->count++;
}

void arrayNodeDataFree(ArrayNodeData *and) {
  free(and->data);
  arrayNodeDataInit(and);
}

Span astFunctionSpan(const FunctionNode *function) {
  const char *start = (const char *)function - offsetof(AstNode, as);
  return ((const AstNode *)start)->span;
}

AstNode *astAlloc(NodeKind kind, Span span) {
  AstNode *node = (AstNode *)astAllocRaw(sizeof(AstNode));
  memset(node, 0, sizeof(AstNode));
  node->kind = kind;
  node->span = span;

  return node;
}

void astFreeAll(void) {
  Slab *s = arenaHead;
  while (s != NULL) {
    Slab *next = s->next;
    free(s);
    s = next;
  }
  arenaHead = NULL;
  arenaOffset = 0;
}

static void printAstLiteral(StrBuf *sb, LiteralNode *lit) {
  switch (lit->kind) {
  case LITERAL_UNIT:
    sb_append(sb, "()");
    break;
  case LITERAL_BOOL:
    sb_append(sb, lit->as.boolean ? "true" : "false");
    break;
  case LITERAL_NUMBER: {
    const NumberKindInfo *info = numberKindInfo(lit->as.number.kind);

    if (info->isFloat)
      sb_appendf(sb, "%g", lit->as.number.as.f64);
    else if (info->isSigned)
      sb_appendf(sb, "%lld", (long long)lit->as.number.as.i64);
    else
      sb_appendf(sb, "%llu", (unsigned long long)lit->as.number.as.u64);

    break;
  }
  case LITERAL_STRING:
    sb_appendf(sb, "\"%s\"", lit->as.string.chars);
    break;
  }
}

static void printBlock(StrBuf *sb, BlockNode *block) {
  sb_append(sb, "(block");

  for (int i = 0; i < block->count; i++) {
    sb_append(sb, " ");
    printNode(sb, block->stmts[i]);
  }

  if (block->value != NULL) {
    sb_append(sb, " (value ");
    printNode(sb, block->value);
    sb_append(sb, ")");
  }

  sb_append(sb, ")");
}

static void sb_append_token(StrBuf *sb, Token t) {
  // An empty token is a missing name
  if (t.length == 0 && t.start != NULL) {
    sb_append(sb, "<missing>");
    return;
  }

  sb_ensure(sb, (size_t)t.length);
  memcpy(sb->data + sb->len, t.start, (size_t)t.length);
  sb->len += (size_t)t.length;
  sb->data[sb->len] = '\0';
}

// Writes `:Display+Eq` or `:Source[T]`, or nothing for a parameter without
// bounds.
static void appendGenericBounds(StrBuf *sb, GenericBounds *bounds) {
  for (int i = 0; i < bounds->count; i++) {
    sb_append(sb, i == 0 ? ":" : "+");
    sb_append_token(sb, bounds->traits[i]);

    int argCount =
        bounds->traitArgCounts == NULL ? 0 : bounds->traitArgCounts[i];

    if (argCount > 0) {
      sb_append(sb, "[");
      for (int j = 0; j < argCount; j++) {
        if (j > 0)
          sb_append(sb, " ");
        printNode(sb, bounds->traitArgs[i][j]);
      }
      sb_append(sb, "]");
    }
  }
}

static void printNode(StrBuf *sb, AstNode *node) {
  if (node == NULL) {
    sb_append(sb, "<null>");
    return;
  }

  if (node->isPublic)
    sb_append(sb, "(pub ");

  switch (node->kind) {
  case NODE_ERROR:
    sb_append(sb, "<missing>");
    break;

  case NODE_LITERAL:
    printAstLiteral(sb, &node->as.literal);
    break;

  case NODE_UNARY:
    sb_append(sb, "(");
    sb_append_token(sb, node->as.unary.op);
    sb_append(sb, " ");
    printNode(sb, node->as.unary.operand);
    sb_append(sb, ")");
    break;

  case NODE_BINARY:
    sb_append(sb, "(");
    sb_append_token(sb, node->as.binary.op);
    sb_append(sb, " ");
    printNode(sb, node->as.binary.left);
    sb_append(sb, " ");
    printNode(sb, node->as.binary.right);
    sb_append(sb, ")");
    break;

  case NODE_GROUPING:
    sb_append(sb, "(group ");
    printNode(sb, node->as.grouping.inner);
    sb_append(sb, ")");
    break;

  case NODE_VARIABLE:
    sb_append_token(sb, node->as.variable.name);

    if (node->as.variable.typeArgCount > 0) {
      sb_append(sb, "::[");
      for (int i = 0; i < node->as.variable.typeArgCount; i++) {
        if (i > 0)
          sb_append(sb, " ");
        printNode(sb, node->as.variable.typeArgs[i]);
      }
      sb_append(sb, "]");
    }
    break;

  case NODE_ASSIGN:
    sb_append(sb, "(assign ");
    sb_append_token(sb, node->as.assign.name);
    sb_append(sb, " ");
    printNode(sb, node->as.assign.value);
    sb_append(sb, ")");
    break;

  case NODE_AND:
    sb_append(sb, "(and ");
    printNode(sb, node->as.logical.left);
    sb_append(sb, " ");
    printNode(sb, node->as.logical.right);
    sb_append(sb, ")");
    break;

  case NODE_OR:
    sb_append(sb, "(or ");
    printNode(sb, node->as.logical.left);
    sb_append(sb, " ");
    printNode(sb, node->as.logical.right);
    sb_append(sb, ")");
    break;

  case NODE_OR_ELSE:
    sb_append(sb, "(?? ");
    printNode(sb, node->as.logical.left);
    sb_append(sb, " ");
    printNode(sb, node->as.logical.right);
    sb_append(sb, ")");
    break;

  case NODE_CALL:
    sb_append(sb, "(call ");
    printNode(sb, node->as.call.callee);

    for (int i = 0; i < node->as.call.argCount; i++) {
      sb_append(sb, " ");
      printNode(sb, node->as.call.args[i]);
    }

    sb_append(sb, ")");
    break;

  case NODE_GET:
    sb_append(sb, "(get ");
    printNode(sb, node->as.get.object);
    sb_append(sb, " ");
    sb_append_token(sb, node->as.get.name);
    sb_append(sb, ")");
    break;

  case NODE_SET:
    sb_append(sb, "(set ");
    printNode(sb, node->as.set.object);
    sb_append(sb, " ");
    sb_append_token(sb, node->as.set.name);
    sb_append(sb, " ");
    printNode(sb, node->as.set.value);
    sb_append(sb, ")");
    break;

  case NODE_INDEX_GET:
    sb_append(sb, "(index-get ");
    printNode(sb, node->as.indexGet.object);
    sb_append(sb, " ");
    printNode(sb, node->as.indexGet.index);
    sb_append(sb, ")");
    break;

  case NODE_INDEX_SET:
    sb_append(sb, "(index-set ");
    printNode(sb, node->as.indexSet.object);
    sb_append(sb, " ");
    printNode(sb, node->as.indexSet.index);
    sb_append(sb, " ");
    printNode(sb, node->as.indexSet.value);
    sb_append(sb, ")");
    break;

  case NODE_SELF:
    sb_append(sb, "self");
    break;

  case NODE_EXPR_STMT:
    printNode(sb, node->as.exprStmt.expr);
    break;

  case NODE_VAR_DECL:
    sb_append(sb, node->as.varDecl.isMutable ? "(var " : "(let ");
    sb_append_token(sb, node->as.varDecl.name);

    if (node->as.varDecl.declaredType != NULL) {
      sb_append(sb, " : ");
      printNode(sb, node->as.varDecl.declaredType);
    }

    if (node->as.varDecl.initializer != NULL) {
      sb_append(sb, " ");
      printNode(sb, node->as.varDecl.initializer);
    }

    sb_append(sb, ")");
    break;

  case NODE_BLOCK:
    printBlock(sb, &node->as.block);
    break;

  case NODE_IF:
    sb_append(sb, "(if ");
    printNode(sb, node->as.if_.condition);
    sb_append(sb, " ");
    printNode(sb, node->as.if_.thenBranch);

    if (node->as.if_.elseBranch != NULL) {
      sb_append(sb, " ");
      printNode(sb, node->as.if_.elseBranch);
    }

    sb_append(sb, ")");
    break;

  case NODE_WHILE:
    sb_append(sb, "(while ");
    printNode(sb, node->as.while_.condition);
    sb_append(sb, " ");
    printNode(sb, node->as.while_.body);
    sb_append(sb, ")");
    break;

  case NODE_FOR:
    sb_append(sb, "(for ");
    printNode(sb, node->as.for_.init);
    sb_append(sb, " ");
    printNode(sb, node->as.for_.condition);
    sb_append(sb, " ");
    printNode(sb, node->as.for_.increment);
    sb_append(sb, " ");
    printNode(sb, node->as.for_.body);
    sb_append(sb, ")");
    break;

  case NODE_RETURN:
    sb_append(sb, "(return");

    if (node->as.return_.value != NULL) {
      sb_append(sb, " ");
      printNode(sb, node->as.return_.value);
    }

    sb_append(sb, ")");
    break;

  case NODE_FUNCTION:
    if (node->as.function.isNative)
      sb_append(sb, "(native-fun ");
    else
      sb_append(sb, node->as.function.isLambda ? "(lambda (" : "(fun ");

    if (!node->as.function.isLambda) {
      sb_append_token(sb, node->as.function.name);

      if (node->as.function.genericParamCount > 0) {
        sb_append(sb, "[");
        for (int i = 0; i < node->as.function.genericParamCount; i++) {
          if (i > 0)
            sb_append(sb, " ");
          if (node->as.function.genericIsConst[i])
            sb_append(sb, "const ");
          sb_append_token(sb, node->as.function.genericParams[i]);

          appendGenericBounds(sb, &node->as.function.genericBounds[i]);
        }
        sb_append(sb, "]");
      }

      sb_append(sb, " (");
    }

    if (node->as.function.hasSelf) {
      sb_append(sb, "self");
      if (node->as.function.arity > 0)
        sb_append(sb, " ");
    }

    for (int i = 0; i < node->as.function.arity; i++) {
      if (i > 0)
        sb_append(sb, " ");
      sb_append_token(sb, node->as.function.params[i]);

      if (node->as.function.paramTypes != NULL &&
          node->as.function.paramTypes[i] != NULL) {
        sb_append(sb, " : ");
        printNode(sb, node->as.function.paramTypes[i]);
      }
    }

    sb_append(sb, ")");

    if (node->as.function.returnType != NULL) {
      sb_append(sb, " : ");
      printNode(sb, node->as.function.returnType);
    }

    if (!node->as.function.isNative) {
      sb_append(sb, " ");

      if (node->as.function.exprBody != NULL) {
        printNode(sb, node->as.function.exprBody);
      } else {
        printBlock(sb, &node->as.function.body);
      }
    }

    sb_append(sb, ")");
    break;

  case NODE_STRUCT:
    sb_append(sb, "(struct ");
    sb_append_token(sb, node->as.struct_.name);

    if (node->as.struct_.genericParamCount > 0) {
      sb_append(sb, "[");
      for (int i = 0; i < node->as.struct_.genericParamCount; i++) {
        if (i > 0)
          sb_append(sb, " ");
        sb_append_token(sb, node->as.struct_.genericParams[i]);
        appendGenericBounds(sb, &node->as.struct_.genericBounds[i]);
      }
      sb_append(sb, "]");
    }

    for (int i = 0; i < node->as.struct_.fieldCount; i++) {
      VarDeclNode *field = &node->as.struct_.fields[i];

      sb_append(sb, field->isPublic ? " (pub-field " : " (field ");
      sb_append_token(sb, field->name);

      if (field->declaredType != NULL) {
        sb_append(sb, " : ");
        printNode(sb, field->declaredType);
      }

      if (field->initializer != NULL) {
        sb_append(sb, " ");
        printNode(sb, field->initializer);
      }

      sb_append(sb, ")");
    }

    sb_append(sb, ")");
    break;

  case NODE_STRUCT_INIT:
    sb_append(sb, "(struct-init ");
    if (node->as.structInit.variant != NULL)
      printNode(sb, node->as.structInit.variant);
    else
      sb_append_token(sb, node->as.structInit.name);

    for (int i = 0; i < node->as.structInit.fieldCount; i++) {
      StructInitFieldNode *field = &node->as.structInit.fields[i];

      sb_append(sb, " (field ");
      sb_append_token(sb, field->name);
      sb_append(sb, " ");
      printNode(sb, field->value);
      sb_append(sb, ")");
    }

    sb_append(sb, ")");
    break;

  case NODE_IMPL:
    sb_append(sb, "(impl");

    // A list or array impl's own parameters, such as `[T const N]`
    if ((node->as.impl.targetKind != IMPL_TARGET_NAME ||
         node->as.impl.hasHeader) &&
        node->as.impl.genericParamCount > 0) {
      sb_append(sb, "[");
      for (int i = 0; i < node->as.impl.genericParamCount; i++) {
        if (i > 0)
          sb_append(sb, " ");
        if (node->as.impl.genericIsConst[i])
          sb_append(sb, "const ");
        sb_append_token(sb, node->as.impl.genericParams[i]);

        if (node->as.impl.genericBounds != NULL)
          appendGenericBounds(sb, &node->as.impl.genericBounds[i]);
      }
      sb_append(sb, "]");
    }

    sb_append(sb, " ");

    if (node->as.impl.hasTraitName) {
      sb_append_token(sb, node->as.impl.traitName);

      if (node->as.impl.traitArgCount > 0) {
        sb_append(sb, "[");
        for (int i = 0; i < node->as.impl.traitArgCount; i++) {
          if (i > 0)
            sb_append(sb, " ");
          printNode(sb, node->as.impl.traitArgs[i]);
        }
        sb_append(sb, "]");
      }

      sb_append(sb, " for ");
    }

    if (node->as.impl.targetKind != IMPL_TARGET_NAME) {
      // A rejected impl has no names to print
      if (node->as.impl.targetKind == IMPL_TARGET_TUPLE &&
          node->as.impl.tupleItemCount > 0) {
        sb_append(sb, "(");
        for (int i = 0; i < node->as.impl.tupleItemCount; i++) {
          if (i > 0)
            sb_append(sb, ", ");
          sb_append_token(sb, node->as.impl.tupleItems[i]);
        }
        sb_append(sb, node->as.impl.tupleItemCount == 1 ? ",)" : ")");
      } else if (node->as.impl.itemName.length == 0) {
        sb_append_token(sb, node->as.impl.targetName);
      } else {
        sb_append(sb, "[");
        sb_append_token(sb, node->as.impl.itemName);
        if (node->as.impl.targetKind == IMPL_TARGET_ARRAY) {
          sb_append(sb, "; ");
          sb_append_token(sb, node->as.impl.lengthName);
        }
        sb_append(sb, "]");
      }
    } else {
      sb_append_token(sb, node->as.impl.targetName);

      if (node->as.impl.genericParamCount > 0) {
        sb_append(sb, "[");
        for (int i = 0; i < node->as.impl.genericParamCount; i++) {
          if (i > 0)
            sb_append(sb, " ");
          sb_append_token(sb, node->as.impl.genericParams[i]);
        }
        sb_append(sb, "]");
      }
    }

    for (int i = 0; i < node->as.impl.methodCount; i++) {
      FunctionNode *method = node->as.impl.methods[i];

      if (method->isPublic) {
        sb_append(sb, method->hasSelf ? " (pub-method " : " (pub-static ");
      } else {
        sb_append(sb, method->hasSelf ? " (method " : " (static ");
      }

      sb_append_token(sb, method->name);
      sb_append(sb, ")");
    }

    sb_append(sb, ")");
    break;

  case NODE_TRAIT:
    sb_append(sb, "(trait ");
    sb_append_token(sb, node->as.trait_.name);

    if (node->as.trait_.genericParamCount > 0) {
      sb_append(sb, "[");
      for (int i = 0; i < node->as.trait_.genericParamCount; i++) {
        if (i > 0)
          sb_append(sb, " ");
        sb_append_token(sb, node->as.trait_.genericParams[i]);
      }
      sb_append(sb, "]");
    }

    if (node->as.trait_.hasSupertrait) {
      sb_append(sb, " : ");
      sb_append_token(sb, node->as.trait_.supertrait);
    }

    for (int i = 0; i < node->as.trait_.methodCount; i++) {
      FunctionNode *method = node->as.trait_.methods[i];

      sb_append(sb, method->hasSelf ? " (method " : " (static-method ");
      sb_append_token(sb, method->name);
      sb_append(sb, " (");

      if (method->hasSelf) {
        sb_append(sb, "self");
        if (method->arity > 0)
          sb_append(sb, " ");
      }

      for (int j = 0; j < method->arity; j++) {
        if (j > 0)
          sb_append(sb, " ");
        sb_append_token(sb, method->params[j]);

        if (method->paramTypes != NULL && method->paramTypes[j] != NULL) {
          sb_append(sb, " : ");
          printNode(sb, method->paramTypes[j]);
        }
      }

      sb_append(sb, ")");

      if (method->returnType != NULL) {
        sb_append(sb, " : ");
        printNode(sb, method->returnType);
      }

      sb_append(sb, ")");
    }

    sb_append(sb, ")");
    break;

  case NODE_ARRAY:
    sb_append(sb, "(array");

    for (int i = 0; i < node->as.array.count; i++) {
      sb_append(sb, " ");
      printNode(sb, node->as.array.items[i]);
    }

    sb_append(sb, ")");
    break;

  case NODE_TUPLE:
    sb_append(sb, "(tuple");

    for (int i = 0; i < node->as.tuple.count; i++) {
      sb_append(sb, " ");
      printNode(sb, node->as.tuple.items[i]);
    }

    sb_append(sb, ")");
    break;

  case NODE_INTERP_STRING:
    sb_append(sb, "(interp");

    for (int i = 0; i < node->as.interpString.count; i++) {
      sb_append(sb, " ");
      printNode(sb, node->as.interpString.parts[i].expr);
    }

    sb_append(sb, ")");
    break;

  case NODE_CAST:
    sb_append(sb, "(cast ");
    printNode(sb, node->as.cast.expr);
    sb_append(sb, " as ");
    printNode(sb, node->as.cast.type);
    sb_append(sb, ")");
    break;

  case NODE_VARIANT:
    sb_append_token(sb, node->as.variant.owner);
    sb_append(sb, "::");
    sb_append_token(sb, node->as.variant.name);
    break;

  case NODE_ENUM:
    sb_append(sb, "(enum ");
    sb_append_token(sb, node->as.enum_.name);

    if (node->as.enum_.genericParamCount > 0) {
      sb_append(sb, "[");
      for (int i = 0; i < node->as.enum_.genericParamCount; i++) {
        if (i > 0)
          sb_append(sb, " ");
        sb_append_token(sb, node->as.enum_.genericParams[i]);
        appendGenericBounds(sb, &node->as.enum_.genericBounds[i]);
      }
      sb_append(sb, "]");
    }

    if (node->as.enum_.numberType != NULL) {
      sb_append(sb, " : ");
      printNode(sb, node->as.enum_.numberType);
    }

    for (int i = 0; i < node->as.enum_.variantCount; i++) {
      EnumVariantNode *variant = &node->as.enum_.variants[i];

      sb_append(sb, " (variant ");
      sb_append_token(sb, variant->name);

      if (variant->value != NULL) {
        sb_append(sb, variant->isNegative ? " = -" : " = ");
        printNode(sb, variant->value);
      }

      if (variant->valueCount > 0) {
        sb_append(sb, variant->isNamed ? " (named" : " (values");

        for (int j = 0; j < variant->valueCount; j++) {
          sb_append(sb, " ");
          if (variant->isNamed) {
            sb_append_token(sb, variant->valueNames[j]);
            sb_append(sb, " ");
          }
          printNode(sb, variant->valueTypes[j]);
        }

        sb_append(sb, ")");
      }

      sb_append(sb, ")");
    }

    sb_append(sb, ")");
    break;

  case NODE_PATTERN_DECL:
    sb_append(sb, node->as.patternDecl.isMutable ? "(var " : "(let ");
    printNode(sb, node->as.patternDecl.pattern);

    if (node->as.patternDecl.initializer != NULL) {
      sb_append(sb, " ");
      printNode(sb, node->as.patternDecl.initializer);
    }

    sb_append(sb, ")");
    break;

  case NODE_PATTERN_NAME:
    sb_append_token(sb, node->as.patternName.name);
    break;

  case NODE_PATTERN_STRUCT:
    sb_append(sb, "(pattern-struct ");
    sb_append_token(sb, node->as.patternStruct.name);

    for (int i = 0; i < node->as.patternStruct.fieldCount; i++) {
      PatternFieldNode *field = &node->as.patternStruct.fields[i];

      sb_append(sb, " (field ");
      sb_append_token(sb, field->name);
      sb_append(sb, " ");
      printNode(sb, field->pattern);
      sb_append(sb, ")");
    }

    sb_append(sb, ")");
    break;

  case NODE_PATTERN_TUPLE:
    sb_append(sb, "(pattern-tuple");

    for (int i = 0; i < node->as.patternTuple.count; i++) {
      sb_append(sb, " ");
      printNode(sb, node->as.patternTuple.items[i]);
    }

    sb_append(sb, ")");
    break;

  case NODE_PATTERN_ARRAY:
    sb_append(sb, "(pattern-array");

    for (int i = 0; i < node->as.patternArray.count; i++) {
      sb_append(sb, " ");
      printNode(sb, node->as.patternArray.items[i]);
    }

    if (node->as.patternArray.hasRest)
      sb_append(sb, " ..");

    sb_append(sb, ")");
    break;

  case NODE_PATTERN_WILDCARD:
    sb_append(sb, "_");
    break;

  case NODE_PATTERN_LITERAL:
    sb_append(sb, "(pattern-literal ");
    printNode(sb, node->as.patternLiteral.value);
    sb_append(sb, ")");
    break;

  case NODE_PATTERN_VARIANT:
    sb_append(sb, "(pattern-variant ");
    printNode(sb, node->as.patternVariant.variant);

    for (int i = 0; i < node->as.patternVariant.itemCount; i++) {
      sb_append(sb, " ");

      if (node->as.patternVariant.isNamed) {
        sb_append(sb, "(value ");
        sb_append_token(sb, node->as.patternVariant.itemNames[i]);
        sb_append(sb, " ");
        printNode(sb, node->as.patternVariant.items[i]);
        sb_append(sb, ")");
      } else {
        printNode(sb, node->as.patternVariant.items[i]);
      }
    }

    sb_append(sb, ")");
    break;

  case NODE_MATCH:
    sb_append(sb, "(match ");
    printNode(sb, node->as.match_.value);

    for (int i = 0; i < node->as.match_.armCount; i++) {
      sb_append(sb, " (arm ");
      printNode(sb, node->as.match_.arms[i].pattern);
      sb_append(sb, " ");
      printNode(sb, node->as.match_.arms[i].body);
      sb_append(sb, ")");
    }

    sb_append(sb, ")");
    break;

  case NODE_COUNT:
    sb_append(sb, "<invalid>");
    break;

  case NODE_BREAK:
    sb_append(sb, "(break)");
    break;

  case NODE_CONTINUE:
    sb_append(sb, "(continue)");
    break;

  case NODE_TYPE:
    sb_append_token(sb, node->as.type_.name);

    if (node->as.type_.genericArgCount > 0) {
      sb_append(sb, "[");
      for (int i = 0; i < node->as.type_.genericArgCount; i++) {
        if (i > 0)
          sb_append(sb, " ");
        printNode(sb, node->as.type_.genericArgs[i]);
      }
      sb_append(sb, "]");
    }
    break;

  case NODE_TYPE_ALIAS:
    sb_append(sb, "(type ");
    sb_append_token(sb, node->as.typeAlias.name);

    if (node->as.typeAlias.genericParamCount > 0) {
      sb_append(sb, "[");
      for (int i = 0; i < node->as.typeAlias.genericParamCount; i++) {
        if (i > 0)
          sb_append(sb, " ");
        sb_append_token(sb, node->as.typeAlias.genericParams[i]);
        appendGenericBounds(sb, &node->as.typeAlias.genericBounds[i]);
      }
      sb_append(sb, "]");
    }

    sb_append(sb, " ");
    printNode(sb, node->as.typeAlias.target);
    sb_append(sb, ")");
    break;

  case NODE_TYPE_FUNCTION:
    sb_append(sb, "(fun (");
    for (int i = 0; i < node->as.typeFunction.paramCount; i++) {
      if (i > 0)
        sb_append(sb, " ");
      printNode(sb, node->as.typeFunction.paramTypes[i]);
    }
    sb_append(sb, ") => ");
    printNode(sb, node->as.typeFunction.returnType);
    sb_append(sb, ")");
    break;

  case NODE_TYPE_TUPLE:
    sb_append(sb, "(type-tuple");

    for (int i = 0; i < node->as.typeTuple.count; i++) {
      sb_append(sb, " ");
      printNode(sb, node->as.typeTuple.itemTypes[i]);
    }

    sb_append(sb, ")");
    break;

  case NODE_TYPE_LIST:
    sb_append(sb, "[");
    printNode(sb, node->as.typeList.elementType);
    sb_append(sb, "]");
    break;

  case NODE_TYPE_ARRAY: {
    sb_append(sb, "[");
    printNode(sb, node->as.typeArray.elementType);
    sb_append(sb, "; ");
    printNode(sb, node->as.typeArray.length);
    sb_append(sb, "]");
    break;
  }

  case NODE_MODULE:
    sb_append(sb, "(module ");
    sb_append_token(sb, node->as.module.name);

    for (int i = 0; i < node->as.module.itemCount; i++) {
      sb_append(sb, " ");
      printNode(sb, node->as.module.items[i]);
    }

    sb_append(sb, ")");
    break;

  case NODE_USE:
    sb_append(sb, "(use");

    if (node->as.use.path.length > 0) {
      sb_append(sb, " ");
      sb_append_token(sb, node->as.use.path);
    }

    for (int i = 0; i < node->as.use.itemCount; i++) {
      const UseItem *item = &node->as.use.items[i];

      sb_append(sb, " (");
      sb_append_token(sb, item->name);

      if (item->alias.start != item->name.start) {
        sb_append(sb, " as ");
        sb_append_token(sb, item->alias);
      }

      sb_append(sb, ")");
    }

    sb_append(sb, ")");
    break;
  }

  if (node->isPublic)
    sb_append(sb, ")");
}

void print_ast(StrBuf *sb, AstNode *ast) { printNode(sb, ast); }

void astPatternForEachName(const AstNode *pattern,
                           void (*visit)(const Token *name, void *context),
                           void *context) {
  switch (pattern->kind) {
  case NODE_PATTERN_NAME:
    visit(&pattern->as.patternName.name, context);
    break;
  case NODE_PATTERN_STRUCT:
    for (int i = 0; i < pattern->as.patternStruct.fieldCount; i++)
      astPatternForEachName(pattern->as.patternStruct.fields[i].pattern, visit,
                            context);
    break;
  case NODE_PATTERN_TUPLE:
    for (int i = 0; i < pattern->as.patternTuple.count; i++)
      astPatternForEachName(pattern->as.patternTuple.items[i], visit, context);
    break;
  case NODE_PATTERN_ARRAY:
    for (int i = 0; i < pattern->as.patternArray.count; i++)
      astPatternForEachName(pattern->as.patternArray.items[i], visit, context);
    break;
  case NODE_PATTERN_VARIANT:
    for (int i = 0; i < pattern->as.patternVariant.itemCount; i++)
      astPatternForEachName(pattern->as.patternVariant.items[i], visit,
                            context);
    break;
  default:
    break;
  }
}

static int countWithBlocks(AstNode **ast, int count) {
  int total = 0;

  for (int i = 0; i < count; i++)
    total += ast[i]->kind == NODE_MODULE
                 ? countWithBlocks(ast[i]->as.module.items,
                                   ast[i]->as.module.itemCount)
                 : 1;

  return total;
}

static int addWithBlocks(AstNode **ast, int count, AstNode **out) {
  int added = 0;

  for (int i = 0; i < count; i++) {
    if (ast[i]->kind == NODE_MODULE)
      added += addWithBlocks(ast[i]->as.module.items,
                             ast[i]->as.module.itemCount, out + added);
    else
      out[added++] = ast[i];
  }

  return added;
}

AstNode **astOpenBlocks(AstNode **ast, int *count) {
  int total = countWithBlocks(ast, *count);
  AstNode **all = (AstNode **)malloc(((size_t)total + 1) * sizeof(AstNode *));

  if (all == NULL) {
    fprintf(stderr, "Out of memory reading module blocks.\n");
    exit(EXIT_CODE_OS_ERR);
  }

  addWithBlocks(ast, *count, all);
  free(ast);
  *count = total;
  return all;
}
