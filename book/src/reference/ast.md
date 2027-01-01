# AST

## Generate an AST

```c
// src/parser.h

/**
 * Parses `source` into a flat array of AST nodes.
 *
 * The caller must call `astFreeAll()` to free AST arena memory after use.
 *
 * @param source The source code to parse
 * @param outCount The number of top-level declarations parsed.
 * @param hadError If any parse error was reported.
 * @param outEnd The span of the EOF token
 */
AstNode **parse(const char *source, int *outCount, bool *hadError,
                Span *outEnd);

```

```c
// src/ast.h

/**
 * The `parse` caller calls this to free the AST.
 */
void astFreeAll(void);
```

### Span

Every node records where it is in the source.

```c
// src/span.h

typedef struct {
  int fileId;
  int startOffset;
  int endOffset;
  int startLine;
  int startColumn;
  int endLine;
  int endColumn;
} Span;
```

Offsets count bytes from the start of the source. Lines and columns start at 0,
and a column counts bytes. The end is the position just after the last byte.

A node starts at its first token and ends at its last one. An infix expression
such as `a + b` starts where its left side starts. A declaration starts at its
keyword, such as `let`, `fun` or `pub`.

`astFunctionSpan()` gives the span of a method, which an impl or a trait holds
as a `FunctionNode`.

A struct's field and an enum's variant are not nodes, so each holds its own
`span`.

### AstNode

```c
struct AstNode {
  NodeKind kind;
  Span span;
  // A top-level declaration that is marked `pub`
  bool isPublic;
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
```

### Literals

```c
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
```

### Operators

```c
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

/** One row of the operator table in `operator_traits.h`. */
typedef struct {
  TokenType token;
  const char *trait;
  const char *method;
  bool isUnary;
} OperatorTrait;
```

### Grouping Expression

```c
typedef struct {
  AstNode *inner;
} GroupingNode;
```

### Identifiers/Bindings

```c
typedef struct {
  Token name;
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
```

### Assignment

```c
typedef struct {
  Token name;
  AstNode *value;
} AssignNode;
```

### And/Or

```c
typedef struct {
  AstNode *left;
  AstNode *right;
} LogicalNode;
```

### Expression Statements

Expressions followed by a semicolon.

```c
typedef struct {
  AstNode *expr;
} ExprStmtNode;
```

### Calling Functions

```c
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
```

### Getting/Setting Instance Fields

```c
typedef struct {
  AstNode *object;
  /**
   * A name, or a number token for a tuple position such as `pair.0`
   */
  Token name;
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
} GetNode;
```

```c
typedef struct {
  AstNode *object;
  Token name;
  AstNode *value;
} SetNode;
```

### Index Accessing

```c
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
```

### Types

```c
typedef struct {
  Token name;
  /**
   * NODE_TYPE nodes
   */
  AstNode **genericArgs;
  int genericArgCount;
} TypeNode;

typedef struct {
  Token name;
  /**
   * arena-allocated array of bare generic parameter name tokens, e.g. the
   * `T` in `type Wrapper[T] = T;`. Distinct from TypeNode.genericArgs --
   * these are parameter *declarations* (bare names), not type arguments.
   */
  Token *genericParams;
  int genericParamCount;
  /** The traits each parameter must implement. NULL when there are no
   * parameters. */
  GenericBounds *genericBounds;
  /**
   * The type expression on the right of `=`.
   */
  AstNode *target;
} TypeAliasNode;
```

```c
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
  int length;
  // The standard library can name the length instead, as in `[T; N]`
  bool hasLengthName;
  Token lengthName;
} TypeArrayNode;
```

### Let/Var Bindings

```c
typedef struct {
  // Set for a struct's field, which is not a node of its own
  Span span;
  Token name;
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
```

### Patterns

A `let` or `var` can destructure a value with a pattern instead of naming one
variable: `let Box { value } = box;` and `let (a, b) = pair;`. It has no type
annotation, and it needs an initializer.

A pattern is a name, a wildcard, a struct pattern, a tuple pattern, or an array
pattern. A wildcard is `_`, which takes a value without declaring a variable. It
prints as `_`. Patterns nest. In
`Point { x, y: v }`, the field `x` is the shorthand for `x: x`, so both fields
hold a name pattern. `krb parse` prints a pattern declaration as
`(let (pattern-struct Point (field x x) (field y v)) point)` and a tuple
pattern as `(pattern-tuple a b)`. An array pattern prints as
`(pattern-array a b)`, and
`(pattern-array a b ..)` when it ends with `..`.

```c
/**
 * A `let` or `var` with a pattern, e.g. `let (a, b) = pair;`.
 */
typedef struct {
  /**
   * A NODE_PATTERN_NAME, NODE_PATTERN_WILDCARD, NODE_PATTERN_STRUCT,
   * NODE_PATTERN_TUPLE or NODE_PATTERN_ARRAY node.
   */
  AstNode *pattern;
  AstNode *initializer;
  bool isMutable;
} PatternDeclNode;

/**
 * A pattern that declares one variable, e.g. `a`.
 */
typedef struct {
  Token name;
} PatternNameNode;

typedef struct {
  Token name;
  AstNode *pattern;
} PatternFieldNode;

/**
 * A struct pattern, e.g. `Point { x, y: v }`.
 */
typedef struct {
  Token name;
  /**
   * arena-allocated, in the order written
   */
  PatternFieldNode *fields;
  int fieldCount;
} PatternStructNode;

/**
 * A tuple pattern, e.g. `(a, b)` or `(a,)`.
 */
typedef struct {
  /**
   * arena-allocated array of pattern nodes. There is at least one.
   */
  AstNode **items;
  int count;
} PatternTupleNode;

/**
 * An array pattern, e.g. `[a, b]` or `[a, b, ..]`. It takes a list or an array
 * with exactly this many items, or at least this many when it ends with `..`.
 * There can be none.
 */
typedef struct {
  /**
   * arena-allocated array of pattern nodes
   */
  AstNode **items;
  int count;
  /**
   * Ends with `..`, which takes any items that are left
   */
  bool hasRest;
  /**
   * Set by the type checker. True when the length of the value is only known
   * when the program runs, which is every list.
   */
  bool checkLength;
} PatternArrayNode;
```

### Match

A `match` picks the first arm whose pattern fits a value. The value is in
parentheses, as the condition of an `if` is. An arm is a pattern, `=>` and an
expression. Arms are separated by commas, and the last comma is optional. The
comma may also be left out after an arm whose expression ends with a `}`, such
as a block.

`krb parse` prints it as `(match value (arm pattern body) ...)`, for example
`(match pair (arm (pattern-tuple a b) (+ a b)) (arm _ 0))`.

An arm's pattern may also be a literal: a number that may start with `-`, a
plain string, `true` or `false`. `krb parse` prints it as
`(pattern-literal 1)`. A literal may be the whole pattern of an arm or a part of
a struct, tuple or array pattern in an arm. A `let` or `var` pattern takes no
literal, so `PatternDeclNode.pattern` never holds one.

A variant of an enum can be written the same way, such as `Colors::Red` or
`Self::Red`. `krb parse` prints it as `(pattern-variant Colors::Red)`. It may
be the whole pattern of an arm or a part of another pattern in an arm, and
`PatternDeclNode.pattern` never holds one.

A variant that holds values lists a pattern for each one: `Shape::Circle(radius)`
for positional values and `Shape::Rect { width, height: h }` for named ones. A
named value written alone, such as `width`, is a name pattern. `krb parse`
prints them as `(pattern-variant Shape::Circle radius)` and
`(pattern-variant Shape::Rect (value width width) (value height h))`. The
brackets need at least one pattern, and a trailing comma is allowed.

```c
/**
 * A literal pattern, such as `0`, `-1`, `"a"` or `true`.
 */
typedef struct {
  /**
   * A NODE_LITERAL, or a NODE_UNARY `-` of a number NODE_LITERAL.
   */
  AstNode *value;
} PatternLiteralNode;

/**
 * A pattern that fits one variant of an enum, such as `Colors::Red`,
 * `Shape::Circle(radius)` or `Shape::Rect { width, height: 0.0 }`.
 */
typedef struct {
  /**
   * A NODE_VARIANT node.
   */
  AstNode *variant;
  /**
   * The patterns for the variant's values. There are none when no brackets are
   * written, and at least one when they are.
   */
  int itemCount;
  AstNode **items;
  /**
   * The value each item is for, in the order written, when `isNamed`.
   */
  Token *itemNames;
  bool isNamed;
  /**
   * Which declared value each item takes, counting from 0. Set when the
   * pattern is checked.
   */
  int *positions;
  // Whether it is written in an arm of a match, or in a `let`
  bool isInArm;
} PatternVariantNode;
```

A `match` is read anywhere an expression is. At the start of a statement it
ends the statement without a `;`, like an `if` or a block.

```c
/**
 * One arm of a `match`, e.g. `(a, b) => a + b`.
 */
typedef struct {
  /**
   * A NODE_PATTERN_NAME, NODE_PATTERN_WILDCARD, NODE_PATTERN_LITERAL,
   * NODE_PATTERN_VARIANT, NODE_PATTERN_STRUCT, NODE_PATTERN_TUPLE or
   * NODE_PATTERN_ARRAY node.
   */
  AstNode *pattern;
  AstNode *body;
} MatchArmNode;

/**
 * `match (value) { pattern => body, ... }`. There is at least one arm.
 */
typedef struct {
  /**
   * The `match` keyword, for errors.
   */
  Token keyword;
  AstNode *value;
  MatchArmNode *arms;
  int armCount;
} MatchNode;
```

### Block Statement

```c
typedef struct {
  AstNode **stmts;
  int count;
  AstNode *value;
} BlockNode;
```

### Flow Control

```c
typedef struct {
  AstNode *condition;
  AstNode *thenBranch;
  /**
   * NULL if no else clause
   */
  AstNode *elseBranch;
} IfNode;
```

```c
typedef struct {
  AstNode *init;
  AstNode *condition;
  AstNode *body;
  AstNode *increment;
} ForNode;
```

```c
typedef struct {
  AstNode *condition;
  AstNode *body;
} WhileNode;
```

```c
typedef struct {
  Token token;
} BreakNode;
```

```c
typedef struct {
  Token token;
} ContinueNode;
```

```c
typedef struct {
  AstNode *value;
} ReturnNode;
```

### Generic Bounds

```c
/**
 * The traits one generic parameter must implement, as written after the `:`
 * in `T: Display + Eq`. `count` is 0 for a parameter with no bound.
 */
typedef struct {
  Token *traits;
  int count;
  /** For each trait, the arguments written after it, as `T` in
   * `S: Source[T]`. NULL when no trait of the parameter has arguments. */
  struct AstNode ***traitArgs;
  /** How many arguments each trait has. NULL when `traitArgs` is. */
  int *traitArgCounts;
} GenericBounds;
```

`krb parse` prints a bound after its parameter, as `T:Display+Eq` or
`S:Source[T]`. Functions,
structs and type aliases have bounds. An `impl` doesn't: a struct's impl takes
them from its struct, and a list or array impl has none.

### Functions

```c
typedef struct {
  Token name;
  /**
   * arena-allocated array of Token
   */
  Token *params;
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
```

### Structs

```c
typedef struct {
  Token name;
  /**
   * arena-allocated array of bare generic parameter name tokens, e.g. the
   * `T` in `struct Box[T]`. NULL/0 for a non-generic struct.
   */
  Token *genericParams;
  int genericParamCount;
  /** The traits each parameter must implement. NULL when there are no
   * parameters. */
  GenericBounds *genericBounds;
  VarDeclNode *fields;
  int fieldCount;
} StructNode;
```

```c
typedef struct {
  Token name;
  AstNode *value;
  // For a variant's values: the position of the value in the variant's
  // declaration, set by the type checker
  int position;
} StructInitFieldNode;
```

```c
typedef struct {
  Token name;
  // The `Shape::Rect` of `Shape::Rect { width: 1.0 }`. NULL for a struct, whose
  // `name` is the struct's name. For a variant, `name` is the enum's name.
  AstNode *variant;
  StructInitFieldNode *fields;
  int fieldCount;
  // The struct's name when `name` is a type alias of it, as for VariableNode
  Token structName;
} StructInitNode;
```

### Enums

`krb parse` prints an enum with its number type and its variants, such as
`(enum A : u8 (variant Red = 1) (variant Green))`. A variant that holds values
prints them after its name: `(variant Circle (values f64))` for positional
values, and `(variant Rect (named width f64 height f64))` for named ones.

```c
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
  // How many values the variant holds. 0 for a variant with no values.
  int valueCount;
  // True for `Name { a: T }`, false for `Name(T)`.
  bool isNamed;
  // arena-allocated. NULL when `isNamed` is false or there are no values.
  Token *valueNames;
  // arena-allocated type nodes, one per value
  AstNode **valueTypes;
  /**
   * How the generated `equals` compares each value, one for each. Set by the
   * type checker when `EnumNode.generateEquals` and the variant holds values.
   */
  TupleItemComparison *valueEquals;
} EnumVariantNode;
```

```c
typedef struct {
  Token name;
  // The `u8` in `enum(u8) Name`. NULL when no type is written.
  AstNode *numberType;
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
```

```c
// `Colors::Red`
typedef struct {
  Token owner;
  Token name;
  /**
   * The declared name of the enum, set by the type checker, as `owner` can be
   * `Self` or a type alias.
   */
  Token enumName;
  // Its position in the enum's declaration, set by the type checker
  int index;
} VariantNode;
```

### Impls And Traits

```c
// What an impl block is for
typedef enum {
  IMPL_TARGET_NAME,  // `impl Box[T]`, `impl string`
  IMPL_TARGET_LIST,  // `impl[T] [T]`
  IMPL_TARGET_ARRAY, // `impl[T, const N] [T; N]`
  IMPL_TARGET_TUPLE, // `impl[A, B] (A, B)`
} ImplTargetKind;

typedef struct {
  ImplTargetKind targetKind;
  /** Whether the type parameters are listed after `impl`, as in
   * `impl[T: Display] Display for Box[T]`. Always true for a list, array or
   * tuple target. */
  bool hasHeader;
  /**
   * The type's name, or the `[` token for a list or array target.
   */
  Token targetName;
  /**
   * arena-allocated array of bare generic parameter name tokens, e.g. the
   * `T` in `impl Box[T]` or `impl[T] [T]`. A struct impl has as many as the
   * struct declares. They stand for the struct's parameters in order, and the
   * names can differ. A list or array impl declares its own after `impl`.
   */
  Token *genericParams;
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
  /** The item names in a tuple target, as `A` and `B` in `(A, B)`. */
  Token *tupleItems;
  int tupleItemCount;
  // impl Trait for Struct?
  bool hasTraitName;
  Token traitName;
  /** arena-allocated type nodes written after the trait's name, as `i64` in
   * `impl Source[i64] for Counter`. NULL when there are none. */
  AstNode **traitArgs;
  int traitArgCount;
  FunctionNode **methods;
  int methodCount;
  /**
   * Set by the type checker when the block adds methods to a primitive type,
   * such as "string" or "u8", or implements a trait for one. NULL for every
   * other impl.
   */
  const char *primitiveOwner;
} ImplNode;
```

```c
typedef struct {
  Token name;
  /** arena-allocated type parameter names, as `T` in `trait Source[T]`. NULL
   * for a trait without any. */
  Token *genericParams;
  int genericParamCount;
  bool hasSupertrait;
  Token supertrait;
  /**
   * arena-allocated array of FunctionNode pointers, each with
   * isTraitSignature == true -- required methods with no body.
   */
  FunctionNode **methods;
  int methodCount;
  bool isBuiltin;
} TraitNode;
```

```c
typedef struct {
  Token keyword;
} SelfNode;
```

### Arrays

```c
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
```

```c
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
```

### Tuples

`(1, "a")`, or `(1,)` for one item. `(1)` is a grouping and `()` is the unit
value. An item is read as `pair.0`, a [get](#gettingsetting-instance-fields)
whose name is a number.

```c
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
 * A tuple type, e.g. `(i64, string)` or `(i64,)`.
 */
typedef struct {
  /**
   * arena-allocated array of NODE_TYPE(-like) nodes. There is at least one.
   */
  AstNode **itemTypes;
  int count;
} TypeTupleNode;
```

### Casting

`expr as Type` -- an explicit conversion between number types, e.g.
`value as u8`.

```c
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
```

### Module Blocks

```c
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
```

### Use Lines

```c
// One name of a `use` line, as `format as show`
typedef struct {
  Token name;
  Span nameSpan;
  // The name after `as`, or `name` again when there is none
  Token alias;
  Span aliasSpan;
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
```

### Interpolated Strings

`$"Hello {name}!"`. The type checker sets each part's `conversion`, and the
compiler joins the parts with `@str_concat`.

```c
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
```

```c
void arrayNodeDataInit(ArrayNodeData *and);
void arrayNodeDataWrite(ArrayNodeData *and, AstNode *item);
void arrayNodeDataFree(ArrayNodeData *and);
```

### NodeKind

| Idx | Token                 |
| --: | :-------------------- |
|   0 | `NODE_LITERAL`        |
|   1 | `NODE_UNARY`          |
|   2 | `NODE_BINARY`         |
|   3 | `NODE_GROUPING`       |
|   4 | `NODE_VARIABLE`       |
|   5 | `NODE_ASSIGN`         |
|   6 | `NODE_AND`            |
|   7 | `NODE_OR`             |
|   8 | `NODE_OR_ELSE`        |
|   9 | `NODE_CALL`           |
|  10 | `NODE_GET`            |
|  11 | `NODE_SET`            |
|  12 | `NODE_SELF`           |
|  13 | `NODE_INDEX_GET`      |
|  14 | `NODE_INDEX_SET`      |
|  15 | `NODE_EXPR_STMT`      |
|  16 | `NODE_VAR_DECL`       |
|  17 | `NODE_BLOCK`          |
|  18 | `NODE_IF`             |
|  19 | `NODE_WHILE`          |
|  20 | `NODE_FOR`            |
|  21 | `NODE_RETURN`         |
|  22 | `NODE_FUNCTION`       |
|  23 | `NODE_STRUCT`         |
|  24 | `NODE_STRUCT_INIT`    |
|  25 | `NODE_IMPL`           |
|  26 | `NODE_TRAIT`          |
|  27 | `NODE_ARRAY`          |
|  28 | `NODE_BREAK`          |
|  29 | `NODE_CONTINUE`       |
|  30 | `NODE_TYPE`           |
|  31 | `NODE_TYPE_ALIAS`     |
|  32 | `NODE_TYPE_FUNCTION`  |
|  33 | `NODE_TYPE_LIST`      |
|  34 | `NODE_TYPE_ARRAY`     |
|  35 | `NODE_INTERP_STRING`  |
|  36 | `NODE_CAST`           |
|  37 | `NODE_ENUM`           |
|  38 | `NODE_VARIANT`        |
|  39 | `NODE_TUPLE`          |
|  40 | `NODE_TYPE_TUPLE`     |
|  41 | `NODE_PATTERN_DECL`   |
|  42 | `NODE_PATTERN_NAME`   |
|  43 | `NODE_PATTERN_STRUCT` |
|  44 | `NODE_PATTERN_TUPLE`  |
|  45 | `NODE_PATTERN_ARRAY`  |
|  46 | `NODE_PATTERN_WILDCARD` |
|  47 | `NODE_MATCH`          |
|  48 | `NODE_PATTERN_LITERAL` |
|  49 | `NODE_PATTERN_VARIANT` |
|  50 | `NODE_USE`            |
|  51 | `NODE_MODULE`         |
