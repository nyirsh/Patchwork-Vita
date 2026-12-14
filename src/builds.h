#ifndef PATCHWORK_BUILDS_H
#define PATCHWORK_BUILDS_H

#include <stdint.h>

// Where each hooked function, and the digest key, is in one build of LittleBigPlanet PS Vita's
// eboot.bin, as offsets into its first segment (Thumb code and constants). 0 means it hasn't been
// found in that build yet, and it isn't patched.
typedef struct
{
    uint32_t https_url;       // returns the HTTPS server URL
    uint32_t http_url;        // returns the HTTP server URL
    uint32_t resource_url;    // formats http://%s/r/%s for a resource hash
    uint32_t user_agent;      // sets up a request with the game's user agent
    uint32_t network_encrypt; // XXTEA-encrypts P2P packets with the network key
    uint32_t resource_check;  // accepts or refuses a resource received over P2P
    uint32_t network_pass;    // whether the player has the online pass
    uint32_t is_online;       // IsOnline__ (returns the online-state byte at 0x81a927ec): a reliable,
                              // menu-polled call site, hooked to set the network-pass flag the online
                              // menus read directly so Join/Invite/Dive In/Online Play enable
    uint32_t digest_key;      // the digest key, a string hashed last into every request's and
                              // response's digest: DIGEST_KEY_LENGTH characters and a 0
    // Not hooked, just used to show a message (src/message.c)
    uint32_t queue_message;     // queues a message for the player
    uint32_t translate;         // returns the translation of an in-game string, given its key
    uint32_t ptr_message_queue; // the game's variable that points to its message queue
} HookOffsets;

// The longest digest key that fits where the game's is.
// The game measures it with strlen, so a shorter one works.
#define DIGEST_KEY_LENGTH 18

typedef struct
{
    const char *title_id;
    const char *name;
    // The eboot's module NID (tai_module_info_t.module_nid), unique to each build, updates
    // included. 0 while it isn't known: the build is then recognised by its title ID alone.
    uint32_t module_nid;
    HookOffsets offsets;
} GameBuild;

// The build running as module_nid under title_id, or NULL when it isn't one we have offsets for.
// title_id may be NULL when it couldn't be read.
const GameBuild *FindGameBuild(uint32_t module_nid, const char *title_id);

// Whether title_id is one of LittleBigPlanet PS Vita's releases, supported or not.
int IsLbpVitaTitle(const char *title_id);

#endif // PATCHWORK_BUILDS_H
