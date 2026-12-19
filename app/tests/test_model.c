// The app's files, from app/src/model.c: taiHEN's config.txt, the saved servers, patchwork.yaml and PARAM.SFO
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "../../tests/test.h"
#include "../src/model.h"

static void check_text(char *actual, const char *expected)
{
    CHECK_STR(actual, expected);
    if (actual && strcmp(actual, expected) != 0)
        printf("---- got:\n%s---- wanted:\n%s----\n", actual, expected);
    free(actual);
}

static void test_add_new_section(void)
{
    check_text(pw_tai_add("*KERNEL\nur0:tai/repatch.skprx\n", "PCSF00021"),
               "*KERNEL\nur0:tai/repatch.skprx\n\n*PCSF00021\nur0:tai/patchwork.suprx\n");
    // No line break at the end, and Windows' line breaks kept
    check_text(pw_tai_add("*KERNEL\r\nur0:tai/repatch.skprx", "PCSA00017"),
               "*KERNEL\r\nur0:tai/repatch.skprx\r\n\r\n*PCSA00017\r\nur0:tai/patchwork.suprx\r\n");
    check_text(pw_tai_add("", "PCSF00021"), "*PCSF00021\nur0:tai/patchwork.suprx\n");
}

static void test_add_existing_section(void)
{
    // First in a section that's there, other plugins kept
    check_text(pw_tai_add("*PCSF00021\nux0:tai/other.suprx\n*KERNEL\nux0:tai/x.skprx\n", "PCSF00021"),
               "*PCSF00021\nur0:tai/patchwork.suprx\nux0:tai/other.suprx\n*KERNEL\nux0:tai/x.skprx\n");
    // Already listed: unchanged
    const char *listed = "*PCSF00021\n  ur0:tai/patchwork.suprx  \n";
    check_text(pw_tai_add(listed, "PCSF00021"), listed);
    // An older line (README's ur0:tai/Patchwork.suprx) is replaced
    check_text(pw_tai_add("*PCSF00021\nur0:tai/Patchwork.suprx\n", "PCSF00021"), "*PCSF00021\nur0:tai/patchwork.suprx\n");
}

static void test_listed(void)
{
    const char *config = "*KERNEL\nur0:tai/repatch.skprx\n*PCSF00021\n# ur0:tai/patchwork.suprx\n*PCSA00017\nur0:tai/patchwork.suprx\n";
    CHECK(!pw_tai_listed(config, "PCSF00021"));
    CHECK(pw_tai_listed(config, "PCSA00017"));
    CHECK(!pw_tai_listed(config, "PCSC00013"));
    CHECK(pw_tai_has_repatch(config));
    CHECK(pw_tai_has_repatch("*KERNEL\nux0:tai/repatch_ex.skprx\n"));
    CHECK(!pw_tai_has_repatch("*KERNEL\n# ur0:tai/repatch.skprx\n"));
}

static void test_remove(void)
{
    const char *config = "*KERNEL\nur0:tai/repatch.skprx\n\n*PCSF00021\nur0:tai/patchwork.suprx\n\n"
                         "*PCSA00017\nur0:tai/patchwork.suprx\nux0:tai/other.suprx\n";
    // One release: its section goes, as it held only the plugin, and one blank line still parts the rest
    check_text(pw_tai_remove(config, "PCSF00021"),
               "*KERNEL\nur0:tai/repatch.skprx\n\n*PCSA00017\nur0:tai/patchwork.suprx\nux0:tai/other.suprx\n");
    // Every release: the section with another plugin stays
    check_text(pw_tai_remove(config, NULL), "*KERNEL\nur0:tai/repatch.skprx\n\n*PCSA00017\nux0:tai/other.suprx\n");
    // A line in another section isn't the app's to take
    check_text(pw_tai_remove("*ALL\nur0:tai/patchwork.suprx\n", NULL), "*ALL\nur0:tai/patchwork.suprx\n");
    check_text(pw_tai_remove("*PCSF00021\r\nur0:tai/patchwork.suprx\r\n", "PCSF00021"), "");
}

static void test_servers(void)
{
    PwServerList list;
    CHECK(pw_servers_parse("# saved\n[[server]]\nname = \"Mine\"\nurl = \"https://a.example/lbp\"\n"
                           "digest_key = \"Custom\\\"Digest\"\n\n[[server]]\nurl = 'http://b.example:10061/lbp'\n"
                           "[[server]]\nname = \"no url\"\n",
                           &list) == 2);
    CHECK_STR(list.items[0].name, "Mine");
    CHECK_STR(list.items[0].digest_key, "Custom\"Digest");
    CHECK_STR(list.items[1].name, "b.example");
    CHECK(pw_servers_find(&list, "https://a.example/lbp/") == 0);
    CHECK(pw_servers_find(&list, "https://c.example/lbp") == -1);

    char text[2048];
    CHECK(pw_servers_format(&list, text, sizeof(text)) > 0);
    PwServerList again;
    CHECK(pw_servers_parse(text, &again) == 2);
    CHECK(memcmp(&list.items[0], &again.items[0], sizeof(PwServer)) == 0);
    CHECK(memcmp(&list.items[1], &again.items[1], sizeof(PwServer)) == 0);
    CHECK(pw_servers_format(&list, text, 40) == -1);
}

static void test_game(void)
{
    PwGameConfig game;
    pw_game_parse("[patchwork]\nserver_url = \"https://lbp.example/lbp\"\njoin_key = \"secret\"\n"
                  "digest_key = \"CustomServerDigest\"\nenable_join_key = false\n",
                  &game);
    CHECK_STR(game.server_url, "https://lbp.example/lbp");
    CHECK_STR(game.join_key, "secret");
    CHECK(!game.enable_join_key);

    PwServer server = {"Other", "http://other/lbp", "http://cdn/lbp", "Key"};
    pw_game_use_server(&game, &server);
    char text[1024];
    CHECK(pw_game_format(&game, text, sizeof(text)) > 0);
    CHECK_STR(text, "# Written by the Patchwork app\n[patchwork]\nserver_url = \"http://other/lbp\"\n"
                    "resource_url = \"http://cdn/lbp\"\njoin_key = \"secret\"\ndigest_key = \"Key\"\n"
                    "enable_join_key = false\n");

    // No server: the join key stays for when one is chosen again
    pw_game_use_server(&game, NULL);
    game.enable_join_key = 1;
    CHECK(pw_game_format(&game, text, sizeof(text)) > 0);
    CHECK_STR(text, "# Written by the Patchwork app\n[patchwork]\njoin_key = \"secret\"\nenable_join_key = true\n");

    // A missing enable_join_key is off, as it is for the plugin
    pw_game_parse("[patchwork]\njoin_key = \"a\\\\b\"\n", &game);
    CHECK_STR(game.join_key, "a\\b");
    CHECK(!game.enable_join_key);
}

static void test_sfo(void)
{
    // A PARAM.SFO with APP_VER = "01.22" and TITLE_ID = "PCSF00021"
    unsigned char sfo[128] = {0, 'P', 'S', 'F', 1, 1, 0, 0};
    const unsigned keys = 20 + 2 * 16, values = keys + 20;
    sfo[8] = keys, sfo[12] = values, sfo[16] = 2;
    unsigned char *e = sfo + 20;
    e[0] = 0, e[2] = 0x04, e[3] = 0x02, e[4] = 6, e[8] = 8, e[12] = 0;
    e += 16;
    e[0] = 8, e[2] = 0x04, e[3] = 0x02, e[4] = 10, e[8] = 12, e[12] = 8;
    memcpy(sfo + keys, "APP_VER\0TITLE_ID\0", 17);
    memcpy(sfo + values, "01.22\0\0\0PCSF00021\0", 18);
    char out[16];
    CHECK(pw_sfo_string(sfo, sizeof(sfo), "APP_VER", out, sizeof(out)) == 0);
    CHECK_STR(out, "01.22");
    CHECK(pw_sfo_string(sfo, sizeof(sfo), "TITLE_ID", out, sizeof(out)) == 0);
    CHECK_STR(out, "PCSF00021");
    CHECK(pw_sfo_string(sfo, sizeof(sfo), "CATEGORY", out, sizeof(out)) == -1);
    CHECK(pw_sfo_string(sfo, 10, "APP_VER", out, sizeof(out)) == -1);
    CHECK(pw_build_supported("PCSF00021", "01.22"));
    CHECK(!pw_build_supported("PCSF00021", "01.00"));
    CHECK(pw_build_supported("PCSC00013", "01.22"));
    CHECK(pw_build_supported("PCSF00516", "01.22"));
    CHECK(!pw_build_supported("PCSG00350", "01.22"));
}

static void test_plugin_version(void)
{
    char version[16];
    static const unsigned char plugin[] = "\x7f"
                                          "ELF..."
                                          "PatchworkLBPV 1.0\0"
                                          "PatchworkLBPV 1.0 NK\0";
    CHECK(pw_plugin_version(plugin, sizeof(plugin), version, sizeof(version)) == 0);
    CHECK(strcmp(version, "1.0") == 0);
    static const unsigned char branch[] = "PatchworkLBPV main\0";
    CHECK(pw_plugin_version(branch, sizeof(branch), version, sizeof(version)) == 0);
    CHECK(strcmp(version, "main") == 0);
    static const unsigned char none[] = "Patchwork without a user agent";
    CHECK(pw_plugin_version(none, sizeof(none), version, sizeof(version)) == -1);
    CHECK(version[0] == '\0');

    // Compressed, as vita-make-fself leaves it: a zlib stream after a header
    static const unsigned char segment[] = "...code...PatchworkLBPV 2.3\0PatchworkLBPV 2.3 NK\0...";
    unsigned char packed[256] = "SCE\0header";
    uLongf packed_size = sizeof(packed) - 16;
    CHECK(compress(packed + 16, &packed_size, segment, sizeof(segment)) == Z_OK);
    CHECK(pw_plugin_version(packed, 16 + packed_size, version, sizeof(version)) == 0);
    CHECK(strcmp(version, "2.3") == 0);
}

static void test_autodiscover(void)
{
    char urls[2][PW_URL_SIZE];
    CHECK(pw_autodiscover_urls("lbp.example.com", urls) == 1);
    CHECK(strcmp(urls[0], "https://lbp.example.com/autodiscover") == 0);
    CHECK(pw_autodiscover_urls("  http://lbp.example.com:10061/lbp/ ", urls) == 2);
    CHECK(strcmp(urls[0], "http://lbp.example.com:10061/lbp/autodiscover") == 0);
    CHECK(strcmp(urls[1], "http://lbp.example.com:10061/autodiscover") == 0);
    CHECK(pw_autodiscover_urls("https://lbp.example.com/autodiscover", urls) == 1);
    CHECK(strcmp(urls[0], "https://lbp.example.com/autodiscover") == 0);
    CHECK(pw_autodiscover_urls("", urls) == 0);

    PwAutodiscover found;
    // Refresh's reply
    const char *refresh = "{\"version\":3,\"serverBrand\":\"Pigna \\\"LBP\\\" (Refresh)\",\"serverDescription\":\"x\","
                          "\"url\":\"https:\\/\\/lbp.example.com\\/lbp\",\"bannerImageUrl\":null,\"usesCustomDigestKey\":true}";
    CHECK(pw_autodiscover_parse(refresh, "https://lbp.example.com/autodiscover", &found) == 0);
    CHECK(strcmp(found.brand, "Pigna \"LBP\" (Refresh)") == 0);
    CHECK(strcmp(found.url, "https://lbp.example.com/lbp") == 0);
    CHECK(found.custom_digest == 1);
    // A server that left its external URL at its own machine
    const char *local = "{ \"serverBrand\" : \"Refresh (Refresh)\", \"url\" : \"http://127.0.0.1:10061/lbp/\","
                        " \"usesCustomDigestKey\" : false }";
    CHECK(pw_autodiscover_parse(local, "https://lbp.pigna.casa/autodiscover", &found) == 0);
    CHECK(strcmp(found.url, "https://lbp.pigna.casa/lbp") == 0);
    CHECK(found.custom_digest == 0);
    CHECK(found.moved == 1);
    CHECK(strcmp(found.digest_key, "") == 0 && !found.digest_given);
    CHECK(pw_autodiscover_parse(refresh, "https://lbp.example.com/autodiscover", &found) == 0);
    CHECK(strcmp(found.digest_key, "CustomServerDigest") == 0 && !found.digest_given);
    // AutoDiscover 4: the keys themselves
    const char *v4 = "{\"version\":4,\"serverBrand\":\"B\",\"url\":\"https://b.example/lbp\",\"usesCustomDigestKey\":false,"
                     "\"digestKeys\":{\"sha1\":\"Our{Own}\\\"Key\",\"hmac\":\"Ps4Key\"},\"serverOwner\":\"me\"}";
    CHECK(pw_autodiscover_parse(v4, "https://b.example/autodiscover", &found) == 0);
    CHECK(strcmp(found.digest_key, "Our{Own}\"Key") == 0 && found.digest_given);
    // Only a PS4 key: the flag decides
    const char *hmac_only = "{\"url\":\"https://c.example/lbp\",\"usesCustomDigestKey\":true,\"digestKeys\":{\"hmac\":\"K\"}}";
    CHECK(pw_autodiscover_parse(hmac_only, "https://c.example/autodiscover", &found) == 0);
    CHECK(strcmp(found.digest_key, "CustomServerDigest") == 0 && !found.digest_given);
    CHECK(pw_autodiscover_parse("<html>503</html>", "https://x/autodiscover", &found) == -1);
    CHECK(pw_autodiscover_parse("{\"serverBrand\":\"No URL\"}", "https://x/autodiscover", &found) == -1);
}

int main(void)
{
    RUN(test_add_new_section);
    RUN(test_add_existing_section);
    RUN(test_listed);
    RUN(test_remove);
    RUN(test_servers);
    RUN(test_game);
    RUN(test_sfo);
    RUN(test_plugin_version);
    RUN(test_autodiscover);
    return test_summary("app model");
}
