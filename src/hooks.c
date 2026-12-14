#include "hooks.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <taihen.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/rng.h>
#include <psp2/appmgr.h>

#include "log.h"
#include "sha256.h"
#include "builds.h"
#include "message.h"
#include "version.h"

// The game's functions Patchwork hooks, each one's slot in hooks, and in HOOK_FUNCTIONS below
enum
{
    HOOK_HTTPS_URL,
    HOOK_HTTP_URL,
    HOOK_RESOURCE_URL,
    HOOK_USER_AGENT,
    HOOK_NETWORK_ENCRYPT,
    HOOK_RESOURCE_CHECK,
    HOOK_NETWORK_PASS,
    HOOK_IS_ONLINE,
    HOOK_COUNT
};

// A placed hook: uid is above 0 while it's in place, and ref continues to the game's function
typedef struct
{
    SceUID uid;
    tai_hook_ref_t ref;
} Hook;

static Hook hooks[HOOK_COUNT];

static SceUID digest_key_injection;

// The key the game encrypts P2P packets with, and ours, from the join key
static const uint8_t ORIGINAL_NETWORK_KEY[16] = {0x38, 0x82, 0x67, 0x39, 0x3e, 0xad, 0x90, 0x42, 0x28, 0x3d, 0xef, 0x11, 0x0f, 0x2e, 0x3c, 0x89};
static uint8_t NETWORK_KEY[16];

// The longest server URL Patchwork uses: the game's own, http://lbpvita.online.scee.com:10060/
// LITTLEBIGPLANETPS3_XML. The game sprintf()s resource URLs into buffers sized for it, with no
// limit, so a URL no longer than its own is never written past them.
#define MAX_SERVER_URL_LENGTH 59
static char GAME_URL[MAX_SERVER_URL_LENGTH + 1];
// Where resources (/r/<hash>) are fetched from: server_url unless resource_url overrides it
static char RESOURCE_URL[MAX_SERVER_URL_LENGTH + 1];

static uint32_t network_encrypt(int a1, int a2, uint32_t *a3, uint32_t a4, uint8_t *networkKey, int a6)
{
    if (sceClibMemcmp(ORIGINAL_NETWORK_KEY, networkKey, 16) == 0)
    {
        return TAI_CONTINUE(uint32_t, hooks[HOOK_NETWORK_ENCRYPT].ref, a1, a2, a3, a4, NETWORK_KEY, a6);
    }
    return TAI_CONTINUE(uint32_t, hooks[HOOK_NETWORK_ENCRYPT].ref, a1, a2, a3, a4, networkKey, a6);
}

// PatchworkLBPV, the release tag the plugin is built from or its branch (see cmake/version.cmake),
// then NK ("no key") when join keys are off, as the PS3's Patchwork does: servers can tell whether
// a player's lobby is protected. add_hooks picks one, from the config.
#define USER_AGENT "PatchworkLBPV " PATCHWORK_RELEASE
static const char *user_agent = USER_AGENT;

static void user_agent_swap(int *idkDude, char *userAgent)
{
    return TAI_CONTINUE(void, hooks[HOOK_USER_AGENT].ref, idkDude, user_agent);
}

static uint32_t resource_check(int *csr, uint32_t size)
{
    // The resource's data, whose byte 32 is its type: 0xB for a script. Read in place, rather than
    // copying 64 bytes into a buffer that every thread checking a resource shared
    const unsigned char *data = csr != NULL ? (const unsigned char *)*csr : NULL;
    if (data != NULL && data[32] == 0xB)
    {
        PW_PRINTF("blocking script\n");
        return 0;
    }
    return TAI_CONTINUE(uint32_t, hooks[HOOK_RESOURCE_CHECK].ref, csr, size);
}

// Replaces both the game's get_https_url and get_http_url: the server's URL is whichever scheme
// server_url has, and the game uses it as it is
static char *getServerUrl(int arg1)
{
    return GAME_URL;
}

static bool hasNetworkPass(void)
{
    return true;
}

// hasNetworkPass bypasses the game pass check, but LBP enables Join, Invite, Dive In and Online
// Play only when the flag byte at 0x81a74d08 is set (normally only on a console that owns the pass),
// which the menus read directly.
// Hooked on IsOnline__ (the native returning the byte at 0x81a927ec), which is polled while the menus
// are open, so the flag stays set; its return value passes through unchanged. It's also polled every
// frame in the pod, on the game's main thread, which is when and where a message can be shown.
static bool enableOnlineMenus(void)
{
    *(volatile uint8_t *)0x81a74d08 = 1;
    poll_message();
    return TAI_CONTINUE(bool, hooks[HOOK_IS_ONLINE].ref);
}

// This returns the URL the game uses to fetch a specific resource
static char *getResourceUrl(char *out, char *hash)
{
    // The game formats its own resource URLs as http://<its host>/r/<hash>

    // <resource URL>/r/<hash>: never longer than the game's own, which out is sized for, since
    // RESOURCE_URL is at most MAX_SERVER_URL_LENGTH characters
    int url_length = strlen(RESOURCE_URL);
    int hash_length = strlen(hash);
    sceClibMemcpy(out, RESOURCE_URL, url_length);
    sceClibMemcpy(out + url_length, "/r/", 3);
    sceClibMemcpy(out + url_length + 3, hash, hash_length);
    out[url_length + 3 + hash_length] = '\0';

    return out;
}
// A line on the TTY
static void log_line(const char *line)
{
    PW_PRINTF("%s\n", line);
}

// One function of the game hooked at offset in its first segment (Thumb code). Nothing is hooked
// when the build has no offset for it: the game then keeps its own function.
static SceUID hook_function(Hook *hook, SceUID modid, uint32_t offset, const void *function, const char *name)
{
    char line[96];
    if (offset == 0)
    {
        sceClibSnprintf(line, sizeof(line), "Not hooking %s: no offset for this build", name);
        log_line(line);
        return 0;
    }

    hook->uid = taiHookFunctionOffset(&hook->ref, modid, 0, offset, 1, function);
    sceClibSnprintf(line, sizeof(line), "Hooked %s at 0x%06x: %08x", name, (unsigned int)offset, (unsigned int)hook->uid);
    log_line(line);
    return hook->uid;
}

// The game's digest key replaced with key, zero-filled to DIGEST_KEY_LENGTH + 1 bytes. It's among
// the game's constants, which taiHEN can write to and restores when the injection is released.
static SceUID inject_digest_key(SceUID modid, uint32_t offset, const char *key)
{
    char line[96];
    if (key == NULL)
    {
        log_line("Not patching the digest key: there's no digest_key in the config");
        return 0;
    }
    if (offset == 0)
    {
        log_line("Not patching the digest key: no offset for this build");
        return 0;
    }
    int length = strlen(key);
    if (length > DIGEST_KEY_LENGTH)
    {
        sceClibSnprintf(line, sizeof(line), "Not patching the digest key: it's %d characters, and only %d fit",
                        length, DIGEST_KEY_LENGTH);
        log_line(line);
        return 0;
    }

    char padded[DIGEST_KEY_LENGTH + 1];
    sceClibMemset(padded, 0, sizeof(padded));
    sceClibMemcpy(padded, key, length);
    SceUID uid = taiInjectData(modid, 0, offset, padded, sizeof(padded));
    sceClibSnprintf(line, sizeof(line), "Patched the digest key (%d characters) at 0x%06x: %08x",
                    length, (unsigned int)offset, (unsigned int)uid);
    log_line(line);
    return uid;
}

// What each hook replaces, and with what: the offset is one of the build's HookOffsets
static const struct
{
    size_t offset;
    const void *function;
    const char *name;
} HOOK_FUNCTIONS[HOOK_COUNT] = {
    // The game's get_https_url and get_http_url return our own URL
    [HOOK_HTTPS_URL] = {offsetof(HookOffsets, https_url), getServerUrl, "HTTPS URL"},
    [HOOK_HTTP_URL] = {offsetof(HookOffsets, http_url), getServerUrl, "HTTP URL"},
    // The game's get_resource_url formats our own resource URLs
    [HOOK_RESOURCE_URL] = {offsetof(HookOffsets, resource_url), getResourceUrl, "resource URL"},
    [HOOK_USER_AGENT] = {offsetof(HookOffsets, user_agent), user_agent_swap, "user agent"},
    // The game's XXTEA encryption uses our own key: only with join keys enabled
    [HOOK_NETWORK_ENCRYPT] = {offsetof(HookOffsets, network_encrypt), network_encrypt, "network encryption"},
    [HOOK_RESOURCE_CHECK] = {offsetof(HookOffsets, resource_check), resource_check, "resource check"},
    [HOOK_NETWORK_PASS] = {offsetof(HookOffsets, network_pass), hasNetworkPass, "network pass check"},
    // Sets the network-pass flag byte the online menus read directly, enabling Join, Invite, Dive In
    // and Online Play on a console that doesn't own the pass. Hooked on IsOnline__
    [HOOK_IS_ONLINE] = {offsetof(HookOffsets, is_online), enableOnlineMenus, "online menu enable"},
};

// The key network_encrypt uses instead of the game's: the join key's SHA-256, or random bytes when
// there's no join key, which no one else will have
static void set_network_key(const char *joinKey)
{
    if (joinKey == NULL || joinKey[0] == '\0')
    {
        PW_PRINTF("randomizing network key\n");
        sceKernelGetRandomNumber(NETWORK_KEY, sizeof(NETWORK_KEY));
        return;
    }

    unsigned char hash[32];
    SHA256_CTX sha256;
    sha256_init(&sha256);
    sha256_update(&sha256, (const unsigned char *)joinKey, strlen(joinKey));
    sha256_final(&sha256, hash);
    sceClibMemcpy(NETWORK_KEY, hash, sizeof(NETWORK_KEY));

    // Not the key itself: the TTY goes over the network, and into saved logs
    PW_PRINTF("Loaded the join key (%d characters)\n", strlen(joinKey));
}

// The same texts as the PS3's Patchwork, which has none for a password that could not be set
#define LOADED "Patchwork " PATCHWORK_RELEASE " Loaded for LBP Vita\n"

// Tells the player whether their lobby is protected or not
static void set_status_message(const PatchworkConfig *config, const HookOffsets *offsets)
{
    const char *status;
    if (!config->useJoinKey)
        status = LOADED "Lobby password is disabled";
    else if (hooks[HOOK_NETWORK_ENCRYPT].uid <= 0)
        status = LOADED "Lobby password could not be set";
    else if (config->joinKey == NULL || config->joinKey[0] == '\0')
        status = LOADED "Lobby password has been randomized";
    else
        status = LOADED "Lobby password has been set";
    set_message(offsets, status);
}

// Returns whether anything was hooked or patched: if not, the plugin can be unloaded
bool add_hooks(PatchworkConfig config)
{
    char line[128];

    tai_module_info_t info;
    info.size = sizeof(tai_module_info_t);
    if (taiGetModuleInfo(TAI_MAIN_MODULE, &info) < 0)
    {
        log_line("Couldn't read the game's module info: not hooking anything");
        return false;
    }

    char title_id[16] = {0};
    const char *title = NULL;
    if (sceAppMgrAppParamGetString(0, 12, title_id, sizeof(title_id)) >= 0)
        title = title_id;

    // Logged at every start, so a new build's NID can be read off the log and added to builds.c
    sceClibSnprintf(line, sizeof(line), "Game: %s, module %s, NID 0x%08x",
                    title ? title : "(unknown title ID)", info.name, (unsigned int)info.module_nid);
    log_line(line);

    const GameBuild *build = FindGameBuild(info.module_nid, title);
    if (build == NULL)
    {
        if (IsLbpVitaTitle(title))
            log_line("This LittleBigPlanet build isn't supported yet: not hooking anything");
        else
            log_line("Not a LittleBigPlanet PS Vita game: not hooking anything");
        return false;
    }

    sceClibSnprintf(line, sizeof(line), "Patching %s (%s)%s", build->name, title ? title : build->title_id,
                    build->module_nid == 0 ? ", matched by title ID: its NID isn't recorded yet" : "");
    log_line(line);

    int url_length = strlen(config.serverUrl);
    if (url_length > MAX_SERVER_URL_LENGTH)
    {
        sceClibSnprintf(line, sizeof(line), "server_url is %d characters, and the game only has room for %d: not patching anything",
                        url_length, MAX_SERVER_URL_LENGTH);
        log_line(line);
        return false;
    }
    sceClibMemcpy(GAME_URL, config.serverUrl, url_length + 1);

    // Resources default to the main server; resource_url points them at another host when set
    if (config.resourceUrl && (int)strlen(config.resourceUrl) <= MAX_SERVER_URL_LENGTH)
    {
        sceClibMemcpy(RESOURCE_URL, config.resourceUrl, strlen(config.resourceUrl) + 1);
    }
    else
    {
        if (config.resourceUrl)
        {
            sceClibSnprintf(line, sizeof(line), "resource_url is over the %d characters the game has room for: using server_url for resources",
                            MAX_SERVER_URL_LENGTH);
            log_line(line);
        }
        sceClibMemcpy(RESOURCE_URL, config.serverUrl, url_length + 1);
    }

    user_agent = config.useJoinKey ? USER_AGENT : USER_AGENT " NK";
    sceClibSnprintf(line, sizeof(line), "User agent: %s", user_agent);
    log_line(line);

    // Requests and responses are signed with our digest key, the server's, instead of Sony's
    digest_key_injection = inject_digest_key(info.modid, build->offsets.digest_key, config.digestKey);
    bool patched = digest_key_injection > 0;

    for (int i = 0; i < HOOK_COUNT; i++)
    {
        if (i == HOOK_NETWORK_ENCRYPT)
        {
            if (!config.useJoinKey)
            {
                log_line("Not hooking network encryption: join keys are disabled");
                continue;
            }
            set_network_key(config.joinKey);
        }

        uint32_t offset = *(const uint32_t *)((const char *)&build->offsets + HOOK_FUNCTIONS[i].offset);
        if (hook_function(&hooks[i], info.modid, offset, HOOK_FUNCTIONS[i].function, HOOK_FUNCTIONS[i].name) > 0)
            patched = true;
    }

    set_status_message(&config, &build->offsets);

    return patched;
}

void remove_hooks(void)
{
    for (int i = 0; i < HOOK_COUNT; i++)
    {
        if (hooks[i].uid > 0)
            taiHookRelease(hooks[i].uid, hooks[i].ref);
        hooks[i].uid = 0;
    }
    if (digest_key_injection > 0)
        taiInjectRelease(digest_key_injection);
    digest_key_injection = 0;
}
