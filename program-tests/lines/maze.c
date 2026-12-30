// Each function follows the standard calling convention, so call one with call.
// Arguments go in a0 to a7, and a result comes back in a0.
// A boolean is 1 for true and 0 for false.
// A call may change ra, t0 to t6 and a0 to a7. It keeps sp and s0 to s11.

#include <stdlib.h>
#include <string.h>

#include "interop.h"

// The return address is in the code that made the call, and interop.c finds its line.
#define CALLER __builtin_return_address(0)

// call move
__attribute__((noinline)) void move(void)
{
   exec_interop("move", CALLER, "");
}

// call turn_left
__attribute__((noinline)) void turn_left(void)
{
   exec_interop("turn_left", CALLER, "");
}

// call turn_right
__attribute__((noinline)) void turn_right(void)
{
   exec_interop("turn_right", CALLER, "");
}

// call can_move
// Returns a boolean in a0.
__attribute__((noinline)) int can_move(void)
{
   const char *reply = exec_interop("can_move", CALLER, "");
   return strcmp(reply, "true") == 0;
}

// call can_turn_left
// Returns a boolean in a0.
__attribute__((noinline)) int can_turn_left(void)
{
   const char *reply = exec_interop("can_turn_left", CALLER, "");
   return strcmp(reply, "true") == 0;
}

// call can_turn_right
// Returns a boolean in a0.
__attribute__((noinline)) int can_turn_right(void)
{
   const char *reply = exec_interop("can_turn_right", CALLER, "");
   return strcmp(reply, "true") == 0;
}
