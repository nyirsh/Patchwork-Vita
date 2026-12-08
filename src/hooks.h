#ifndef PATCHWORK_HOOKS_H
#define PATCHWORK_HOOKS_H

#include <stdbool.h>
#include "config.h"

// Hooks the game's functions for config's server, and patches its digest key. Returns whether
// anything was hooked or patched: if not, the plugin can be unloaded.
bool add_hooks(PatchworkConfig config);
// Puts the game's own functions and digest key back
void remove_hooks(void);

#endif
