#ifndef kirby_definite_assignment_h
#define kirby_definite_assignment_h

#include <stdbool.h>

#include "ast.h"

// Definite assignment analysis: every read of a variable must come after an
// assignment on every path that reaches it.
//
// The analysis keeps its state between top level statements, so one value of
// this type covers a whole program, or a whole REPL session.
typedef struct DefiniteAssignmentPass DefiniteAssignmentPass;

DefiniteAssignmentPass *daaCreate(void);
void daaDestroy(DefiniteAssignmentPass *daa);

// Starts a program. Top level variables declared without a value are
// unassigned from here on, also for functions written above them.
void daaBeginProgram(DefiniteAssignmentPass *daa, AstNode **program, int count);

// Checks one top level statement or declaration, in program order
void daaCheckTopLevel(DefiniteAssignmentPass *daa, AstNode *node);

// Ends a program. A rejected program leaves no trace in the state.
void daaEndProgram(DefiniteAssignmentPass *daa, bool accepted);

#endif
