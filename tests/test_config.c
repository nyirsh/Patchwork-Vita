// LoadConfig and FreeConfig, from src/config.c, reading real files through the stubs
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "test.h"
#include "stubs/stubs.h"
#include "../src/config.h"

static char dir[] = "/tmp/patchwork-test-XXXXXX";
static char path[512];

// Writes contents to a file of its own and returns its path
static const char *config_file(const char *contents)
{
    static int count;
    snprintf(path, sizeof(path), "%s/%d.yaml", dir, count++);
    FILE *file = fopen(path, "wb");
    fputs(contents, file);
    fclose(file);
    return path;
}

// Loads contents, checking that the block it takes is whole pages, and that FreeConfig frees it
static int load(const char *contents, PatchworkConfig *config)
{
    stub_reset();
    *config = (PatchworkConfig){0};
    return LoadConfig(contents ? config_file(contents) : "/nonexistent/patchwork.yaml", config);
}

static void free_config(PatchworkConfig *config)
{
    FreeConfig(config);
    CHECK(stub_blocks_allocated == 0);
    CHECK(config->serverUrl == NULL && config->memblock == -1);
}

static void test_full_config(void)
{
    PatchworkConfig config;
    int status = load("# Patchwork\n"
                      "[patchwork]\n"
                      "server_url = \"https://lbp.example.com/api/LBP_XML/\"\n"
                      "resource_url = \"https://cdn.example.com/\"\n"
                      "join_key = \"secret\"\n"
                      "digest_key = 'CustomServerDigest'\n"
                      "enable_join_key = true\n"
                      "\n"
                      "[other]\n"
                      "server_url = \"http://wrong.example.com\"\n",
                      &config);
    CHECK(status == 0);
    // The trailing / is removed
    CHECK_STR(config.serverUrl, "https://lbp.example.com/api/LBP_XML");
    CHECK_STR(config.joinKey, "secret");
    CHECK_STR(config.digestKey, "CustomServerDigest");
    // resource_url is optional, and its trailing / is removed too
    CHECK_STR(config.resourceUrl, "https://cdn.example.com");
    CHECK(config.useJoinKey);
    CHECK(config.memblock >= 0 && stub_blocks_allocated == 1);
    CHECK(stub_last_block_size == 4096);
    CHECK(strstr(stub_log, "config: loaded") != NULL);
    free_config(&config);
}

static void test_server_url_only(void)
{
    PatchworkConfig config;
    CHECK(load("[patchwork]\nserver_url = \"http://lbp.example.com\"", &config) == 0);
    CHECK_STR(config.serverUrl, "http://lbp.example.com");
    CHECK(config.joinKey == NULL && config.digestKey == NULL && config.resourceUrl == NULL && !config.useJoinKey);
    free_config(&config);

    // An empty resource_url counts as unset, so resources fall back to the main server
    CHECK(load("[patchwork]\nserver_url = \"http://lbp.example.com\"\nresource_url = \"\"\n", &config) == 0);
    CHECK(config.resourceUrl == NULL);
    free_config(&config);
}

// With no server, there's nothing to patch the game with: there's no default server
static void test_no_server_url(void)
{
    PatchworkConfig config;
    CHECK(load("[patchwork]\njoin_key = \"secret\"\n", &config) == 5);
    CHECK(config.serverUrl == NULL);
    free_config(&config);

    CHECK(load("[patchwork]\nserver_url = \"\"\n", &config) == 5);
    CHECK(config.serverUrl == NULL);
    free_config(&config);

    // In another section, it isn't Patchwork's
    CHECK(load("[other]\nserver_url = \"http://lbp.example.com\"\n", &config) == 5);
    free_config(&config);
}

static void test_missing_file(void)
{
    PatchworkConfig config;
    CHECK(load(NULL, &config) == 1);
    CHECK(config.serverUrl == NULL);
    CHECK(stub_blocks_allocated == 0);
    CHECK(strstr(stub_log, "can't open") != NULL);
    free_config(&config);
}

static void test_empty_or_huge_file(void)
{
    PatchworkConfig config;
    CHECK(load("", &config) == 2);
    CHECK(stub_blocks_allocated == 0);
    free_config(&config);

    size_t size = 64 * 1024 + 1;
    char *huge = malloc(size + 1);
    memset(huge, '\n', size);
    huge[size] = '\0';
    CHECK(load(huge, &config) == 2);
    CHECK(stub_blocks_allocated == 0);
    free_config(&config);
    free(huge);
}

// The parser keeps string values in the buffer with no length cap; only bad syntax is refused
static void test_value_lengths(void)
{
    char text[512];
    char value[200];
    PatchworkConfig config;

    memset(value, 'a', sizeof(value) - 1);
    value[sizeof(value) - 1] = '\0';
    snprintf(text, sizeof(text), "[patchwork]\nserver_url = \"http://lbp.example.com\"\njoin_key = \"%s\"\n", value);
    CHECK(load(text, &config) == 0);
    CHECK_STR(config.joinKey, value);
    free_config(&config);

    // An unterminated string, to the end of the file, is a parse error
    snprintf(text, sizeof(text), "[patchwork]\nserver_url = \"%s", value);
    CHECK(load(text, &config) == 4);
    CHECK(config.serverUrl == NULL);
    CHECK(stub_blocks_allocated == 0);
    free_config(&config);
}

// The whole file is held in one block: a long file takes a bigger, still page-aligned block
static void test_many_lines(void)
{
    size_t lines = 4000; // 2 bytes each: over 4 KB of text, so the block is more than one page
    char *text = malloc(lines * 2 + 128);
    strcpy(text, "[patchwork]\n");
    for (size_t i = 0; i < lines; i++)
        strcat(text, "#\n");
    strcat(text, "server_url = \"http://lbp.example.com\"\n");

    PatchworkConfig config;
    CHECK(load(text, &config) == 0);
    CHECK_STR(config.serverUrl, "http://lbp.example.com");
    CHECK(stub_last_block_size > 4096 && stub_last_block_size % 4096 == 0);
    free_config(&config);
    free(text);
}

int main(void)
{
    if (mkdtemp(dir) == NULL)
    {
        perror("mkdtemp");
        return 1;
    }

    RUN(test_full_config);
    RUN(test_server_url_only);
    RUN(test_no_server_url);
    RUN(test_missing_file);
    RUN(test_empty_or_huge_file);
    RUN(test_value_lengths);
    RUN(test_many_lines);

    char command[600];
    snprintf(command, sizeof(command), "rm -rf '%s'", dir);
    system(command);
    return test_summary("config");
}
