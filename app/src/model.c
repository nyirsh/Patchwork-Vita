#include "model.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

const PwTitle PW_TITLES[] = {
    {"PCSF00021", "Europe"},
    {"PCSA00017", "North America"},
    {"PCSC00013", "Japan"},
    {"PCSD00006", "Asia"},
    {"PCSF00516", "Europe, Marvel Edition"},
    {"PCSA00549", "North America, Marvel Edition"},
};
const unsigned PW_TITLE_COUNT = sizeof(PW_TITLES) / sizeof(PW_TITLES[0]);

// The builds src/builds.c has the functions of. It recognises them by module NID, which the app can't
// read from an encrypted eboot, so the app goes by the version: every release's 01.22 update is one of
// them (dumps/: Europe, North America, Japan, Asia and the European Marvel Edition share NID
// 0x0714af6b; the North American Marvel Edition's is its rebuild, 0x91abdb4f)
int pw_build_supported(const char *title_id, const char *version)
{
    for (unsigned i = 0; i < PW_TITLE_COUNT; i++)
        if (strcmp(PW_TITLES[i].title_id, title_id) == 0)
            return strcmp(version, "01.22") == 0;
    return 0;
}

void pw_copy(char *dst, size_t size, const char *src)
{
    if (size == 0)
        return;
    size_t n = strlen(src);
    if (n >= size)
        n = size - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static int is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

typedef struct
{
    const char *text;
    // Without the spaces around it, or its line break
    size_t length;
    // The line as it was, without its line break
    const char *raw;
    size_t raw_length;
} Line;

typedef struct
{
    Line *items;
    size_t count;
    const char *newline;
} Lines;

static int split(const char *text, Lines *lines)
{
    size_t capacity = 1;
    for (const char *c = text; *c; c++)
        capacity += *c == '\n';
    lines->items = malloc(capacity * sizeof(Line));
    lines->count = 0;
    lines->newline = strstr(text, "\r\n") ? "\r\n" : "\n";
    if (!lines->items)
        return -1;
    const char *at = text;
    while (*at)
    {
        const char *end = strchr(at, '\n');
        if (!end)
            end = at + strlen(at);
        Line *line = &lines->items[lines->count++];
        line->raw = at;
        line->raw_length = (size_t)(end - at);
        if (line->raw_length && at[line->raw_length - 1] == '\r')
            line->raw_length--;
        const char *first = at, *last = end;
        while (first < last && is_space(*first))
            first++;
        while (last > first && is_space(last[-1]))
            last--;
        line->text = first;
        line->length = (size_t)(last - first);
        at = *end ? end + 1 : end;
    }
    return 0;
}

static int line_is(const Line *line, const char *text)
{
    return line->length == strlen(text) && memcmp(line->text, text, line->length) == 0;
}

static int is_header(const Line *line)
{
    return line->length && line->text[0] == '*';
}

// A line loading the plugin: its file name is patchwork.suprx, whatever the folder or case
static int is_plugin_line(const Line *line)
{
    const size_t name = strlen(PW_PLUGIN_NAME);
    if (!line->length || line->text[0] == '#' || line->text[0] == '*' || line->length < name + 1)
        return 0;
    const char *base = line->text + line->length - name;
    if (base[-1] != '/' && base[-1] != ':')
        return 0;
    for (size_t i = 0; i < name; i++)
        if (lower(base[i]) != PW_PLUGIN_NAME[i])
            return 0;
    return 1;
}

static int is_lbp_header(const Line *line)
{
    if (!is_header(line))
        return 0;
    for (unsigned i = 0; i < PW_TITLE_COUNT; i++)
        if (line->length == 10 && memcmp(line->text + 1, PW_TITLES[i].title_id, 9) == 0)
            return 1;
    return 0;
}

static int is_title_header(const Line *line, const char *title_id)
{
    return is_header(line) && line->length == strlen(title_id) + 1 && memcmp(line->text + 1, title_id, line->length - 1) == 0;
}

// The output, grown as lines go in
typedef struct
{
    char *text;
    size_t length, capacity;
    int failed;
} Out;

static void put(Out *out, const char *text, size_t length)
{
    if (out->failed)
        return;
    if (out->length + length + 1 > out->capacity)
    {
        size_t capacity = (out->length + length + 1) * 2;
        char *grown = realloc(out->text, capacity);
        if (!grown)
        {
            out->failed = 1;
            return;
        }
        out->text = grown;
        out->capacity = capacity;
    }
    memcpy(out->text + out->length, text, length);
    out->length += length;
    out->text[out->length] = '\0';
}

static void put_line(Out *out, const char *text, size_t length, const char *newline)
{
    put(out, text, length);
    put(out, newline, strlen(newline));
}

static char *finish(Out *out)
{
    if (out->failed)
    {
        free(out->text);
        return NULL;
    }
    if (!out->text)
        put(out, "", 0);
    return out->failed ? NULL : out->text;
}

int pw_tai_listed(const char *config, const char *title_id)
{
    Lines lines;
    if (split(config, &lines) < 0)
        return 0;
    int in_section = 0, listed = 0;
    for (size_t i = 0; i < lines.count && !listed; i++)
    {
        if (is_header(&lines.items[i]))
            in_section = is_title_header(&lines.items[i], title_id);
        else if (in_section && is_plugin_line(&lines.items[i]))
            listed = 1;
    }
    free(lines.items);
    return listed;
}

int pw_tai_has_repatch(const char *config)
{
    Lines lines;
    if (split(config, &lines) < 0)
        return 0;
    int found = 0;
    for (size_t i = 0; i < lines.count && !found; i++)
    {
        const Line *line = &lines.items[i];
        if (!line->length || line->text[0] == '#' || line->text[0] == '*')
            continue;
        // repatch.skprx, or reDux0's repatch_ex.skprx
        size_t base = line->length;
        while (base > 0 && line->text[base - 1] != '/' && line->text[base - 1] != ':')
            base--;
        char name[32];
        size_t n = line->length - base;
        if (n >= sizeof(name))
            continue;
        for (size_t c = 0; c < n; c++)
            name[c] = lower(line->text[base + c]);
        name[n] = '\0';
        found = strncmp(name, "repatch", 7) == 0 && n > 6 && strcmp(name + n - 6, ".skprx") == 0;
    }
    free(lines.items);
    return found;
}

char *pw_tai_add(const char *config, const char *title_id)
{
    Lines lines;
    if (split(config, &lines) < 0)
        return NULL;
    Out out = {0};
    size_t header = lines.count;
    for (size_t i = 0; i < lines.count; i++)
        if (is_title_header(&lines.items[i], title_id))
        {
            header = i;
            break;
        }
    if (header < lines.count)
    {
        size_t end = header + 1;
        int listed = 0;
        while (end < lines.count && !is_header(&lines.items[end]))
            listed |= line_is(&lines.items[end++], PW_PLUGIN_LINE);
        for (size_t i = 0; i < lines.count; i++)
        {
            // An older line for the plugin (another folder, Patchwork.suprx) gives way to this one
            if (!listed && i > header && i < end && is_plugin_line(&lines.items[i]))
                continue;
            put_line(&out, lines.items[i].raw, lines.items[i].raw_length, lines.newline);
            if (!listed && i == header)
                put_line(&out, PW_PLUGIN_LINE, strlen(PW_PLUGIN_LINE), lines.newline);
        }
    }
    else
    {
        for (size_t i = 0; i < lines.count; i++)
            put_line(&out, lines.items[i].raw, lines.items[i].raw_length, lines.newline);
        if (lines.count && lines.items[lines.count - 1].length)
            put(&out, lines.newline, strlen(lines.newline));
        put(&out, "*", 1);
        put_line(&out, title_id, strlen(title_id), lines.newline);
        put_line(&out, PW_PLUGIN_LINE, strlen(PW_PLUGIN_LINE), lines.newline);
    }
    free(lines.items);
    return finish(&out);
}

char *pw_tai_remove(const char *config, const char *title_id)
{
    Lines lines;
    if (split(config, &lines) < 0)
        return NULL;
    // Which lines stay: the plugin's go from the sections they're taken out of
    char *keep = malloc(lines.count + 1);
    if (!keep)
    {
        free(lines.items);
        return NULL;
    }
    int in_section = 0;
    for (size_t i = 0; i < lines.count; i++)
    {
        const Line *line = &lines.items[i];
        keep[i] = 1;
        if (is_header(line))
            in_section = title_id ? is_title_header(line, title_id) : is_lbp_header(line);
        else if (in_section && is_plugin_line(line))
            keep[i] = 0;
    }
    // A LittleBigPlanet section that held only the plugin goes too, with the blank lines before it
    for (size_t i = 0; i < lines.count; i++)
    {
        const Line *line = &lines.items[i];
        if (!is_lbp_header(line) || (title_id && !is_title_header(line, title_id)))
            continue;
        size_t next = i + 1;
        while (next < lines.count && (!keep[next] || !lines.items[next].length))
            next++;
        if (next < lines.count && !is_header(&lines.items[next]))
            continue;
        keep[i] = 0;
        for (size_t blank = i; blank-- > 0 && keep[blank] && !lines.items[blank].length;)
            keep[blank] = 0;
    }
    // No blank lines left at the end
    size_t last = lines.count;
    while (last > 0 && (!keep[last - 1] || !lines.items[last - 1].length))
        last--;
    Out out = {0};
    for (size_t i = 0; i < last; i++)
        if (keep[i])
            put_line(&out, lines.items[i].raw, lines.items[i].raw_length, lines.newline);
    free(keep);
    free(lines.items);
    return finish(&out);
}

// One value's text: a quoted string (with TOML's escapes), a literal one, or a bare word such as true
static void read_value(const char *at, char *out, size_t size, int *quoted)
{
    size_t n = 0;
    *quoted = 0;
    if (*at == '"' || *at == '\'')
    {
        char quote = *at++;
        *quoted = 1;
        while (*at && *at != quote && *at != '\n')
        {
            char c = *at++;
            if (quote == '"' && c == '\\' && *at)
            {
                char e = *at++;
                c = e == 'n' ? '\n' : e == 't' ? '\t'
                                  : e == 'r'   ? '\r'
                                               : e;
            }
            if (n + 1 < size)
                out[n++] = c;
        }
    }
    else
        while (*at && *at != '\n' && *at != '\r' && *at != '#' && !is_space(*at) && n + 1 < size)
            out[n++] = *at++;
    out[n] = '\0';
}

typedef void (*EachValue)(void *context, const char *section, const char *key, const char *value, int quoted);

static void each_value(const char *text, EachValue each, void *context)
{
    char section[32] = "", key[32], value[PW_URL_SIZE];
    const char *at = text;
    while (*at)
    {
        while (*at == ' ' || *at == '\t')
            at++;
        const char *end = strchr(at, '\n');
        if (!end)
            end = at + strlen(at);
        if (*at == '[')
        {
            // [patchwork], or [[server]] for each saved server
            const char *name = at;
            while (*name == '[')
                name++;
            size_t n = 0;
            while (name + n < end && name[n] != ']' && n + 1 < sizeof(section))
                n++;
            memcpy(section, name, n);
            section[n] = '\0';
            each(context, section, NULL, NULL, 0);
        }
        else if (*at != '#' && *at != '\r' && at < end)
        {
            size_t n = 0;
            while (at + n < end && at[n] != '=' && !is_space(at[n]) && n + 1 < sizeof(key))
                n++;
            memcpy(key, at, n);
            key[n] = '\0';
            const char *equals = memchr(at, '=', (size_t)(end - at));
            if (n && equals)
            {
                const char *v = equals + 1;
                while (*v == ' ' || *v == '\t')
                    v++;
                int quoted;
                read_value(v, value, sizeof(value), &quoted);
                each(context, section, key, value, quoted);
            }
        }
        at = *end ? end + 1 : end;
    }
}

// value as a TOML basic string, quotes included
static int put_string(char *out, size_t size, size_t *length, const char *key, const char *value)
{
    char quoted[PW_URL_SIZE * 2 + 3];
    size_t n = 0;
    quoted[n++] = '"';
    for (const char *c = value; *c; c++)
    {
        if (*c == '"' || *c == '\\')
            quoted[n++] = '\\';
        quoted[n++] = *c;
    }
    quoted[n++] = '"';
    quoted[n] = '\0';
    int written = snprintf(out + *length, size - *length, "%s = %s\n", key, quoted);
    if (written < 0 || (size_t)written >= size - *length)
        return -1;
    *length += (size_t)written;
    return 0;
}

static int put_text(char *out, size_t size, size_t *length, const char *text)
{
    size_t n = strlen(text);
    if (*length + n >= size)
        return -1;
    memcpy(out + *length, text, n + 1);
    *length += n;
    return 0;
}

static void server_value(void *context, const char *section, const char *key, const char *value, int quoted)
{
    PwServerList *list = context;
    (void)quoted;
    if (strcmp(section, "server") != 0)
        return;
    if (!key)
    {
        if (list->count < PW_MAX_SERVERS)
            memset(&list->items[list->count++], 0, sizeof(PwServer));
        return;
    }
    if (!list->count)
        return;
    PwServer *server = &list->items[list->count - 1];
    if (strcmp(key, "name") == 0)
        pw_copy(server->name, sizeof(server->name), value);
    else if (strcmp(key, "url") == 0)
        pw_copy(server->url, sizeof(server->url), value);
    else if (strcmp(key, "resource_url") == 0)
        pw_copy(server->resource_url, sizeof(server->resource_url), value);
    else if (strcmp(key, "digest_key") == 0)
        pw_copy(server->digest_key, sizeof(server->digest_key), value);
}

unsigned pw_servers_parse(const char *text, PwServerList *list)
{
    memset(list, 0, sizeof(*list));
    each_value(text, server_value, list);
    // One with no URL is no server
    unsigned kept = 0;
    for (unsigned i = 0; i < list->count; i++)
        if (list->items[i].url[0])
        {
            if (!list->items[i].name[0])
                pw_url_host(list->items[i].url, list->items[i].name, sizeof(list->items[i].name));
            list->items[kept++] = list->items[i];
        }
    list->count = kept;
    return kept;
}

int pw_servers_format(const PwServerList *list, char *out, size_t size)
{
    size_t length = 0;
    if (size == 0 || put_text(out, size, &length, "# The servers saved in the Patchwork app\n") < 0)
        return -1;
    for (unsigned i = 0; i < list->count; i++)
    {
        const PwServer *server = &list->items[i];
        if (put_text(out, size, &length, "\n[[server]]\n") < 0 || put_string(out, size, &length, "name", server->name) < 0 ||
            put_string(out, size, &length, "url", server->url) < 0 ||
            put_string(out, size, &length, "resource_url", server->resource_url) < 0 ||
            put_string(out, size, &length, "digest_key", server->digest_key) < 0)
            return -1;
    }
    return (int)length;
}

// The same URL, a trailing / aside
static int same_url(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    if (la && a[la - 1] == '/')
        la--;
    if (lb && b[lb - 1] == '/')
        lb--;
    return la == lb && memcmp(a, b, la) == 0;
}

int pw_servers_find(const PwServerList *list, const char *url)
{
    if (!url[0])
        return -1;
    for (unsigned i = 0; i < list->count; i++)
        if (same_url(list->items[i].url, url))
            return (int)i;
    return -1;
}

void pw_url_host(const char *url, char *out, size_t size)
{
    const char *host = strstr(url, "://");
    host = host ? host + 3 : url;
    if (size == 0)
        return;
    size_t n = 0;
    while (host[n] && host[n] != '/' && host[n] != ':' && n + 1 < size)
        n++;
    memcpy(out, host, n);
    out[n] = '\0';
    if (!n)
        pw_copy(out, size, "Server");
}

static void game_value(void *context, const char *section, const char *key, const char *value, int quoted)
{
    PwGameConfig *config = context;
    if (!key || strcmp(section, "patchwork") != 0)
        return;
    if (strcmp(key, "server_url") == 0)
        pw_copy(config->server_url, sizeof(config->server_url), value);
    else if (strcmp(key, "resource_url") == 0)
        pw_copy(config->resource_url, sizeof(config->resource_url), value);
    else if (strcmp(key, "digest_key") == 0)
        pw_copy(config->digest_key, sizeof(config->digest_key), value);
    else if (strcmp(key, "join_key") == 0)
        pw_copy(config->join_key, sizeof(config->join_key), value);
    else if (strcmp(key, "enable_join_key") == 0 && !quoted)
        config->enable_join_key = strcmp(value, "true") == 0;
}

void pw_game_parse(const char *text, PwGameConfig *config)
{
    memset(config, 0, sizeof(*config));
    each_value(text, game_value, config);
}

int pw_game_format(const PwGameConfig *config, char *out, size_t size)
{
    size_t length = 0;
    if (size == 0 || put_text(out, size, &length, "# Written by the Patchwork app\n[patchwork]\n") < 0)
        return -1;
    // With no server_url the plugin leaves the game alone; the join key is kept for next time
    if (config->server_url[0] && put_string(out, size, &length, "server_url", config->server_url) < 0)
        return -1;
    if (config->resource_url[0] && put_string(out, size, &length, "resource_url", config->resource_url) < 0)
        return -1;
    if (put_string(out, size, &length, "join_key", config->join_key) < 0)
        return -1;
    if (config->digest_key[0] && put_string(out, size, &length, "digest_key", config->digest_key) < 0)
        return -1;
    if (put_text(out, size, &length, config->enable_join_key ? "enable_join_key = true\n" : "enable_join_key = false\n") < 0)
        return -1;
    return (int)length;
}

void pw_game_use_server(PwGameConfig *config, const PwServer *server)
{
    pw_copy(config->server_url, sizeof(config->server_url), server ? server->url : "");
    pw_copy(config->resource_url, sizeof(config->resource_url), server ? server->resource_url : "");
    pw_copy(config->digest_key, sizeof(config->digest_key), server ? server->digest_key : "");
}

static unsigned u16(const unsigned char *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

static unsigned long u32(const unsigned char *p)
{
    return (unsigned long)p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}

int pw_sfo_string(const unsigned char *sfo, size_t size, const char *key, char *out, size_t out_size)
{
    if (size < 20 || memcmp(sfo, "\0PSF", 4) != 0 || out_size == 0)
        return -1;
    unsigned long keys = u32(sfo + 8), values = u32(sfo + 12), count = u32(sfo + 16);
    for (unsigned long i = 0; i < count; i++)
    {
        size_t entry = 20 + i * 16;
        if (entry + 16 > size)
            return -1;
        unsigned long key_at = keys + u16(sfo + entry), length = u32(sfo + entry + 4);
        unsigned long value_at = values + u32(sfo + entry + 12);
        if (key_at >= size || memchr(sfo + key_at, '\0', size - key_at) == NULL)
            return -1;
        if (strcmp((const char *)sfo + key_at, key) != 0)
            continue;
        // Strings only (format 0x0204, UTF-8 ending in NUL)
        if (u16(sfo + entry + 2) != 0x0204 || value_at > size || length > size - value_at)
            return -1;
        size_t n = 0;
        while (n < length && sfo[value_at + n] && n + 1 < out_size)
        {
            out[n] = (char)sfo[value_at + n];
            n++;
        }
        out[n] = '\0';
        return 0;
    }
    return -1;
}

// The version after "PatchworkLBPV " in data, into out; 0 when found
static int version_in(const unsigned char *data, size_t size, char *out, size_t out_size)
{
    static const char prefix[] = "PatchworkLBPV ";
    const size_t n = sizeof(prefix) - 1;
    for (size_t i = 0; i + n < size; i++)
    {
        if (memcmp(data + i, prefix, n) != 0)
            continue;
        // The version: up to a space or the string's end
        size_t start = i + n, end = start;
        while (end < size && data[end] > ' ' && data[end] < 0x7f && end - start < out_size - 1)
            end++;
        if (end == start)
            continue;
        memcpy(out, data + start, end - start);
        out[end - start] = '\0';
        return 0;
    }
    return -1;
}

int pw_plugin_version(const unsigned char *plugin, size_t size, char *out, size_t out_size)
{
    if (!out_size)
        return -1;
    out[0] = '\0';
    if (!plugin)
        return -1;
    if (version_in(plugin, size, out, out_size) == 0)
        return 0;
    // A plugin made by vita-make-fself is compressed, each segment a zlib stream: each place that
    // starts like one (0x78, then a byte that makes a multiple of 31 with it) is tried
    enum
    {
        SEGMENT_MAX = 1 << 20
    };
    unsigned char *inflated = NULL;
    int found = -1;
    for (size_t i = 0; i + 2 < size && found < 0; i++)
    {
        if (plugin[i] != 0x78 || ((plugin[i] << 8) | plugin[i + 1]) % 31 != 0)
            continue;
        if (!inflated && !(inflated = malloc(SEGMENT_MAX)))
            return -1;
        z_stream z;
        memset(&z, 0, sizeof(z));
        if (inflateInit(&z) != Z_OK)
            continue;
        z.next_in = (unsigned char *)plugin + i;
        z.avail_in = (unsigned)(size - i);
        z.next_out = inflated;
        z.avail_out = SEGMENT_MAX;
        int rc = inflate(&z, Z_FINISH);
        size_t out_len = SEGMENT_MAX - z.avail_out;
        inflateEnd(&z);
        if (rc == Z_STREAM_END || rc == Z_BUF_ERROR)
            found = version_in(inflated, out_len, out, out_size);
    }
    free(inflated);
    if (found < 0)
        out[0] = '\0';
    return found;
}

int pw_autodiscover_urls(const char *typed, char out[2][PW_URL_SIZE])
{
    char base[PW_URL_SIZE];
    while (*typed == ' ')
        typed++;
    if (!*typed)
        return 0;
    if (strstr(typed, "://"))
        pw_copy(base, sizeof(base), typed);
    else
        snprintf(base, sizeof(base), "https://%s", typed);
    size_t n = strlen(base);
    while (n && (base[n - 1] == '/' || base[n - 1] == ' '))
        base[--n] = '\0';
    // Typed with /autodiscover already: that's the address
    const char *suffix = "/autodiscover";
    size_t sn = strlen(suffix);
    if (n >= sn && strcmp(base + n - sn, suffix) == 0)
        base[n -= sn] = '\0';
    int count = 0;
    snprintf(out[count++], PW_URL_SIZE, "%s/autodiscover", base);
    // Its scheme and host, when there's a path after them
    const char *host = strstr(base, "://") + 3;
    const char *path = strchr(host, '/');
    if (path)
        snprintf(out[count++], PW_URL_SIZE, "%.*s/autodiscover", (int)(path - base), base);
    return count;
}

// The JSON string value of "key" at the reply's top level, unescaped, into out; 0 when found
static int json_string(const char *json, const char *key, char *out, size_t size)
{
    char quoted[64];
    snprintf(quoted, sizeof(quoted), "\"%s\"", key);
    const char *p = strstr(json, quoted);
    if (!p)
        return -1;
    p += strlen(quoted);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    if (*p++ != ':')
        return -1;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    if (*p++ != '"')
        return -1;
    size_t n = 0;
    while (*p && *p != '"')
    {
        char c = *p++;
        if (c == '\\' && *p)
        {
            char e = *p++;
            c = e == 'n' ? '\n' : e == 't' ? '\t'
                              : e == 'r'   ? '\r'
                              : e == 'b'   ? '\b'
                              : e == 'f'   ? '\f'
                                           : e;
            if (e == 'u')
            {
                // \uXXXX: kept when it's ASCII, else a ?
                unsigned v = 0;
                int i = 0;
                for (; i < 4 && isxdigit((unsigned char)p[i]); i++)
                    v = v * 16 + (unsigned)(isdigit((unsigned char)p[i]) ? p[i] - '0' : (tolower((unsigned char)p[i]) - 'a' + 10));
                p += i;
                c = v && v < 0x80 ? (char)v : '?';
            }
        }
        if (n + 1 < size)
            out[n++] = c;
    }
    if (*p != '"')
        return -1;
    out[n] = '\0';
    return 0;
}

// The part of json inside the object that "key" holds ({...}), into out; 0 when found
static int json_object(const char *json, const char *key, char *out, size_t size)
{
    char quoted[64];
    snprintf(quoted, sizeof(quoted), "\"%s\"", key);
    const char *p = strstr(json, quoted);
    if (!p)
        return -1;
    p += strlen(quoted);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ':')
        p++;
    if (*p != '{')
        return -1;
    // To its closing brace, past any in its strings
    int depth = 0, in_string = 0;
    const char *start = p;
    for (; *p; p++)
    {
        if (in_string)
        {
            if (*p == '\\' && p[1])
                p++;
            else if (*p == '"')
                in_string = 0;
        }
        else if (*p == '"')
            in_string = 1;
        else if (*p == '{')
            depth++;
        else if (*p == '}' && --depth == 0)
            break;
    }
    if (!*p)
        return -1;
    snprintf(out, size, "%.*s", (int)(p - start + 1), start);
    return 0;
}

// The JSON boolean value of "key"; -1 when it has none
static int json_bool(const char *json, const char *key)
{
    char quoted[64];
    snprintf(quoted, sizeof(quoted), "\"%s\"", key);
    const char *p = strstr(json, quoted);
    if (!p)
        return -1;
    p += strlen(quoted);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ':')
        p++;
    return strncmp(p, "true", 4) == 0 ? 1 : strncmp(p, "false", 5) == 0 ? 0
                                                                        : -1;
}

// Where the host in url starts and ends (after any user@, before the port or path)
static void url_host_span(const char *url, const char **start, const char **end)
{
    const char *h = strstr(url, "://");
    h = h ? h + 3 : url;
    const char *e = h;
    while (*e && *e != '/' && *e != '?' && *e != '#')
        e++;
    const char *at = NULL;
    for (const char *c = h; c < e; c++)
        if (*c == '@')
            at = c;
    if (at)
        h = at + 1;
    *start = h;
    *end = e;
}

int pw_autodiscover_parse(const char *json, const char *asked_url, PwAutodiscover *found)
{
    memset(found, 0, sizeof(*found));
    if (!json || json_string(json, "url", found->url, sizeof(found->url)) < 0 || !found->url[0])
        return -1;
    json_string(json, "serverBrand", found->brand, sizeof(found->brand));
    found->custom_digest = json_bool(json, "usesCustomDigestKey") == 1;
    char keys[512];
    if (json_object(json, "digestKeys", keys, sizeof(keys)) == 0 &&
        json_string(keys, "sha1", found->digest_key, sizeof(found->digest_key)) == 0 && found->digest_key[0])
        found->digest_given = 1;
    else
        pw_copy(found->digest_key, sizeof(found->digest_key), found->custom_digest ? "CustomServerDigest" : "");

    // A loopback address: the server's own idea of itself, not one a Vita can reach
    const char *hs, *he;
    url_host_span(found->url, &hs, &he);
    char host[PW_URL_SIZE];
    snprintf(host, sizeof(host), "%.*s", (int)(he - hs), hs);
    char *port = strrchr(host, ':');
    if (port && host[0] != '[')
        *port = '\0';
    int loopback = strncmp(host, "127.", 4) == 0 || strcmp(host, "localhost") == 0 ||
                   strcmp(host, "0.0.0.0") == 0 || strncmp(host, "[::1]", 5) == 0;
    if (loopback && asked_url)
    {
        // The asked address's scheme and host, then the reply's path
        const char *as, *ae;
        url_host_span(asked_url, &as, &ae);
        char moved[PW_URL_SIZE];
        snprintf(moved, sizeof(moved), "%.*s%s", (int)(ae - asked_url), asked_url, he);
        pw_copy(found->url, sizeof(found->url), moved);
        found->moved = 1;
    }
    size_t n = strlen(found->url);
    while (n && found->url[n - 1] == '/')
        found->url[--n] = '\0';
    return 0;
}
