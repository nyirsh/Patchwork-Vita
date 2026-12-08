#include "hooks.h"

#include <alloca.h>
#include <stdbool.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/rng.h>
#include <psp2/appmgr.h>

#include "clib.h"
#include "sha256.h"
#include "builds.h"

static SceUID https_hook;
static tai_hook_ref_t https_ref;

static SceUID http_hook;
static tai_hook_ref_t http_ref;

static SceUID resource_hook;
static tai_hook_ref_t resource_ref;

static SceUID user_agent_hook;
static tai_hook_ref_t user_agent_ref;

static SceUID network_encrypt_hook;
static tai_hook_ref_t network_encrypt_ref;

static SceUID resource_check_hook;
static tai_hook_ref_t resource_check_ref;

static SceUID network_pass_hook;
static tai_hook_ref_t network_pass_ref;

static SceUID digest_key_injection;

// The key the game encrypts P2P packets with, and ours, from the join key
static const uint8_t ORIGINAL_NETWORK_KEY[16] = {0x38, 0x82, 0x67, 0x39, 0x3e, 0xad, 0x90, 0x42, 0x28, 0x3d, 0xef, 0x11, 0x0f, 0x2e, 0x3c, 0x89};
static uint8_t NETWORK_KEY[16];

// The longest server URL Patchwork uses: the game's own, http://lbpvita.online.scee.com:10060/
// LITTLEBIGPLANETPS3_XML. The game sprintf()s resource URLs into buffers sized for it, with no
// limit, so a URL no longer than its own is never written past them.
#define MAX_SERVER_URL_LENGTH 59
static char GAME_URL[MAX_SERVER_URL_LENGTH + 1];

uint32_t network_encrypt(int a1, int a2, uint32_t *a3, uint32_t a4, uint8_t *networkKey, int a6)
{
    if (sceClibMemcmp(ORIGINAL_NETWORK_KEY, networkKey, 16) == 0)
    {
        return TAI_CONTINUE(uint32_t, network_encrypt_ref, a1, a2, a3, a4, NETWORK_KEY, a6);
    }
    return TAI_CONTINUE(uint32_t, network_encrypt_ref, a1, a2, a3, a4, networkKey, a6);
}

const char *PATCHWORK_USER_AGENT = "PatchworkLBPV 1.0";

void user_agent_swap(int *idkDude, char *userAgent)
{
    return TAI_CONTINUE(void, user_agent_ref, idkDude, PATCHWORK_USER_AGENT);
}

uint32_t resource_check(int *csr, uint32_t size)
{
    // The resource's data, whose byte 32 is its type: 0xB for a script. Read in place, rather than
    // copying 64 bytes into a buffer that every thread checking a resource shared
    const unsigned char *data = csr != NULL ? (const unsigned char *)*csr : NULL;
    if (data != NULL && data[32] == 0xB)
    {
        PW_PRINTF("blocking script\n");
        return 0;
    }
    return TAI_CONTINUE(uint32_t, resource_check_ref, csr, size);
}

// This is the HTTPS url the game uses, its fine if its not actually HTTPS
char *getHttpsUrl(int arg1)
{
    return GAME_URL;
}

// This is the HTTP url the game uses, its fine if its not actually HTTP
char *getHttpUrl(int arg1)
{
    return GAME_URL;
}

bool hasNetworkPass()
{
    return true;
}

// This returns the URL the game uses to fetch a specific resource
char *getResourceUrl(char *out, char *hash)
{
    // http://%s/r/%s

    // TODO: allow resource URL to be set to a different server

    // <server URL>/r/<hash>: never longer than the game's own http://<its host>/r/<hash>, which out
    // is sized for, since GAME_URL is at most MAX_SERVER_URL_LENGTH characters
    int url_length = strlen(GAME_URL);
    int hash_length = strlen(hash);
    sceClibMemcpy(out, GAME_URL, url_length);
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
static SceUID hook_function(tai_hook_ref_t *ref, SceUID modid, uint32_t offset, const void *function, const char *name)
{
    char line[96];
    if (offset == 0)
    {
        sceClibSnprintf(line, sizeof(line), "Not hooking %s: no offset for this build", name);
        log_line(line);
        return 0;
    }

    SceUID uid = taiHookFunctionOffset(ref, modid, 0, offset, 1, function);
    sceClibSnprintf(line, sizeof(line), "Hooked %s at 0x%06x: %08x", name, (unsigned int)offset, (unsigned int)uid);
    log_line(line);
    return uid;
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

static void release_hook(SceUID *uid, tai_hook_ref_t ref)
{
    if (*uid > 0)
        taiHookRelease(*uid, ref);
    *uid = 0;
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

    // Check if join key is set, randomize if not
    if (config.joinKey == NULL || config.joinKey[0] == '\0')
    {
        PW_PRINTF("randomizing network key\n");

        // definitely random, don't worry about it
        unsigned int *randbuf = alloca(64);
        sceKernelGetRandomNumber(randbuf, 64);
        sceClibMemcpy(NETWORK_KEY, randbuf, 16);
    }
    else
    {
        // SHA256 the password
        unsigned char *outbuf = alloca(32);
        SHA256_CTX *sha256 = alloca(sizeof(SHA256_CTX));
        sha256_init(sha256);
        // All of it, as the PS3's Patchwork hashes it: 16 bytes was too short for longer keys, and
        // read past the end of shorter ones
        sha256_update(sha256, (unsigned char *)config.joinKey, strlen(config.joinKey));
        sha256_final(sha256, outbuf);
        sceClibMemcpy(NETWORK_KEY, outbuf, 16);

        // Not the key itself: the TTY goes over the network, and into saved logs
        PW_PRINTF("Loaded the join key (%d characters)\n", strlen(config.joinKey));
    }

    const HookOffsets *offsets = &build->offsets;

    // The game's get_https_url and get_http_url return our own URL
    https_hook = hook_function(&https_ref, info.modid, offsets->https_url, getHttpsUrl, "HTTPS URL");
    http_hook = hook_function(&http_ref, info.modid, offsets->http_url, getHttpUrl, "HTTP URL");
    // The game's get_resource_url formats our own resource URLs
    resource_hook = hook_function(&resource_ref, info.modid, offsets->resource_url, getResourceUrl, "resource URL");
    user_agent_hook = hook_function(&user_agent_ref, info.modid, offsets->user_agent, user_agent_swap, "user agent");
    // Requests and responses are signed with our digest key, the server's, instead of Sony's
    digest_key_injection = inject_digest_key(info.modid, offsets->digest_key, config.digestKey);

    if (config.useJoinKey)
    {
        // The game's XXTEA encryption uses our own key
        network_encrypt_hook = hook_function(&network_encrypt_ref, info.modid, offsets->network_encrypt, network_encrypt, "network encryption");
    }
    else
    {
        log_line("Not hooking network encryption: join keys are disabled");
    }

    resource_check_hook = hook_function(&resource_check_ref, info.modid, offsets->resource_check, resource_check, "resource check");
    network_pass_hook = hook_function(&network_pass_ref, info.modid, offsets->network_pass, hasNetworkPass, "network pass check");

    return https_hook > 0 || http_hook > 0 || resource_hook > 0 || user_agent_hook > 0 || digest_key_injection > 0 ||
           network_encrypt_hook > 0 || resource_check_hook > 0 || network_pass_hook > 0;
}

void remove_hooks()
{
    release_hook(&https_hook, https_ref);
    release_hook(&http_hook, http_ref);
    release_hook(&resource_hook, resource_ref);
    release_hook(&user_agent_hook, user_agent_ref);
    release_hook(&network_encrypt_hook, network_encrypt_ref);
    release_hook(&resource_check_hook, resource_check_ref);
    release_hook(&network_pass_hook, network_pass_ref);
    if (digest_key_injection > 0)
        taiInjectRelease(digest_key_injection);
    digest_key_injection = 0;
}
