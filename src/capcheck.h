#ifndef ZIMAN_CAPCHECK_H
#define ZIMAN_CAPCHECK_H

#include "ast.h"

/* Refuses, as a "capability" error at each call site, a program that can reach a native whose
 * class the run's policy refuses (src/capability.h) -- and, as a "type" error, one whose own code
 * can reach a native this build has no implementation of. Called at the end of `typecheck`; does
 * nothing when no policy is in force and every native the program can see is registered. See
 * capcheck.c for what it covers. */
void capability_check_module(Module *module);

#endif
