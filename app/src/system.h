#ifndef PATCHWORK_APP_SYSTEM_H
#define PATCHWORK_APP_SYSTEM_H

#include <stddef.h>

#include "model.h"

#define PW_DATA_DIR "ux0:data/Patchwork"
#define PW_SERVERS_FILE PW_DATA_DIR "/servers.toml"
#define PW_PLUGIN_PATH "ur0:tai/patchwork.suprx"
#define PW_BUNDLED_PLUGIN "app0:patchwork.suprx"

// The whole file, NUL-terminated, in a new buffer (free it): NULL when it can't be read
char *sys_read(const char *path, size_t *size);
// The file made to hold data alone, its folders made first: 0, or a negative error
int sys_write(const char *path, const void *data, size_t size);
int sys_exists(const char *path);
int sys_remove(const char *path);

typedef struct
{
    const PwTitle *title;
    // Installed in ux0:app or on the game card (gro0:app)
    int installed, on_card;
    // Its version (APP_VER), from its update when it has one
    char version[16];
    int updated;
} SysGame;

// The game's state on the Vita
void sys_game_read(const PwTitle *title, SysGame *game);
// Where its patchwork.yaml goes: ux0:rePatch/<title>/patchwork.yaml
void sys_game_config_path(const char *title_id, char *path, size_t size);

typedef enum
{
    SYS_PLUGIN_MISSING,
    SYS_PLUGIN_CURRENT,
    // Another build than the one this app carries
    SYS_PLUGIN_OTHER,
} SysPluginState;

// Whether the installed plugin is this app's version (PATCHWORK_APP_VERSION, the plugin's too); its
// version into version, or "" when it has none to read (a build from before the VERSION file)
SysPluginState sys_plugin_state(char *version, size_t size);
// This app's plugin copied to ur0:tai: 0, or a negative error
int sys_plugin_copy(void);
// The config.txt taiHEN reads (ux0:tai's when it's there, else ur0:tai's): its text (free it), or
// NULL when there's none; its path into path
char *sys_tai_read(char *path, size_t size);
// config.txt rewritten with text, the old one kept as ux0:data/Patchwork/config.txt.bak: 0, or an error
int sys_tai_write(const char *path, const char *old_text, const char *text);

// The keyboard, for text: 1 with out set to what was typed, 0 when cancelled. draw shows the screen
// under it, every frame while it's open
typedef enum
{
    SYS_KEYBOARD_TEXT,
    SYS_KEYBOARD_URL,
} SysKeyboard;
int sys_keyboard(const char *title, const char *initial, SysKeyboard kind, size_t max, char *out, size_t size,
                 void (*draw)(void));
// Whether Circle confirms (on Japanese consoles)
int sys_circle_confirms(void);
void sys_reboot(void);
// taiHEN reads config.txt again, so a change to a game's plugins applies the next time the game starts,
// with no reboot: 0, or a negative error
int sys_tai_reload(void);

// Fetches url (http or https) into out, at most size - 1 bytes, ended with a 0; 0 on a 200 reply,
// otherwise -1 with what went wrong in error. It waits for the reply, up to about 10 seconds.
// The server's certificate isn't checked: the Vita's list of authorities is too old for most
// servers' (Let's Encrypt's) certificates
int sys_http_get(const char *url, char *out, size_t size, char *error, size_t error_size);

#endif
