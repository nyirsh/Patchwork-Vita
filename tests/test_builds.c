// FindGameBuild and IsLbpVitaTitle, from src/builds.c
#include "test.h"
#include "../src/builds.h"

#define LBPV_0122_NID 0x0714af6b
#define LBPV_0122_MARVEL_NID 0x91abdb4f

static void test_known_builds(void)
{
    const GameBuild *build = FindGameBuild(LBPV_0122_NID, "PCSA00017");
    CHECK(build != NULL && build->module_nid == LBPV_0122_NID);
    // The NID alone is enough: the title ID may not be readable
    CHECK(FindGameBuild(LBPV_0122_NID, NULL) == build);
    // Europe's 01.22 is the same build as North America's
    CHECK(FindGameBuild(LBPV_0122_NID, "PCSF00021") == build);

    const GameBuild *marvel = FindGameBuild(LBPV_0122_MARVEL_NID, "PCSA00549");
    CHECK(marvel != NULL && marvel != build && marvel->module_nid == LBPV_0122_MARVEL_NID);
}

// An update changes the NID, and the functions' offsets with it: the title ID alone isn't enough
// for a build whose NID is recorded
static void test_unknown_builds(void)
{
    CHECK(FindGameBuild(0x12345678, "PCSA00017") == NULL);
    CHECK(FindGameBuild(0x12345678, NULL) == NULL);
    CHECK(FindGameBuild(0, NULL) == NULL);
    CHECK(FindGameBuild(0, "PCSA00017") == NULL);
}

// Every build has every offset, inside the eboot's first segment
static void test_offsets(void)
{
    const uint32_t nids[] = {LBPV_0122_NID, LBPV_0122_MARVEL_NID};
    for (size_t i = 0; i < sizeof(nids) / sizeof(nids[0]); i++)
    {
        const GameBuild *build = FindGameBuild(nids[i], NULL);
        CHECK(build != NULL);
        if (build == NULL)
            continue;
        CHECK(build->name != NULL && build->title_id != NULL);
        CHECK(IsLbpVitaTitle(build->title_id));

        const HookOffsets *o = &build->offsets;
        const uint32_t offsets[] = {o->https_url, o->http_url, o->resource_url, o->user_agent,
                                    o->network_encrypt, o->resource_check, o->network_pass, o->is_online,
                                    o->digest_key, o->queue_message, o->translate, o->ptr_message_queue};
        for (size_t j = 0; j < sizeof(offsets) / sizeof(offsets[0]); j++)
        {
            CHECK(offsets[j] != 0);
            CHECK(offsets[j] < 0x1000000);
        }
    }
}

static void test_titles(void)
{
    const char *titles[] = {"PCSC00013", "PCSA00017", "PCSD00006", "PCSF00021", "PCSF00516", "PCSA00549"};
    for (size_t i = 0; i < sizeof(titles) / sizeof(titles[0]); i++)
        CHECK(IsLbpVitaTitle(titles[i]));

    CHECK(!IsLbpVitaTitle(NULL));
    CHECK(!IsLbpVitaTitle(""));
    CHECK(!IsLbpVitaTitle("PCSA00018"));
    CHECK(!IsLbpVitaTitle("PCSA0001"));
    CHECK(!IsLbpVitaTitle("pcsa00017"));
}

int main(void)
{
    RUN(test_known_builds);
    RUN(test_unknown_builds);
    RUN(test_offsets);
    RUN(test_titles);
    return test_summary("builds");
}
