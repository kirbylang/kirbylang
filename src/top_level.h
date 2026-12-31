#ifndef kirby_top_level_h
#define kirby_top_level_h

#include <stdbool.h>

#include "ast.h"

/**
 * Checks the top level of a file: it may hold only declarations, and the
 * initializer of each `let` and `var` must be a comptime value. An entry file
 * also needs `fun main(): unit`. Reports every problem on stderr.
 *
 * Returns false if any error was reported.
 */
bool topLevelCheck(AstNode **ast, int count, bool isEntryFile);

/**
 * Reports each operator that calls a trait method in the value of a top-level
 * `let` or `var`, so that loading a file runs none of its code. Call it after
 * topLevelCheck() and the type checker, which finds the methods, both accepted
 * the file.
 */
bool topLevelCheckOperators(AstNode **ast, int count);

#endif
