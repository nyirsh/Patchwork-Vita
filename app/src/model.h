// What the Patchwork app reads and writes, in plain C with no Vita calls, so tests/run.sh can test it
// on a computer: taiHEN's config.txt, the saved servers, each game's patchwork.yaml and PARAM.SFO.
#ifndef PATCHWORK_APP_MODEL_H
#define PATCHWORK_APP_MODEL_H

#include <stddef.h>

// The plugin's line in taiHEN's config.txt, and where the app puts the plugin
#define PW_PLUGIN_LINE "ur0:tai/patchwork.suprx"
#define PW_PLUGIN_NAME "patchwork.suprx"

#define PW_URL_SIZE 256
#define PW_NAME_SIZE 64
#define PW_KEY_SIZE 128
#define PW_MAX_SERVERS 32

typedef struct
{
    const char *title_id;
    const char *region;
} PwTitle;

// Every release of LittleBigPlanet PS Vita, as src/builds.c lists them
extern const PwTitle PW_TITLES[];
extern const unsigned PW_TITLE_COUNT;

// 1 when the plugin knows the functions of that release at that version (APP_VER, "01.22"), as
// src/builds.c does: a build it doesn't know, it leaves alone
int pw_build_supported(const char *title_id, const char *version);

// 1 when config lists the plugin in title's section ("*PCSF00021")
int pw_tai_listed(const char *config, const char *title_id);
// 1 when config loads rePatch, which the plugin needs to read its config from the game's folder
int pw_tai_has_repatch(const char *config);
// config with the plugin listed in title's section, adding the section when it isn't there; a newly
// allocated string (free it), or NULL when out of memory. Everything else is kept as it was
char *pw_tai_add(const char *config, const char *title_id);
// config without the plugin in title's section (every LittleBigPlanet release when title_id is NULL),
// and without a LittleBigPlanet section left empty by that; newly allocated, or NULL
char *pw_tai_remove(const char *config, const char *title_id);

typedef struct
{
    char name[PW_NAME_SIZE];
    char url[PW_URL_SIZE];
    // Where resources come from; empty for the server itself
    char resource_url[PW_URL_SIZE];
    char digest_key[PW_KEY_SIZE];
} PwServer;

typedef struct
{
    PwServer items[PW_MAX_SERVERS];
    unsigned count;
} PwServerList;

// servers.toml's text into list (emptied first): how many servers it read
unsigned pw_servers_parse(const char *text, PwServerList *list);
// list as servers.toml's text into out (size bytes): its length, or -1 when it doesn't fit
int pw_servers_format(const PwServerList *list, char *out, size_t size);
// The server whose url is url (trailing / ignored), or -1
int pw_servers_find(const PwServerList *list, const char *url);
// A server's name from its URL: its host ("lbp.example.com")
void pw_url_host(const char *url, char *out, size_t size);

typedef struct
{
    // Empty: the game is left talking to its own servers
    char server_url[PW_URL_SIZE];
    char resource_url[PW_URL_SIZE];
    char digest_key[PW_KEY_SIZE];
    char join_key[PW_KEY_SIZE];
    int enable_join_key;
} PwGameConfig;

// patchwork.yaml's text into config (zeroed first: a missing enable_join_key is off, as
// it is for the plugin)
void pw_game_parse(const char *text, PwGameConfig *config);
// config as patchwork.yaml's text: its length, or -1 when it doesn't fit
int pw_game_format(const PwGameConfig *config, char *out, size_t size);
// The game set to use server (NULL for none), keeping its join key
void pw_game_use_server(PwGameConfig *config, const PwServer *server);

// The string value of key (such as "APP_VER") in a PARAM.SFO (size bytes) into out: 0, or -1 when it
// isn't there
int pw_sfo_string(const unsigned char *sfo, size_t size, const char *key, char *out, size_t out_size);

// src into dst (size bytes), cut short when it doesn't fit, always terminated
void pw_copy(char *dst, size_t size, const char *src);

// AutoDiscover (Bunkum's /autodiscover, which Refresh serves): what a server says about itself
typedef struct
{
    char brand[PW_NAME_SIZE];
    char url[PW_URL_SIZE];
    int custom_digest; // it takes only the digest key CustomServerDigest
    int moved;         // its URL was on its own machine, moved onto the host asked
    char digest_key[PW_KEY_SIZE];
    int digest_given; // digest_key is the one it gave in digestKeys
} PwAutodiscover;

// The addresses to ask, from what the user typed (lbp.example.com, https://lbp.example.com/lbp):
// <typed>/autodiscover, then, when it has a path, <its scheme and host>/autodiscover. https:// is
// added when it has no scheme. Returns how many, at most 2
int pw_autodiscover_urls(const char *typed, char out[2][PW_URL_SIZE]);

// Reads an /autodiscover reply into found; 0 when it has a URL. A URL on the server's own machine
// (127.0.0.1, localhost: the server's external URL left at its default) is moved onto the host
// asked, asked_url, keeping its path
int pw_autodiscover_parse(const char *json, const char *asked_url, PwAutodiscover *found);

// The version a Patchwork plugin file (patchwork.suprx) was built as, from its user agent
// ("PatchworkLBPV 1.0"), into out, looking in its compressed segments too; 0 when found, -1 when
// the file has none
int pw_plugin_version(const unsigned char *plugin, size_t size, char *out, size_t out_size);

#endif
