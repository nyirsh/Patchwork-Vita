#ifndef PATCHWORK_MESSAGE_H
#define PATCHWORK_MESSAGE_H

#include "builds.h"

// Sets a ASCII message to show once as one of the game's own notifications.
void set_message(const HookOffsets *offsets, const char *text);
// Shows the message when the game is ready for it. To be called often, from the game's main thread.
void poll_message(void);

#endif
