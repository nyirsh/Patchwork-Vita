#include "builds.h"

#include <stddef.h>
#include <psp2/kernel/clib.h>

// Every release of LittleBigPlanet PS Vita
static const char *const LBP_VITA_TITLES[] = {
    "PCSC00013", // Japan
    "PCSA00017", // North America
    "PCSD00006", // Asia
    "PCSF00021", // Europe
    "PCSF00516", // Europe, Marvel Super Hero Edition
    "PCSA00549", // North America, Marvel Super Hero Edition
};

// The builds Patchwork knows the functions of. To add one, dump its decrypted eboot.bin (the
// update's, from ux0:patch, when there is one), find the same functions and the digest key, next to "X-Digest-A") as in a known build, and fill in its module NID,
// which the plugin logs at every start.
// Version 01.22's functions, the same in both of its builds
#define LBPV_0122_OFFSETS {      \
    .https_url = 0x163a7e,       \
    .http_url = 0x163994,        \
    .resource_url = 0x163914,    \
    .user_agent = 0x0127dc,      \
    .network_encrypt = 0x00ce44, \
    .resource_check = 0x1b2086,  \
    .network_pass = 0x24660c,    \
    .is_online = 0x4278a4,       \
    .digest_key = 0x7c5ee0,      \
    .queue_message = 0x065172,   \
    .translate = 0x426d84,       \
    .ptr_message_queue = 0x87bb6c, \
}

static const GameBuild GAME_BUILDS[] = {
    {
        // Version 01.22's eboot.bin is the same in Europe (PCSF00021) and North America
        // (PCSA00017), byte for byte: both are this build. Its module is named LBP2_Final.
        .title_id = "PCSF00021",
        .name = "LittleBigPlanet PS Vita 01.22",
        .module_nid = 0x0714af6b,
        .offsets = LBPV_0122_OFFSETS,
    },
    {
        // The North American Marvel Super Hero Edition's 01.22 is a rebuild of the same code: it
        // differs from the build above only in its NID and its build number (33355 for 33354)
        .title_id = "PCSA00549",
        .name = "LittleBigPlanet PS Vita 01.22 (build 33355)",
        .module_nid = 0x91abdb4f,
        .offsets = LBPV_0122_OFFSETS,
    },
};

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

const GameBuild *FindGameBuild(uint32_t module_nid, const char *title_id)
{
    // A build whose NID is known is recognised by it alone: an update changes the NID, and the
    // offsets with it
    for (size_t i = 0; i < COUNT(GAME_BUILDS); i++)
    {
        if (GAME_BUILDS[i].module_nid != 0 && GAME_BUILDS[i].module_nid == module_nid)
            return &GAME_BUILDS[i];
    }

    if (title_id == NULL)
        return NULL;

    for (size_t i = 0; i < COUNT(GAME_BUILDS); i++)
    {
        if (GAME_BUILDS[i].module_nid == 0 && sceClibStrcmp(GAME_BUILDS[i].title_id, title_id) == 0)
            return &GAME_BUILDS[i];
    }

    return NULL;
}

int IsLbpVitaTitle(const char *title_id)
{
    if (title_id == NULL)
        return 0;

    for (size_t i = 0; i < COUNT(LBP_VITA_TITLES); i++)
    {
        if (sceClibStrcmp(LBP_VITA_TITLES[i], title_id) == 0)
            return 1;
    }

    return 0;
}
