#ifndef ZIMAN_CAPCHECK_H
#define ZIMAN_CAPCHECK_H

#include "ast.h"

/* Refuses, as a "capability" error at each call site, a program that can reach a native whose
 * class the run's policy refuses (src/capability.h). Called at the end of `typecheck`; does
 * nothing when no policy is in force. See capcheck.c for what it covers. */
void capability_check_module(Module *module);

#endif
