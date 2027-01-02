#ifndef kirby_ast_h
#define kirby_ast_h
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#include "number_kind.h"
#include "operator_traits.h"
#include "span.h"
#include "strbuf.h"
#include "token.h"

typedef enum {
  NODE_ERROR, // text is missing here; has no data
  NODE_LITERAL,
  NODE_UNARY,
  NODE_BINARY,
  NODE_GROUPING,
  NODE_VARIABLE,
  NODE_ASSIGN,
  NODE_AND,
  NODE_OR,
  NODE_OR_ELSE,
  NODE_CALL,
  NODE_GET,
  NODE_SET,
  NODE_SELF,
  NODE_INDEX_GET,
  NODE_INDEX_SET,
  NODE_EXPR_STMT,
  NODE_VAR_DECL,
  NODE_BLOCK,
  NODE_IF,
  NODE_WHILE,
  NODE_FOR,
  NODE_RETURN,
  NODE_FUNCTION,
  NODE_STRUCT,
  NODE_STRUCT_INIT,
  NODE_IMPL,
  NODE_TRAIT,
  NODE_ARRAY,
  NODE_BREAK,
  NODE_CONTINUE,
  NODE_TYPE,
  NODE_TYPE_ALIAS,
  NODE_TYPE_FUNCTION,
  NODE_TYPE_LIST,
  NODE_TYPE_ARRAY,
  NODE_INTERP_STRING,
  NODE_CAST,
  NODE_ENUM,
  NODE_VARIANT,
  NODE_TUPLE,
  NODE_TYPE_TUPLE,
  NODE_PATTERN_DECL,
  NODE_PATTERN_NAME,
  NODE_PATTERN_STRUCT,
  NODE_PATTERN_TUPLE,
  NODE_PATTERN_ARRAY,
  NODE_PATTERN_WILDCARD, // `_` in a pattern; has no data
  NODE_MATCH,
  NODE_PATTERN_LITERAL, // a number, string or bool in a pattern
  NODE_PATTERN_VARIANT, // a variant of an enum in a pattern
  NODE_USE,             // `use shop::cart;`
  NODE_MODULE,          // `module discount { ... }`
  // Sentinel
  NODE_COUNT
} NodeKind;

typedef struct AstNode AstNode;

/**
 * The traits one generic parameter must implement, as written after the `:`
 * in `T: Display + Eq`. `count` is 0 for a parameter with no bound.
 */
typedef struct {
  Token *traits;
  // The span of each of `traits`, in the same order
  Span *traitSpans;
  int count;
  /**
   * The type nodes written after each trait, as `T` in `S: Source[T]`: one
   * array for each trait and the counts to go with them. Both are NULL when no
   * trait of the parameter has arguments.
   */
  struct AstNode ***traitArgs;
  int *traitArgCounts;
} GenericBounds;

void print_ast(StrBuf *sb, AstNode *ast);

typedef enum {
  LITERAL_UNIT,
  LITERAL_BOOL,
  LITERAL_NUMBER,
  LITERAL_STRING
} LiteralKind;

typedef struct {
  LiteralKind kind;
  union {
    bool boolean;
    struct {
      NumberKind kind;
      NumberPayload as;
      /**
       * A plain, unsuffixed integer literal, e.g. `42` -- as opposed to a
       * suffixed (`42f64`, `42u8`) or decimal (`1.5`) literal. Its kind is
       * i64 unless the type checker changes it to the kind that is expected.
       */
      bool literalIsPlainInteger;
      /**
       * For a plain integer literal, its exact value, unless it does not fit
       * in 64 bits (`literalValueFits` is false).
       */
      uint64_t literalValue;
      bool literalValueFits;
    } number;
    struct {
      const char *chars;
      int length;
    } string;
  } as;
} LiteralNode;

typedef struct {
  Token op;
  AstNode *operand;
  /**
   * Set by the type checker when the operand is a struct or a generic
   * parameter, so `-a` calls the operand's trait method. NULL for a number.
   */
  const OperatorTrait *traitDispatch;
} UnaryNode;

/**
 * How `==` compares two tuples of one type, item by item. The compiler has no
 * types, so the type checker records it.
 */
typedef struct TupleComparison TupleComparison;

typedef struct {
  // The items of a tuple item. NULL for any other item
  const TupleComparison *tuple;
  // The trait method that compares the item. NULL to compare its value
  const OperatorTrait *traitDispatch;
} TupleItemComparison;

struct TupleComparison {
  TupleItemComparison *items;
  int count;
};

typedef struct {
  Token op;
  AstNode *left;
  AstNode *right;
  /**
   * `+` on two strings. The compiler has no types, so the type checker sets
   * this to let it join chains of strings with @str_concat.
   */
  bool isStringConcat;
  /**
   * Set by the type checker when the operands are structs or generic
   * parameters, so the operator calls the left operand's trait method. NULL
   * for numbers and strings.
   */
  const OperatorTrait *traitDispatch;
  /**
   * Set for `==` and `!=` on tuples
   */
  const TupleComparison *tupleComparison;
} BinaryNode;

typedef struct {
  AstNode *expr;
  /**
   * The cast's target type, e.g. the `T` in `value as T`
   */
  AstNode *type;
  /**
   * The `as` keyword — used for error location.
   */
  Token as;
  /**
   * The target's number kind, set by the type checker because the compiler
   * has no types. Valid for casts the type checker accepted, which are
   * always to a number kind.
   */
  NumberKind target;
} CastNode;

typedef struct {
  AstNode *inner;
} GroupingNode;

typedef struct {
  Token name;
  // The name as written, which without its module is shorter than
  // `name`
  Span nameSpan;
  /**
   * Set by the type checker when the name is a type alias of a struct, as in
   * `Alias.method()`: the struct to read instead. Its length is 0 otherwise.
   */
  Token structName;
  /**
   * The type arguments written after `::` on a trait, as `i64` in
   * `Source::[i64].next(counter)`. NULL when there are none.
   */
  struct AstNode **typeArgs;
  int typeArgCount;
} VariableNode;

typedef struct {
  Token name;
  // The name as written, as for VariableNode
  Span nameSpan;
  AstNode *value;
} AssignNode;

typedef struct {
  AstNode *left;
  AstNode *right;
  /**
   * Set by the type checker for `??`. The compiler has no types, so it needs
   * the position of the `Some` variant.
   */
  int someVariant;
} LogicalNode;

typedef struct {
  AstNode *expr;
} ExprStmtNode;

typedef struct {
  AstNode *expr;
  /**
   * The value's type implements Display, so it prints through to_string().
   * Set by the type checker, because the compiler has no types.
   */
  bool usesDisplay;
} PrintNode;

typedef struct {
  AstNode *value;
} ReturnNode;

typedef struct {
  Token keyword;
} SelfNode;

/**
 * How a print function writes a value that holds items with a Display impl.
 */
typedef enum {
  DISPLAY_PLAN_AS_IS,   // printed by the print function itself
  DISPLAY_PLAN_DISPLAY, // written with to_string(), from the type's Display
  DISPLAY_PLAN_LIST,    // a list: every item is written by items[0]
  DISPLAY_PLAN_ARRAY,   // an array: every item is written by items[0]
  DISPLAY_PLAN_TUPLE,   // a tuple: item i is written by items[i]
} DisplayPlanKind;

typedef struct DisplayPlan {
  DisplayPlanKind kind;
  struct DisplayPlan **items;
  int itemCount;
} DisplayPlan;

typedef struct {
  AstNode *callee;
  /**
   * closing ')' — used for error location
   */
  Token paren;
  AstNode **args;
  int argCount;
  /**
   * A call to @print, @println, @eprint, or @eprintln whose argument's type
   * implements Display, so it's converted with to_string() first. Natives
   * can't call Kirby methods, so the compiler does it. Set by the type
   * checker, because the compiler has no types.
   */
  bool argUsesDisplay;
  /**
   * For a print function called on a list, array or tuple that holds items
   * with a Display impl: how to write each part. NULL otherwise. Set by the
   * type checker.
   */
  struct DisplayPlan *argDisplayPlan;
  /**
   * `Trait.method(value, ...)`: the callee's object names the trait, and the
   * first argument is the value the method runs on. Set by the type checker.
   */
  bool isTraitCall;
  /**
   * The call has the type `never`, so it never finishes. Set by the type
   * checker, because the definite assignment check has no types.
   */
  bool neverReturns;
} CallNode;

typedef struct {
  AstNode *object;
  /**
   * A name, or a number token for a tuple position such as `pair.0`
   */
  Token name;
  // The name or the number alone
  Span nameSpan;
  /**
   * Set by the type checker when the call is to a method of a primitive type,
   * such as "string". NULL for every other get. The compiler turns the call
   * into a plain function call, because it has no types of its own.
   */
  const char *primitiveOwner;
  // For such a call, the name of the trait the method came from. NULL when it
  // is a method of the type itself.
  const char *primitiveTrait;
  // For such a call, true when the method is static, so the call has no
  // receiver value, as in `f64.default()`
  bool primitiveIsStatic;
  /**
   * Set by the type checker on a call of a trait's method that must run that
   * trait's version, even when the receiver has a method of its own with the
   * same name: a call through a type parameter's bound, and `Trait.method(x)`.
   * The name of the trait. NULL for every other get.
   */
  const char *viaTrait;
  // It is called, as in `a.b()`, so a method comes before a field
  bool isCalled;
  // Set by the type checker on a call of the function in a field, when the name
  // alone would run a method that the code can't use
  bool isFieldCall;
} GetNode;

typedef struct {
  AstNode *object;
  Token name;
  // The name alone
  Span nameSpan;
  AstNode *value;
} SetNode;

typedef struct {
  AstNode *object;
  AstNode *index;
  /**
   * opening '[' — used for error location
   */
  Token bracket;
} IndexGetNode;

typedef struct {
  AstNode *object;
  AstNode *index;
  AstNode *value;
  Token bracket;
} IndexSetNode;

typedef struct {
  Token name;
  // The name as written, as for VariableNode
  Span nameSpan;
  /**
   * NODE_TYPE nodes
   */
  AstNode **genericArgs;
  int genericArgCount;
} TypeNode;

typedef struct {
  Token name;
  // The name alone
  Span nameSpan;
  /**
   * arena-allocated array of bare generic parameter name tokens, e.g. the
   * `T` in `type Wrapper[T] = T;`. Distinct from TypeNode.genericArgs --
   * these are parameter *declarations* (bare names), not type arguments.
   */
  Token *genericParams;
  /** The span of each name in `genericParams`. */
  Span *genericParamSpans;
  int genericParamCount;
  /** The traits each parameter must implement. NULL when there are no
   * parameters. */
  GenericBounds *genericBounds;
  /**
   * The type expression on the right of `=`.
   */
  AstNode *target;
} TypeAliasNode;

/**
 * A function-type expression, e.g. `fun (i64, i64) => i64`. Distinct from
 * TypeNode -- a function type has no name to hang nominal identity on, it's
 * compared structurally (params + return) instead.
 */
typedef struct {
  /**
   * arena-allocated array of NODE_TYPE(-like) nodes
   */
  AstNode **paramTypes;
  int paramCount;
  /**
   * Never NULL -- the return type is mandatory on a function type, same as
   * on a real function declaration.
   */
  AstNode *returnType;
} TypeFunctionNode;

/**
 * A list type, e.g. `[i64]`.
 */
typedef struct {
  AstNode *elementType;
} TypeListNode;

/**
 * A fixed size array type, e.g. `[i64; 3]`.
 */
typedef struct {
  AstNode *elementType;
  // The expression written after `;`. The type checker accepts a whole number,
  // or in the standard library the name of a `const` parameter.
  AstNode *length;
} TypeArrayNode;

typedef struct {
  // Set for a struct's field, which is not a node of its own
  Span span;
  Token name;
  // The name alone
  Span nameSpan;
  AstNode *initializer;
  /**
   * Type annotation, if present.
   *
   * NULL if not present.
   */
  AstNode *declaredType;
  bool isMutable;
  bool isPublic;
} VarDeclNode;

typedef struct {
  AstNode **stmts;
  int count;
  AstNode *value;
  // From the opening brace to the closing one
  Span span;
} BlockNode;

typedef struct {
  AstNode *condition;
  AstNode *thenBranch;
  /**
   * NULL if no else clause
   */
  AstNode *elseBranch;
} IfNode;

typedef struct {
  AstNode *condition;
  AstNode *body;
} WhileNode;

typedef struct {
  Token token;
} BreakNode;

typedef struct {
  Token token;
} ContinueNode;

typedef struct {
  AstNode *init;
  AstNode *condition;
  AstNode *body;
  AstNode *increment;
} ForNode;

typedef struct {
  // As AstNode.broken, for code that only has the function
  bool broken;
  // Set by the type checker when it has reported the type errors in the
  // signature or, for a lambda with an unknown parameter type, in the body
  bool isReported;
  Token name;
  // The name alone. For a lambda, which has no name, the `fun` keyword.
  Span nameSpan;
  /**
   * arena-allocated array of Token
   */
  Token *params;
  /**
   * arena-allocated arrays with one entry per parameter: the name alone, and
   * the whole parameter such as `a: i64`
   */
  Span *paramNameSpans;
  Span *paramSpans;
  /**
   * Function parameter types, if present.
   *
   * NULL if not present on param.
   */
  AstNode **paramTypes;
  int arity;
  BlockNode body;    // used when exprBody == NULL;
  AstNode *exprBody; // non-NULL for `fun name(...) = expr;` bodies
  /**
   * Function return type, if present.
   *
   * NULL if not present.
   */
  AstNode *returnType;
  bool isMethod;
  bool hasSelf;
  // Where `self` is in the parameter list, when hasSelf is set
  Span selfSpan;
  bool isLambda;
  bool isPublic;
  // Is this a fun declaration in a trait? e.g. no body
  bool isTraitSignature;
  bool isNative; // A standard library declaration of a function written in C
  /**
   * arena-allocated array of bare generic parameter name tokens, e.g. the
   * `T` in `fun sum[T](a: T, b: T): T`. NULL/0 for a non-generic function.
   * Never set for lambdas -- there's no name slot to attach `[T]` to.
   */
  Token *genericParams;
  /** The span of each name in `genericParams`. */
  Span *genericParamSpans;
  int genericParamCount;
  /**
   * The traits each generic parameter must implement, such as the `Display` in
   * `fun show[T: Display](x: T)`. Has one entry per generic parameter, with a
   * count of 0 for a parameter with no bound. NULL when `genericParamCount` is
   * 0.
   */
  GenericBounds *genericBounds;
  /** Which parameters are lengths, declared as `const N`. NULL when none can
   * be. */
  bool *genericIsConst;
} FunctionNode;

typedef struct {
  Token name;
  // The name alone
  Span nameSpan;
  /**
   * arena-allocated array of bare generic parameter name tokens, e.g. the
   * `T` in `struct Box[T]`. NULL/0 for a non-generic struct.
   */
  Token *genericParams;
  /** The span of each name in `genericParams`. */
  Span *genericParamSpans;
  int genericParamCount;
  /** The traits each parameter must implement. NULL when there are no
   * parameters. */
  GenericBounds *genericBounds;
  VarDeclNode *fields;
  int fieldCount;
} StructNode;

typedef struct {
  Span span;
  Token name;
  // The number literal written after `=`. NULL when there is none.
  AstNode *value;
  // The value was written with a leading `-`
  bool isNegative;
  /**
   * The variant's number and its kind, set by the type checker when the enum
   * has numbers
   */
  bool hasNumber;
  NumberKind numberKind;
  NumberPayload number;
  // The name alone. `span` covers the whole variant.
  Span nameSpan;
  // How many values the variant holds. 0 for a variant with no values.
  int valueCount;
  // True for `Name { a: T }`, false for `Name(T)`.
  bool isNamed;
  // arena-allocated. NULL when `isNamed` is false or there are no values.
  Token *valueNames;
  // The name alone of each of `valueNames`, in the same order
  Span *valueNameSpans;
  // arena-allocated type nodes, one per value
  AstNode **valueTypes;
  /**
   * How the generated `equals` compares each value, one for each. Set by the
   * type checker when `EnumNode.generateEquals` and the variant holds values.
   */
  TupleItemComparison *valueEquals;
} EnumVariantNode;

typedef struct {
  Token name;
  Span nameSpan;
  // The `u8` in `enum(u8) Name`. NULL when no type is written.
  AstNode *numberType;
  /**
   * arena-allocated array of bare generic parameter name tokens, e.g. the
   * `T` in `enum Option[T]`. NULL/0 for a non-generic enum.
   */
  Token *genericParams;
  /** The span of each name in `genericParams`. */
  Span *genericParamSpans;
  int genericParamCount;
  /** The traits each parameter must implement. NULL when there are no
   * parameters. */
  GenericBounds *genericBounds;
  /**
   * arena-allocated, in the order written
   */
  EnumVariantNode *variants;
  int variantCount;
  /**
   * Set by the type checker when the enum gets an `equals` without an `impl
   * Eq`
   */
  bool generateEquals;
} EnumNode;

// `Colors::Red`
typedef struct {
  Token owner;
  Token name;
  Span ownerSpan;
  Span nameSpan;
  /**
   * The declared name of the enum, set by the type checker, as `owner` can be
   * `Self` or a type alias.
   */
  Token enumName;
  // Its position in the enum's declaration, set by the type checker
  int index;
} VariantNode;

typedef struct {
  Token name;
  // The name alone. For the shorthand `Point { x }` it is also the span of the
  // value.
  Span nameSpan;
  AstNode *value;
  // For a variant's values: the position of the value in the variant's
  // declaration, set by the type checker
  int position;
} StructInitFieldNode;

typedef struct {
  Token name;
  // The name as written, as for VariableNode. For a variant, the enum's.
  Span nameSpan;
  // The `Shape::Rect` of `Shape::Rect { width: 1.0 }`. NULL for a struct, whose
  // `name` is the struct's name. For a variant, `name` is the enum's name.
  AstNode *variant;
  StructInitFieldNode *fields;
  int fieldCount;
  // The struct's name when `name` is a type alias of it, as for VariableNode
  Token structName;
} StructInitNode;

// What an impl block is for
typedef enum {
  IMPL_TARGET_NAME,  // `impl Box[T]`, `impl string`
  IMPL_TARGET_LIST,  // `impl[T] [T]`
  IMPL_TARGET_ARRAY, // `impl[T, const N] [T; N]`
  IMPL_TARGET_TUPLE, // `impl[A, B] (A, B)`
} ImplTargetKind;

typedef struct {
  ImplTargetKind targetKind;
  /** Whether the impl lists its type parameters after `impl`, as in
   * `impl[T: Display] Display for Box[T]`. */
  bool hasHeader;
  /**
   * The type's name, or the `[` token for a list or array target.
   */
  Token targetName;
  // The name alone, for a struct or enum target.
  Span targetNameSpan;
  /** The struct or enum the impl is for, set by the type checker. It differs
   * from `targetName` when that is a type alias. NULL for every other target.
   */
  struct Type *targetType;
  /**
   * arena-allocated array of bare generic parameter name tokens, e.g. the
   * `T` in `impl Box[T]` or `impl[T] [T]`. A struct impl has as many as the
   * struct declares. They stand for the struct's parameters in order, and the
   * names can differ. A list or array impl declares its own after `impl`.
   */
  Token *genericParams;
  /** The span of each name in `genericParams`. */
  Span *genericParamSpans;
  /** The span of each parameter a struct impl with a header writes again after
   * the struct's name, as the `T` of `impl[T] Display for Box[T]`. NULL
   * otherwise. */
  Span *targetParamSpans;
  int genericParamCount;
  /** Which parameters are lengths, declared as `const N`. NULL for a struct
   * impl. */
  bool *genericIsConst;
  /** The bounds of a list or array impl's parameters, as in
   * `impl[T: Display] [T]`. NULL for a struct impl, which takes its bounds from
   * the struct. */
  GenericBounds *genericBounds;
  /** The names in a list or array target: the item type's, and for an array
   * the length's, which can be `_`. */
  Token itemName;
  Token lengthName;
  /** The spans of `itemName` and `lengthName`. */
  Span itemNameSpan;
  Span lengthNameSpan;
  /** The item names in a tuple target, as `A` and `B` in `(A, B)`. */
  Token *tupleItems;
  /** The span of each name in `tupleItems`. */
  Span *tupleItemSpans;
  int tupleItemCount;
  // impl Trait for Struct?
  bool hasTraitName;
  Token traitName;
  Span traitNameSpan;
  /**
   * Set by the type checker when the impl's methods are named by more than the
   * trait: `Source[i64]` for `impl Source[i64] for Counter`. NULL otherwise.
   */
  const char *traitKey;
  /** Set by the type checker when the impl repeats one the type already has,
   * so its methods aren't checked. */
  bool isRejected;
  /** arena-allocated type nodes written after the trait's name, as `i64` in
   * `impl Source[i64] for Counter`. NULL when there are none. */
  AstNode **traitArgs;
  int traitArgCount;
  FunctionNode **methods;
  int methodCount;
  // Set by the type checker when it leaves out a method that has no name
  /**
   * Set by the type checker when the block adds methods to a primitive type,
   * such as "string" or "u8", or implements a trait for one. NULL for every
   * other impl.
   */
  const char *primitiveOwner;
} ImplNode;

typedef struct {
  Token name;
  Span nameSpan;
  /** arena-allocated type parameter names, as `T` in `trait Source[T]`. NULL
   * for a trait without any. */
  Token *genericParams;
  /** The span of each name in `genericParams`. */
  Span *genericParamSpans;
  int genericParamCount;
  bool hasSupertrait;
  Token supertrait;
  Span supertraitSpan;
  /**
   * arena-allocated array of FunctionNode pointers, each with
   * isTraitSignature == true -- required methods with no body.
   */
  FunctionNode **methods;
  int methodCount;
  bool isBuiltin;
} TraitNode;

/**
 * A tuple type, e.g. `(i64, string)` or `(i64,)`.
 */
typedef struct {
  /**
   * arena-allocated array of NODE_TYPE(-like) nodes. There is at least one.
   */
  AstNode **itemTypes;
  int count;
} TypeTupleNode;

/**
 * Called in the parser's arrayLiteral function
 *
 * It is heap-allocated via realloc and must be
 * freed with arrayNodeDataFree() once its contents have been copied into
 * the AST arena — it does not live inside AstNode itself. See ArrayNode
 * below, which holds the arena-owned copy.
 */
typedef struct {
  AstNode **data;
  int count;
  int capacity;
} ArrayNodeData;

typedef struct {
  /**
   * arena-allocated array of element node pointers
   */
  AstNode **items;
  int count;
  /**
   * Set by the type checker when the literal makes a fixed size array rather
   * than a list.
   */
  bool isFixedSize;
} ArrayNode;

/**
 * A tuple literal, e.g. `(1, "a")` or `(1,)`.
 */
typedef struct {
  /**
   * arena-allocated array of item node pointers. There is at least one.
   */
  AstNode **items;
  int count;
} TupleNode;

/**
 * A `let` or `var` that destructures a value with a pattern, such as
 * `let Box { value } = box;`. `pattern` is a NODE_PATTERN_* node.
 */
typedef struct {
  AstNode *pattern;
  AstNode *initializer;
  bool isMutable;
} PatternDeclNode;

// A pattern that declares one variable
typedef struct {
  Token name;
} PatternNameNode;

// A pattern that fits one value, such as `0`, `-1`, `"a"` or `true`
typedef struct {
  /**
   * A NODE_LITERAL, or a NODE_UNARY `-` applied to a number NODE_LITERAL.
   */
  AstNode *value;
} PatternLiteralNode;

// A pattern that fits one variant of an enum, such as `Colors::Red`,
// `Shape::Circle(radius)` or `Shape::Rect { width, height: 0.0 }`
typedef struct {
  // The NODE_VARIANT that names the variant
  AstNode *variant;
  // The patterns for the variant's values. There are none when no brackets are
  // written, and at least one when they are.
  int itemCount;
  AstNode **items;
  // The value each item is for, in the order written, when `isNamed`
  Token *itemNames;
  // The span of each of `itemNames`, in the same order
  Span *itemNameSpans;
  bool isNamed;
  // Which declared value each item takes, counting from 0. Set when the
  // pattern is checked.
  int *positions;
  // Whether it is written in an arm of a match, or in a `let`
  bool isInArm;
} PatternVariantNode;

typedef struct {
  Token name;
  // The name alone. A shorthand field's name pattern has the same span.
  Span nameSpan;
  AstNode *pattern;
} PatternFieldNode;

// `Name { field, field: pattern }`. A shorthand field holds a name pattern.
typedef struct {
  Token name;
  // The name as written, as for VariableNode
  Span nameSpan;
  PatternFieldNode *fields;
  int fieldCount;
} PatternStructNode;

// `(pattern, pattern)`. There is at least one item.
typedef struct {
  AstNode **items;
  int count;
} PatternTupleNode;

// `[pattern, pattern]`. It takes a list or an array with exactly this many
// items, or at least this many when it ends with `..`. There can be none.
typedef struct {
  AstNode **items;
  int count;
  // Ends with `..`, which takes any items that are left
  bool hasRest;
  // Set by the type checker. True when the length of the value is only known
  // when the program runs, which is every list.
  bool checkLength;
} PatternArrayNode;

// One arm of a `match`: `pattern => body`
typedef struct {
  // A NODE_PATTERN_* node
  AstNode *pattern;
  AstNode *body;
} MatchArmNode;

// `match (value) { pattern => body, ... }`. There is at least one arm.
typedef struct {
  // The `match` keyword, for errors
  Token keyword;
  AstNode *value;
  MatchArmNode *arms;
  int armCount;
} MatchNode;

/**
 * How a value becomes a string, e.g. in an interpolated string.
 */
typedef enum {
  STRING_CONVERSION_UNDEFINED, // not yet chosen by the type checker
  STRING_CONVERSION_STRING,    // already a string
  STRING_CONVERSION_NUMBER,    // @number_to_string
  STRING_CONVERSION_BOOL,      // @bool_to_string
  STRING_CONVERSION_DISPLAY,   // to_string(), from the type's Display impl
} StringConversion;

typedef struct {
  AstNode *expr;
  /**
   * Set by the type checker, because the compiler has no types to choose a
   * conversion from.
   */
  StringConversion conversion;
} InterpPart;

/**
 * `$"Hello {name}!"`
 */
typedef struct {
  /**
   * arena-allocated. Literal text (NODE_LITERAL strings) and placeholder
   * expressions in source order. Empty text is left out, so `$"{a}{b}"`
   * joins two parts, not three.
   */
  InterpPart *parts;
  int count;
} InterpStringNode;

void arrayNodeDataInit(ArrayNodeData *and);
void arrayNodeDataWrite(ArrayNodeData *and, AstNode *item);
void arrayNodeDataFree(ArrayNodeData *and);

// One name of a `use` line, as `format as show`
typedef struct {
  Token name;
  Span nameSpan;
  // The name after `as`, or `name` again when there is none
  Token alias;
  Span aliasSpan;
  // Set by the pass over names
  struct Import *import;
} UseItem;

// `use shop::money::{Money, format as show};`
typedef struct {
  // What comes before the names, as `shop::money`. Its length is 0 when nothing
  // does, as in `use shop;`
  Token path;
  Span pathSpan;
  bool hasBraces;
  UseItem *items;
  int itemCount;
} UseNode;

// `module discount { ... }`
typedef struct {
  Token name;
  Span nameSpan;
  // `use` lines and declarations
  AstNode **items;
  int itemCount;
  // Set when its names are declared
  struct Module *module;
} ModuleNode;

struct AstNode {
  NodeKind kind;
  Span span;
  // A parse error was reported somewhere in the text of this node
  bool broken;
  // Found at the top level of a file with a parse error, where it may not
  // belong
  bool misplaced;
  // A top-level declaration that is marked `pub`
  bool isPublic;
  // The module of a top-level declaration, set when its names are looked up
  const struct Module *module;
  union {
    LiteralNode literal;
    UnaryNode unary;
    BinaryNode binary;
    GroupingNode grouping;
    VariableNode variable;
    AssignNode assign;
    LogicalNode logical;
    CallNode call;
    GetNode get;
    SetNode set;
    IndexGetNode indexGet;
    IndexSetNode indexSet;
    SelfNode self_;
    ExprStmtNode exprStmt;
    VarDeclNode varDecl;
    BlockNode block;
    IfNode if_;
    WhileNode while_;
    ForNode for_;
    ReturnNode return_;
    FunctionNode function;
    StructNode struct_;
    StructInitNode structInit;
    ImplNode impl;
    TraitNode trait_;
    ArrayNode array;
    BreakNode break_;
    ContinueNode continue_;
    TypeNode type_;
    TypeAliasNode typeAlias;
    TypeFunctionNode typeFunction;
    TypeListNode typeList;
    TypeArrayNode typeArray;
    InterpStringNode interpString;
    CastNode cast;
    EnumNode enum_;
    VariantNode variant;
    TupleNode tuple;
    TypeTupleNode typeTuple;
    PatternDeclNode patternDecl;
    PatternNameNode patternName;
    PatternLiteralNode patternLiteral;
    PatternVariantNode patternVariant;
    PatternStructNode patternStruct;
    PatternTupleNode patternTuple;
    PatternArrayNode patternArray;
    MatchNode match_;
    UseNode use;
    ModuleNode module;
  } as;
};

/**
 * Puts what each `module` block declares in the place of the block, after the
 * names are looked up. Takes the list that parse() gave and returns a new one,
 * which the caller frees.
 */
AstNode **astOpenBlocks(AstNode **ast, int *count);

// Calls `visit` with each name a pattern declares, in the order written.
void astPatternForEachName(const AstNode *pattern,
                           void (*visit)(const Token *name, void *context),
                           void *context);

// The span of the node that holds `function`, such as a method of an impl
Span astFunctionSpan(const FunctionNode *function);

AstNode *astAlloc(NodeKind kind, Span span);
void *astAllocRaw(size_t size);

void astFreeAll(void);

#endif
