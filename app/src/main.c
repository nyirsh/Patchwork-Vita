// The Patchwork app: installs the plugin for each LittleBigPlanet PS Vita release on the console,
// keeps a list of servers, and sets which server each release connects to and its join key.
//
// What the app changes:
//   - taiHEN's config.txt: the plugin listed in the section of each release with a server; taiHEN is
//     told to read it again, so it applies the next time the game starts. The old one is kept as
//     ux0:data/Patchwork/config.txt.bak
//   - ur0:tai/patchwork.suprx: the plugin this app carries
//   - ux0:rePatch/<title>/patchwork.yaml: each release's server and join key, which the plugin reads
//     when the game starts (as app0:patchwork.yaml, through rePatch)
//   - ux0:data/Patchwork/servers.toml: the saved servers
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/rng.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "model.h"
#include "system.h"
#include "ui.h"

#define MAX_ITEMS 40

typedef struct
{
    SysGame sys;
    PwGameConfig config;
    // Its patchwork.yaml is there
    int has_config;
    // config.txt lists the plugin for it
    int listed;
} Game;

static Game games[8];
// The releases shown: on the Vita, or set up for
static unsigned shown[8], shown_count;
static PwServerList servers;
static char tai_path[64];
static char *tai_text;
static int has_repatch;
static SysPluginState plugin_state;
// The installed plugin's version, "" when it has none to read
static char plugin_version[32];
// config.txt changed and taiHEN couldn't read it again: it will at the next boot
static int reboot_needed;

static void load_tai(void)
{
    free(tai_text);
    tai_text = sys_tai_read(tai_path, sizeof(tai_path));
    has_repatch = tai_text && pw_tai_has_repatch(tai_text);
}

static void save_servers(void)
{
    static char text[PW_MAX_SERVERS * 900 + 64];
    int length = pw_servers_format(&servers, text, sizeof(text));
    if (length > 0)
        sys_write(PW_SERVERS_FILE, text, (size_t)length);
}

static int save_game(Game *game)
{
    char path[96], text[1200];
    sys_game_config_path(game->sys.title->title_id, path, sizeof(path));
    int length = pw_game_format(&game->config, text, sizeof(text));
    if (length < 0 || sys_write(path, text, (size_t)length) < 0)
        return -1;
    game->has_config = 1;
    return 0;
}

static void load(void)
{
    load_tai();
    plugin_state = sys_plugin_state(plugin_version, sizeof(plugin_version));

    char *text = sys_read(PW_SERVERS_FILE, NULL);
    if (text)
        pw_servers_parse(text, &servers);
    else
        memset(&servers, 0, sizeof(servers));
    free(text);
    unsigned saved = servers.count;

    shown_count = 0;
    for (unsigned i = 0; i < PW_TITLE_COUNT; i++)
    {
        Game *game = &games[i];
        memset(game, 0, sizeof(*game));
        sys_game_read(&PW_TITLES[i], &game->sys);
        char path[96];
        sys_game_config_path(PW_TITLES[i].title_id, path, sizeof(path));
        char *yaml = sys_read(path, NULL);
        if (yaml)
        {
            pw_game_parse(yaml, &game->config);
            game->has_config = 1;
            free(yaml);
        }
        else
            // A new game's lobby is protected: with no join key, by a random one no one else has
            game->config.enable_join_key = 1;
        game->listed = tai_text && pw_tai_listed(tai_text, PW_TITLES[i].title_id);
        if (game->sys.installed || game->listed || game->has_config)
            shown[shown_count++] = i;

        // A server a game uses that isn't saved yet (set up with tools/vita.py) is added to the list
        const char *url = game->config.server_url;
        if (url[0] && pw_servers_find(&servers, url) < 0 && servers.count < PW_MAX_SERVERS)
        {
            PwServer *server = &servers.items[servers.count++];
            memset(server, 0, sizeof(*server));
            pw_url_host(url, server->name, sizeof(server->name));
            pw_copy(server->url, sizeof(server->url), url);
            pw_copy(server->resource_url, sizeof(server->resource_url), game->config.resource_url);
            pw_copy(server->digest_key, sizeof(server->digest_key), game->config.digest_key);
        }
        // A server counts only while taiHEN loads the plugin for the game: with no plugin line, the
        // game runs without Patchwork, so it shows as having none (choosing one lists the plugin)
        if (!game->listed)
            pw_game_use_server(&game->config, NULL);
    }
    if (servers.count != saved)
        save_servers();
}

static unsigned listed_count(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < PW_TITLE_COUNT; i++)
        n += games[i].listed;
    return n;
}

typedef void (*Action)(void);

static struct
{
    int open;
    char title[96], text[1024];
    // Set for a question: what Confirm does
    Action confirm;
    // Shown while the app waits for something, with no buttons
    int waiting;
} popup;

static void tell(const char *title, const char *text)
{
    popup.open = 1;
    popup.waiting = 0;
    popup.confirm = NULL;
    pw_copy(popup.title, sizeof(popup.title), title);
    pw_copy(popup.text, sizeof(popup.text), text);
}

static void ask(const char *title, const char *text, Action confirm)
{
    tell(title, text);
    popup.confirm = confirm;
}

static int change_tai(char *changed)
{
    if (!changed)
    {
        tell("Out of memory", "taiHEN's config.txt was left as it was.");
        return -1;
    }
    if (strcmp(changed, tai_text) != 0)
    {
        if (sys_tai_write(tai_path, tai_text, changed) < 0)
        {
            free(changed);
            tell("Couldn't write config.txt", "taiHEN's config.txt was left as it was.");
            return -1;
        }
        if (sys_tai_reload() < 0)
            reboot_needed = 1;
    }
    free(tai_text);
    tai_text = changed;
    for (unsigned i = 0; i < PW_TITLE_COUNT; i++)
        games[i].listed = pw_tai_listed(tai_text, PW_TITLES[i].title_id);
    return 0;
}

static void set_plugin(Game *game, int on)
{
    if (!tai_text)
    {
        tell("taiHEN isn't set up", "There's no config.txt in ux0:tai or ur0:tai: install HENkaku with taiHEN first.");
        return;
    }
    if (on)
    {
        if (plugin_state != SYS_PLUGIN_CURRENT)
        {
            if (sys_plugin_copy() < 0)
            {
                tell("Couldn't install the plugin", "ur0:tai/patchwork.suprx couldn't be written.");
                return;
            }
            plugin_state = SYS_PLUGIN_CURRENT;
            pw_copy(plugin_version, sizeof(plugin_version), PATCHWORK_APP_VERSION);
        }
        if (change_tai(pw_tai_add(tai_text, game->sys.title->title_id)) < 0)
            return;
        // The plugin does nothing without its config: write one, even with no server chosen yet
        if (!game->has_config)
            save_game(game);
    }
    else
    {
        if (change_tai(pw_tai_remove(tai_text, game->sys.title->title_id)) < 0)
            return;
        // The last game that used it: the plugin file goes too
        if (listed_count() == 0 && plugin_state != SYS_PLUGIN_MISSING)
        {
            sys_remove(PW_PLUGIN_PATH);
            plugin_state = SYS_PLUGIN_MISSING;
        }
    }
}

static void update_plugin(void)
{
    if (sys_plugin_copy() < 0)
    {
        tell("Couldn't update the plugin", "ur0:tai/patchwork.suprx couldn't be written.");
        return;
    }
    plugin_state = SYS_PLUGIN_CURRENT;
    pw_copy(plugin_version, sizeof(plugin_version), PATCHWORK_APP_VERSION);
    tell("Plugin updated", "The games load it the next time they start.");
}

typedef enum
{
    SCREEN_HOME,
    SCREEN_GAME,
    SCREEN_SERVERS,
    SCREEN_SERVER,
} Screen;

static Screen screen = SCREEN_HOME;
static unsigned selected[4];
static Game *current_game;
// The game's settings as changed on its screen, which START applies
static PwGameConfig draft;
// The password typed for it, kept while the lobby password is Off or Random so On brings it back
static char draft_key[PW_KEY_SIZE];

typedef enum
{
    LOBBY_OFF,
    LOBBY_RANDOM,
    LOBBY_ON,
} LobbyMode;

// Chosen on the screen: On with no password yet is still On there, though the file can't tell it from
// Random
static LobbyMode draft_mode;

static LobbyMode lobby_mode(void)
{
    return draft_mode;
}

// Off keeps the key in the file (the plugin doesn't use it then); Random has none
static void set_lobby_mode(LobbyMode mode)
{
    draft_mode = mode;
    draft.enable_join_key = mode != LOBBY_OFF;
    pw_copy(draft.join_key, sizeof(draft.join_key), mode == LOBBY_RANDOM ? "" : draft_key);
}
// The server being edited, and which one it is in the list (-1 for a new one)
static PwServer editing;
static int editing_index;

// The server on its screen differs from the saved one
static int server_changed(void)
{
    if (editing_index < 0)
        return editing.name[0] || editing.url[0] || editing.resource_url[0];
    const PwServer *saved = &servers.items[editing_index];
    return strcmp(editing.name, saved->name) || strcmp(editing.url, saved->url) ||
           strcmp(editing.resource_url, saved->resource_url) || strcmp(editing.digest_key, saved->digest_key);
}

static UiItem items[MAX_ITEMS];
static unsigned item_count;
// The screen's texts, made afresh each frame
static char texts[MAX_ITEMS * 2][192];
static unsigned text_count;

static char *new_text(void)
{
    return texts[text_count++ % (MAX_ITEMS * 2)];
}
// What each home item is
static enum
{
    HOME_GAME,
    HOME_SERVERS,
    HOME_UPDATE,
    HOME_HEADING
} home_kind[MAX_ITEMS];
static unsigned home_game[MAX_ITEMS];

static UiItem *add_item(const char *label)
{
    UiItem *item = &items[item_count++];
    memset(item, 0, sizeof(*item));
    item->label = label;
    return item;
}

static const char *server_name(const PwGameConfig *config)
{
    if (!config->server_url[0])
        return "None";
    int index = pw_servers_find(&servers, config->server_url);
    return index >= 0 ? servers.items[index].name : config->server_url;
}

// The draft differs from what the game has
static int draft_changed(void)
{
    const PwGameConfig *a = &draft, *b = &current_game->config;
    return strcmp(a->server_url, b->server_url) || strcmp(a->resource_url, b->resource_url) ||
           strcmp(a->digest_key, b->digest_key) || strcmp(a->join_key, b->join_key) ||
           a->enable_join_key != b->enable_join_key;
}

static void describe_version(const Game *game, char *out, size_t size)
{
    if (!game->sys.installed)
        snprintf(out, size, "Not on this Vita");
    else if (pw_build_supported(game->sys.title->title_id, game->sys.version))
        snprintf(out, size, "Version %s", game->sys.version);
    else
        snprintf(out, size, "Version %s: Patchwork doesn't know this build, and leaves it alone", game->sys.version);
}

static void build_home(UiScreen *s)
{
    // The installed plugin is another version than this app's: the first thing on the screen
    if (plugin_state == SYS_PLUGIN_OTHER)
    {
        home_kind[item_count] = HOME_UPDATE;
        UiItem *update = add_item("Update plugin");
        static char update_text[96];
        if (plugin_version[0])
            snprintf(update_text, sizeof(update_text), "v%s -> v%s", plugin_version, PATCHWORK_APP_VERSION);
        else
            snprintf(update_text, sizeof(update_text), "An older build -> v%s", PATCHWORK_APP_VERSION);
        update->description = update_text;
        update->description_tone = UI_TONE_ORANGE;
        update->choice_tone = UI_TONE_ORANGE;
    }
    home_kind[item_count] = HOME_SERVERS;
    UiItem *item = add_item("Servers");
    char *servers_text = new_text();
    if (servers.count == 0)
        snprintf(servers_text, 192, "None saved yet: add the servers your games can connect to");
    else
    {
        snprintf(servers_text, 192, "%u saved: ", servers.count);
        for (unsigned i = 0; i < servers.count; i++)
        {
            size_t n = strlen(servers_text);
            snprintf(servers_text + n, 192 - n, "%s%s", i ? ", " : "", servers.items[i].name);
        }
    }
    item->description = servers_text;
    if (shown_count)
    {
        home_kind[item_count] = HOME_HEADING;
        add_item("Installed Games")->heading = 1;
    }
    for (unsigned i = 0; i < shown_count; i++)
    {
        Game *game = &games[shown[i]];
        char *label = new_text();
        snprintf(label, 192, "%s  (%s)", game->sys.title->region, game->sys.title->title_id);
        home_kind[item_count] = HOME_GAME;
        home_game[item_count] = shown[i];
        UiItem *item = add_item(label);
        char version[128];
        describe_version(game, version, sizeof(version));
        char *description = new_text();
        int known = game->sys.installed && pw_build_supported(game->sys.title->title_id, game->sys.version);
        if (!game->config.server_url[0])
            snprintf(description, 192, "%s", version);
        else
            snprintf(description, 192, "%s  -  Lobby password %s", version,
                     game->config.enable_join_key ? (game->config.join_key[0] ? "on" : "random") : "off");
        item->description = description;
        item->description_tone = game->sys.installed && !known ? UI_TONE_ORANGE : UI_TONE_FADED;
        // The server it connects to, which is also whether the plugin is on for it
        item->choice = game->config.server_url[0] ? server_name(&game->config) : "Off";
        item->choice_tone = game->config.server_url[0] ? UI_TONE_GREEN : UI_TONE_FADED;
        item->choice_first = item->choice_last = 1;
    }

    if (!tai_text)
    {
        s->warning_title = "taiHEN isn't set up";
        s->warning_text = "There's no config.txt in ux0:tai or ur0:tai: install HENkaku with taiHEN first";
    }
    else if (!has_repatch)
    {
        s->warning_title = "rePatch isn't installed";
        s->warning_text = "The plugin reads each game's settings through rePatch: add rePatch reDux0 to *KERNEL";
    }
    else if (shown_count == 0)
    {
        s->warning_title = "No LittleBigPlanet PS Vita found";
        s->warning_text = "None of its releases is installed in ux0:app, nor on the game card";
    }
    static const UiHint hints[] = {
        {UI_GLYPH_DPAD, "Choose"}, {UI_GLYPH_CONFIRM, "Select"}};
    static const UiHint reboot_hints[] = {
        {UI_GLYPH_DPAD, "Choose"}, {UI_GLYPH_CONFIRM, "Select"}, {UI_GLYPH_START, "Reboot to apply"}};
    s->hints = reboot_needed ? reboot_hints : hints;
    s->hint_count = reboot_needed ? 3 : 2;
}

static void build_game(UiScreen *s)
{
    Game *game = current_game;
    static char title[96], version[128], server_text[300], key_text[PW_KEY_SIZE + 16];
    snprintf(title, sizeof(title), "LittleBigPlanet  -  %s", game->sys.title->region);
    s->title = title;
    describe_version(game, version, sizeof(version));
    if (draft_changed())
    {
        s->note = "Not applied yet: ";
        s->note_glyph = UI_GLYPH_START;
        s->note_after = " applies the changes";
        s->note_tone = UI_TONE_ORANGE;
    }
    else
        s->note = version;

    int index = pw_servers_find(&servers, draft.server_url);
    UiItem *item = add_item("Server");
    item->choice = draft.server_url[0] ? server_name(&draft) : "None";
    item->choice_tone = draft.server_url[0] ? UI_TONE_USUAL : UI_TONE_FADED;
    item->choice_first = !draft.server_url[0];
    item->choice_last = servers.count == 0 || index == (int)servers.count - 1;
    if (!draft.server_url[0])
        snprintf(server_text, sizeof(server_text), servers.count ? "No server: the game runs without Patchwork" : "The game runs without Patchwork: add a server in Servers first");
    else
        snprintf(server_text, sizeof(server_text), "%s", draft.server_url);
    item->description = server_text;

    item = add_item("Lobby password");
    LobbyMode mode = lobby_mode();
    item->choice = mode == LOBBY_OFF ? "Off" : mode == LOBBY_RANDOM ? "Random"
                                                                    : "On";
    item->choice_tone = mode == LOBBY_OFF ? UI_TONE_ORANGE : UI_TONE_USUAL;
    item->choice_first = mode == LOBBY_OFF;
    item->choice_last = mode == LOBBY_ON;
    item->description = mode == LOBBY_OFF      ? "People can join you"
                        : mode == LOBBY_RANDOM ? "A new password each start, no one should join you"
                                               : "Only players with the same password can join you";

    if (mode == LOBBY_ON)
    {
        item = add_item("Password");
        snprintf(key_text, sizeof(key_text), "%s", draft_key[0] ? draft_key : "(none yet)");
        item->value = key_text;
        item->description = "Press X to type it: the same for everyone who plays together";
        item->description_tone = draft_key[0] ? UI_TONE_FADED : UI_TONE_ORANGE;
    }

    static const UiHint hints[] = {{UI_GLYPH_DPAD, "Change"},
                                   {UI_GLYPH_SQUARE, "New password"},
                                   {UI_GLYPH_START, "Apply"},
                                   {UI_GLYPH_BACK, "Back"}};
    s->hints = hints;
    s->hint_count = 4;
}

static void build_servers(UiScreen *s)
{
    s->title = "Servers";
    s->note = "The games connect to the one chosen for each";
    for (unsigned i = 0; i < servers.count; i++)
    {
        UiItem *item = add_item(servers.items[i].name);
        char *description = new_text();
        unsigned users = 0;
        for (unsigned g = 0; g < PW_TITLE_COUNT; g++)
            users += pw_servers_find(&servers, games[g].config.server_url) == (int)i;
        snprintf(description, 192, "%s%s", servers.items[i].url,
                 users ? (users == 1 ? "  -  used by 1 game" : "  -  used by several games") : "");
        item->description = description;
    }
    add_item("Add a server")->heading = 1;
    UiItem *item = add_item("Manual");
    item->description = "Type its name, URL and digest key";
    item = add_item("Autodiscover");
    item->description = "Type its address: the server tells the rest";
    static const UiHint hints[] = {
        {UI_GLYPH_DPAD, "Choose"}, {UI_GLYPH_CONFIRM, "Edit"}, {UI_GLYPH_TRIANGLE, "Delete"}, {UI_GLYPH_BACK, "Back"}};
    s->hints = hints;
    s->hint_count = 4;
}

static void build_server(UiScreen *s)
{
    s->title = editing_index < 0 ? "New server" : "Edit server";
    if (editing_index < 0 || server_changed())
    {
        s->note = "Not saved yet: ";
        s->note_glyph = UI_GLYPH_START;
        s->note_after = " saves the server";
        s->note_tone = UI_TONE_ORANGE;
    }
    UiItem *item = add_item("Name");
    item->value = editing.name[0] ? editing.name : "(from the URL)";
    item->description = "How the app shows it";
    item = add_item("Server URL");
    item->value = editing.url[0] ? editing.url : "(none)";
    item->description = "Where the game connects, such as https://lbp.example.com/lbp";
    item = add_item("Resource URL");
    item->value = editing.resource_url[0] ? editing.resource_url : "(same as Server URL)";
    item->description = "Optional: where levels' resources come from, when not the server itself";
    item = add_item("Digest key");
    item->value = editing.digest_key[0] ? editing.digest_key : "(the game's)";
    item->description = "The server's digest key";
    static const UiHint hints[] = {
        {UI_GLYPH_DPAD, "Choose"},          {UI_GLYPH_CONFIRM, "Change"}, {UI_GLYPH_TRIANGLE, "Clear"},
        {UI_GLYPH_SELECT, "Autodiscover"}, {UI_GLYPH_START, "Save"},     {UI_GLYPH_BACK, "Back"}};
    s->hints = hints;
    s->hint_count = 6;
}

static UiScreen current;

// Up or down a selectable item, over headings
static void move_selection(int step)
{
    int at = (int)selected[screen];
    do
        at += step;
    while (at >= 0 && at < (int)item_count && items[at].heading);
    if (at >= 0 && at < (int)item_count)
        selected[screen] = (unsigned)at;
}

static void build(void)
{
    memset(&current, 0, sizeof(current));
    item_count = 0;
    text_count = 0;
    switch (screen)
    {
    case SCREEN_HOME:
        build_home(&current);
        break;
    case SCREEN_GAME:
        build_game(&current);
        break;
    case SCREEN_SERVERS:
        build_servers(&current);
        break;
    case SCREEN_SERVER:
        build_server(&current);
        break;
    }
    if (selected[screen] >= item_count)
        selected[screen] = item_count ? item_count - 1 : 0;
    // Never on a heading (the list may have changed under the selection)
    while (selected[screen] + 1 < item_count && items[selected[screen]].heading)
        selected[screen]++;
    current.items = items;
    current.count = item_count;
    current.selected = selected[screen];

    if (popup.open)
    {
        static const UiHint question[] = {{UI_GLYPH_CONFIRM, "Yes"}, {UI_GLYPH_BACK, "No"}};
        static const UiHint info[] = {{UI_GLYPH_CONFIRM, "OK"}};
        current.popup_title = popup.title;
        current.popup_text = popup.text;
        current.popup_hints = popup.confirm ? question : info;
        current.popup_hint_count = popup.waiting ? 0 : popup.confirm ? 2 : 1;
    }
}

static void draw(void)
{
    build();
    ui_draw(&current);
}

typedef enum
{
    KEY_UP = 1,
    KEY_DOWN = 2,
    KEY_LEFT = 4,
    KEY_RIGHT = 8,
    KEY_CONFIRM = 16,
    KEY_BACK = 32,
    KEY_TRIANGLE = 64,
    KEY_SQUARE = 128,
    KEY_START = 256,
    KEY_SELECT = 512,
} Key;

static int circle_confirms;

static unsigned read_keys(void)
{
    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    sceCtrlPeekBufferPositive(0, &pad, 1);
    unsigned keys = 0, b = pad.buttons;
    if (b & SCE_CTRL_UP || pad.ly < 50)
        keys |= KEY_UP;
    if (b & SCE_CTRL_DOWN || pad.ly > 205)
        keys |= KEY_DOWN;
    if (b & SCE_CTRL_LEFT || pad.lx < 50)
        keys |= KEY_LEFT;
    if (b & SCE_CTRL_RIGHT || pad.lx > 205)
        keys |= KEY_RIGHT;
    if (b & (circle_confirms ? SCE_CTRL_CIRCLE : SCE_CTRL_CROSS))
        keys |= KEY_CONFIRM;
    if (b & (circle_confirms ? SCE_CTRL_CROSS : SCE_CTRL_CIRCLE))
        keys |= KEY_BACK;
    if (b & SCE_CTRL_TRIANGLE)
        keys |= KEY_TRIANGLE;
    if (b & SCE_CTRL_SQUARE)
        keys |= KEY_SQUARE;
    if (b & SCE_CTRL_START)
        keys |= KEY_START;
    if (b & SCE_CTRL_SELECT)
        keys |= KEY_SELECT;
    return keys;
}

// Keys just pressed, and the directions again while held (after 300 ms, every 80 ms)
// The keys down at the last read
static unsigned held;

static unsigned pressed_keys(void)
{
    static SceUInt64 repeat_at;
    unsigned keys = read_keys();
    unsigned pressed = keys & ~held;
    SceUInt64 now = sceKernelGetProcessTimeWide();
    const unsigned directions = KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT;
    if (pressed & directions)
        repeat_at = now + 300000;
    else if ((keys & directions) && now >= repeat_at)
    {
        pressed |= keys & directions;
        repeat_at = now + 80000;
    }
    held = keys;
    return pressed;
}

// 1 when a value was entered, 0 when the keyboard was closed without one
static int keyboard(const char *title, char *value, size_t size, size_t max, SysKeyboard kind)
{
    char typed[PW_URL_SIZE];
    int entered = sys_keyboard(title, value, kind, max, typed, sizeof(typed), draw);
    // The button that closed the keyboard is still down: it isn't a press for the screen under it
    held = read_keys();
    if (entered)
    {
        // No spaces around it: a pasted URL or key often has some
        char *start = typed;
        while (*start == ' ')
            start++;
        size_t n = strlen(start);
        while (n && start[n - 1] == ' ')
            start[--n] = '\0';
        pw_copy(value, size, start);
    }
    return entered;
}

static void random_key(char *out, size_t length)
{
    // No look-alikes (0/O, 1/l/I): it's read out to friends
    static const char letters[] = "abcdefghjkmnpqrstuvwxyz23456789";
    unsigned char bytes[32];
    if (length > sizeof(bytes))
        length = sizeof(bytes);
    sceKernelGetRandomNumber(bytes, (SceSize)length);
    for (size_t i = 0; i < length; i++)
        out[i] = letters[bytes[i] % (sizeof(letters) - 1)];
    out[length] = '\0';
}

static void draft_server_step(int step)
{
    int index = pw_servers_find(&servers, draft.server_url);
    // -1 is None; a URL that isn't saved counts as None too
    int next = index + step;
    if (next >= -1 && next < (int)servers.count)
        pw_game_use_server(&draft, next < 0 ? NULL : &servers.items[next]);
}

// The draft written to the game: its patchwork.yaml, and the plugin listed for it while it has a server
static void apply_game(void)
{
    Game *game = current_game;
    if (draft_mode == LOBBY_ON && !draft_key[0])
    {
        tell("No password", "Type the lobby password (X on Password), or choose Random.");
        return;
    }
    PwGameConfig before = game->config;
    game->config = draft;
    if (save_game(game) < 0)
    {
        game->config = before;
        tell("Couldn't save", "The game's patchwork.yaml in ux0:rePatch couldn't be written.");
        return;
    }
    int on = game->config.server_url[0] != 0;
    if (on != game->listed || (on && plugin_state != SYS_PLUGIN_CURRENT))
        set_plugin(game, on);
    if (popup.open)
        return;
    if (reboot_needed)
        tell("Applied", "taiHEN couldn't read its config.txt again: reboot the Vita (START on the main screen) for the plugin change to apply.");
    else
        tell("Applied", on ? "Start LittleBigPlanet (close it first if it's running) to connect to the server."
                           : "Start LittleBigPlanet (close it first if it's running): it runs without Patchwork.");
}

static void leave_game(void)
{
    screen = SCREEN_HOME;
}

static void game_input(unsigned keys)
{
    unsigned item = selected[SCREEN_GAME];
    int step = keys & KEY_LEFT ? -1 : keys & KEY_RIGHT ? 1
                                                       : 0;
    if (keys & KEY_BACK)
    {
        if (draft_changed())
            ask("Discard the changes?", "They haven't been applied: START applies them.", leave_game);
        else
            leave_game();
        return;
    }
    if (keys & KEY_START)
    {
        if (draft_changed())
            apply_game();
        return;
    }
    if (item == 0 && step)
        draft_server_step(step);
    else if (item == 1 && step)
    {
        int next = (int)lobby_mode() + step;
        if (next >= LOBBY_OFF && next <= LOBBY_ON)
            set_lobby_mode((LobbyMode)next);
    }
    else if (item == 2 && keys & KEY_CONFIRM)
    {
        keyboard("Lobby password: the same for everyone who plays together", draft_key, sizeof(draft_key), 64,
                 SYS_KEYBOARD_TEXT);
        set_lobby_mode(LOBBY_ON);
    }
    if (keys & KEY_SQUARE)
    {
        random_key(draft_key, 12);
        set_lobby_mode(LOBBY_ON);
        selected[SCREEN_GAME] = 2;
    }
}

// Asks for a server's address and what its /autodiscover says about it, into found (name, URL and
// digest key; the resource URL is left as it is). 0 when it answered; otherwise it said why not
static int autodiscover(PwServer *found, int *moved, int *digest_given)
{
    static char address[PW_URL_SIZE];
    if (!address[0] || found->url[0])
        pw_copy(address, sizeof(address), found->url[0] ? found->url : "https://");
    if (!keyboard("Server address, such as https://lbp.example.com", address, sizeof(address), sizeof(address) - 1,
                  SYS_KEYBOARD_URL) ||
        !address[0] || strcmp(address, "https://") == 0)
        return -1;
    char urls[2][PW_URL_SIZE];
    int count = pw_autodiscover_urls(address, urls);
    // Shown while the Vita waits for the server
    tell("Autodiscover", "Asking the server...");
    popup.waiting = 1;
    draw();
    static char reply[4096];
    char error[160] = "";
    PwAutodiscover answer;
    int got = -1;
    for (int i = 0; i < count && got < 0; i++)
        if (sys_http_get(urls[i], reply, sizeof(reply), error, sizeof(error)) == 0)
        {
            got = pw_autodiscover_parse(reply, urls[i], &answer);
            if (got < 0)
                snprintf(error, sizeof(error), "The server answered, but not with AutoDiscover.");
        }
    popup.open = 0;
    popup.waiting = 0;
    if (got < 0)
    {
        tell("Autodiscover didn't work", error[0] ? error : "The server didn't answer.");
        return -1;
    }
    if (answer.brand[0])
        pw_copy(found->name, sizeof(found->name), answer.brand);
    else
        pw_url_host(answer.url, found->name, sizeof(found->name));
    pw_copy(found->url, sizeof(found->url), answer.url);
    pw_copy(found->digest_key, sizeof(found->digest_key), answer.digest_key);
    *moved = answer.moved;
    *digest_given = answer.digest_given;
    return 0;
}

// Says what Autodiscover filled in, to check before saving
static void autodiscover_found(const PwServer *found, int moved, int digest_given)
{
    static char text[1024];
    char digest[PW_KEY_SIZE + 48];
    if (!found->digest_key[0])
        snprintf(digest, sizeof(digest), "the game's own");
    else
        snprintf(digest, sizeof(digest), "%s (%s)", found->digest_key,
                 digest_given ? "the server gave it" : "the server asks for it");
    snprintf(text, sizeof(text),
             "The server answered. These are filled in:\n"
             "\n"
             "- Name: %s\n"
             "- Server URL: %s%s\n"
             "- Digest key: %s\n"
             "\n"
             "Check them, then press START to save the server.",
             found->name, found->url, moved ? " (the server gave its local address: moved onto the one you typed)" : "",
             digest);
    tell("Server found", text);
}

static void open_server(int index)
{
    editing_index = index;
    if (index >= 0)
        editing = servers.items[index];
    else
    {
        memset(&editing, 0, sizeof(editing));
        // What Refresh's servers expect: most custom servers are Refresh's
        pw_copy(editing.digest_key, sizeof(editing.digest_key), "CustomServerDigest");
    }
    selected[SCREEN_SERVER] = 1;
    screen = SCREEN_SERVER;
}

static int pending_delete;

static void delete_server(void)
{
    if (pending_delete < 0 || pending_delete >= (int)servers.count)
        return;
    for (unsigned i = (unsigned)pending_delete; i + 1 < servers.count; i++)
        servers.items[i] = servers.items[i + 1];
    servers.count--;
    save_servers();
}

static void servers_input(unsigned keys)
{
    unsigned item = selected[SCREEN_SERVERS];
    if (keys & KEY_BACK)
        screen = SCREEN_HOME;
    else if (keys & KEY_CONFIRM)
    {
        // The servers, then the heading, Manual and Autodiscover
        if (item < servers.count)
            open_server((int)item);
        else if (item == servers.count)
            return;
        else if (servers.count >= PW_MAX_SERVERS)
            tell("The list is full", "Delete a server to add another.");
        else if (item == servers.count + 1)
            open_server(-1);
        else
        {
            PwServer found;
            int moved = 0, digest_given = 0;
            memset(&found, 0, sizeof(found));
            if (autodiscover(&found, &moved, &digest_given) == 0)
            {
                open_server(-1);
                editing = found;
                autodiscover_found(&found, moved, digest_given);
            }
        }
    }
    else if (keys & KEY_TRIANGLE && item < servers.count)
    {
        static char text[200];
        pending_delete = (int)item;
        snprintf(text, sizeof(text),
                 "%s goes from the list. The games that use it keep connecting to it until you choose another.",
                 servers.items[item].name);
        ask("Delete this server?", text, delete_server);
    }
}

// The server saved as edited, and the games that used it moved over to what it is now
// 0 when saved; otherwise it says why not
static int save_server(void)
{
    if (!editing.url[0])
    {
        tell("No server URL", "Type the URL the game connects to, such as https://lbp.example.com/lbp.");
        return -1;
    }
    if (!editing.name[0])
        pw_url_host(editing.url, editing.name, sizeof(editing.name));
    // Trailing /, which the game would double
    size_t n = strlen(editing.url);
    while (n > 1 && editing.url[n - 1] == '/')
        editing.url[--n] = '\0';
    char old_url[PW_URL_SIZE] = "";
    if (editing_index >= 0)
    {
        pw_copy(old_url, sizeof(old_url), servers.items[editing_index].url);
        servers.items[editing_index] = editing;
    }
    else
    {
        if (pw_servers_find(&servers, editing.url) >= 0)
        {
            tell("Already saved", "A server with that URL is in the list.");
            return -1;
        }
        servers.items[servers.count++] = editing;
    }
    save_servers();
    for (unsigned g = 0; g < PW_TITLE_COUNT && old_url[0]; g++)
    {
        PwGameConfig *config = &games[g].config;
        if (config->server_url[0] && strcmp(config->server_url, old_url) == 0)
        {
            pw_game_use_server(config, &editing);
            save_game(&games[g]);
        }
    }
    return 0;
}

static void server_input(unsigned keys)
{
    unsigned item = selected[SCREEN_SERVER];
    // Back leaves it as it was saved; START saves it, and goes back
    if (keys & KEY_BACK)
    {
        screen = SCREEN_SERVERS;
        return;
    }
    if (keys & KEY_SELECT)
    {
        PwServer found = editing;
        int moved = 0, digest_given = 0;
        if (autodiscover(&found, &moved, &digest_given) == 0)
        {
            pw_copy(editing.name, sizeof(editing.name), found.name);
            pw_copy(editing.url, sizeof(editing.url), found.url);
            pw_copy(editing.digest_key, sizeof(editing.digest_key), found.digest_key);
            autodiscover_found(&editing, moved, digest_given);
        }
        return;
    }
    if (keys & KEY_START)
    {
        if (save_server() < 0)
            return;
        screen = SCREEN_SERVERS;
        if (editing_index < 0 && servers.count)
            selected[SCREEN_SERVERS] = servers.count - 1;
        return;
    }
    char *fields[] = {editing.name, editing.url, editing.resource_url, editing.digest_key};
    size_t sizes[] = {sizeof(editing.name), sizeof(editing.url), sizeof(editing.resource_url), sizeof(editing.digest_key)};
    static const char *const titles[] = {"Server name", "Server URL", "Resource URL (optional)", "Digest key"};
    if (keys & KEY_CONFIRM && item < 4)
    {
        if (item == 1 && !editing.url[0])
            pw_copy(editing.url, sizeof(editing.url), "https://");
        keyboard(titles[item], fields[item], sizes[item], sizes[item] - 1,
                 item == 1 || item == 2 ? SYS_KEYBOARD_URL : SYS_KEYBOARD_TEXT);
        if (item == 1 && strcmp(editing.url, "https://") == 0)
            editing.url[0] = '\0';
    }
    else if (keys & KEY_TRIANGLE && item < 4)
        fields[item][0] = '\0';
}

// Back does nothing here: the app is closed from the LiveArea, as any other (quitting from inside
// froze the console)
static void home_input(unsigned keys)
{
    unsigned item = selected[SCREEN_HOME];
    if (keys & KEY_START && reboot_needed)
        sys_reboot();
    if (!(keys & KEY_CONFIRM) || item >= item_count)
        return;
    switch (home_kind[item])
    {
    case HOME_GAME:
        current_game = &games[home_game[item]];
        draft = current_game->config;
        pw_copy(draft_key, sizeof(draft_key), draft.join_key);
        draft_mode = !draft.enable_join_key ? LOBBY_OFF : draft.join_key[0] ? LOBBY_ON
                                                                            : LOBBY_RANDOM;
        selected[SCREEN_GAME] = 0;
        screen = SCREEN_GAME;
        break;
    case HOME_SERVERS:
        screen = SCREEN_SERVERS;
        break;
    case HOME_UPDATE:
        update_plugin();
        break;
    case HOME_HEADING:
        break;
    }
}

int main(void)
{
    if (ui_init() < 0)
    {
        sceKernelExitProcess(1);
        return 1;
    }
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    circle_confirms = sys_circle_confirms();
    ui_set_circle_confirms(circle_confirms);
    load();

    for (;;)
    {
        draw();
        unsigned keys = pressed_keys();
        if (!keys)
            continue;
        if (popup.open)
        {
            if (keys & KEY_CONFIRM)
            {
                popup.open = 0;
                if (popup.confirm)
                    popup.confirm();
            }
            else if (keys & KEY_BACK)
                popup.open = 0;
            continue;
        }
        if (keys & (KEY_UP | KEY_DOWN))
            move_selection(keys & KEY_UP ? -1 : 1);
        switch (screen)
        {
        case SCREEN_HOME:
            home_input(keys);
            break;
        case SCREEN_GAME:
            game_input(keys);
            break;
        case SCREEN_SERVERS:
            servers_input(keys);
            break;
        case SCREEN_SERVER:
            server_input(keys);
            break;
        }
    }
}
