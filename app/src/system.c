#include "system.h"

#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ime_dialog.h>
#include <psp2/io/fcntl.h>
#include <psp2/libssl.h>
#include <psp2/net/http.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/sysmodule.h>
#include <psp2/system_param.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *sys_read(const char *path, size_t *size)
{
    SceUID file = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (file < 0)
        return NULL;
    SceOff length = sceIoLseek(file, 0, SCE_SEEK_END);
    // Nothing the app reads is anywhere near this: a plugin, a config, a PARAM.SFO
    if (length < 0 || length > 8 * 1024 * 1024)
    {
        sceIoClose(file);
        return NULL;
    }
    sceIoLseek(file, 0, SCE_SEEK_SET);
    char *data = malloc((size_t)length + 1);
    size_t done = 0;
    while (data && done < (size_t)length)
    {
        int n = sceIoRead(file, data + done, (SceSize)((size_t)length - done));
        if (n <= 0)
            break;
        done += (size_t)n;
    }
    sceIoClose(file);
    if (!data || done != (size_t)length)
    {
        free(data);
        return NULL;
    }
    data[done] = '\0';
    if (size)
        *size = done;
    return data;
}

// Every folder above path ("ux0:rePatch", "ux0:rePatch/PCSF00021" for ux0:rePatch/PCSF00021/x)
static void make_folders(const char *path)
{
    char folder[256];
    const char *start = strchr(path, ':');
    if (!start)
        return;
    for (const char *slash = strchr(start + 2, '/'); slash; slash = strchr(slash + 1, '/'))
    {
        size_t n = (size_t)(slash - path);
        if (n >= sizeof(folder))
            return;
        memcpy(folder, path, n);
        folder[n] = '\0';
        sceIoMkdir(folder, 0777);
    }
}

int sys_write(const char *path, const void *data, size_t size)
{
    make_folders(path);
    SceUID file = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (file < 0)
        return file;
    size_t done = 0;
    while (done < size)
    {
        int n = sceIoWrite(file, (const char *)data + done, (SceSize)(size - done));
        if (n <= 0)
            break;
        done += (size_t)n;
    }
    int closed = sceIoClose(file);
    return done == size && closed >= 0 ? 0 : -1;
}

int sys_exists(const char *path)
{
    SceIoStat status;
    return sceIoGetstat(path, &status) >= 0;
}

int sys_remove(const char *path)
{
    return sceIoRemove(path);
}

static int read_sfo_version(const char *path, char *version, size_t size)
{
    size_t length;
    char *sfo = sys_read(path, &length);
    if (!sfo)
        return -1;
    int rc = pw_sfo_string((const unsigned char *)sfo, length, "APP_VER", version, size);
    free(sfo);
    return rc;
}

void sys_game_read(const PwTitle *title, SysGame *game)
{
    char path[128];
    memset(game, 0, sizeof(*game));
    game->title = title;
    snprintf(path, sizeof(path), "ux0:app/%s/sce_sys/param.sfo", title->title_id);
    if (read_sfo_version(path, game->version, sizeof(game->version)) == 0)
        game->installed = 1;
    else
    {
        snprintf(path, sizeof(path), "gro0:app/%s/sce_sys/param.sfo", title->title_id);
        if (read_sfo_version(path, game->version, sizeof(game->version)) == 0)
            game->installed = game->on_card = 1;
    }
    // An update sets the version the game runs as
    snprintf(path, sizeof(path), "ux0:patch/%s/sce_sys/param.sfo", title->title_id);
    if (game->installed && read_sfo_version(path, game->version, sizeof(game->version)) == 0)
        game->updated = 1;
}

void sys_game_config_path(const char *title_id, char *path, size_t size)
{
    snprintf(path, size, "ux0:rePatch/%s/patchwork.yaml", title_id);
}

SysPluginState sys_plugin_state(char *version, size_t size)
{
    size_t installed_size;
    char *installed = sys_read(PW_PLUGIN_PATH, &installed_size);
    if (size)
        version[0] = '\0';
    if (!installed)
        return SYS_PLUGIN_MISSING;
    pw_plugin_version((const unsigned char *)installed, installed_size, version, size);
    free(installed);
    return strcmp(version, PATCHWORK_APP_VERSION) == 0 ? SYS_PLUGIN_CURRENT : SYS_PLUGIN_OTHER;
}

int sys_plugin_copy(void)
{
    size_t size;
    char *plugin = sys_read(PW_BUNDLED_PLUGIN, &size);
    if (!plugin)
        return -1;
    int rc = sys_write(PW_PLUGIN_PATH, plugin, size);
    free(plugin);
    return rc;
}

char *sys_tai_read(char *path, size_t size)
{
    // taiHEN reads ux0:tai/config.txt when it's there, and ur0:tai/config.txt otherwise
    static const char *const configs[] = {"ux0:tai/config.txt", "ur0:tai/config.txt"};
    for (unsigned i = 0; i < 2; i++)
    {
        char *text = sys_read(configs[i], NULL);
        if (text)
        {
            snprintf(path, size, "%s", configs[i]);
            return text;
        }
    }
    return NULL;
}

int sys_tai_write(const char *path, const char *old_text, const char *text)
{
    int rc = sys_write(PW_DATA_DIR "/config.txt.bak", old_text, strlen(old_text));
    if (rc < 0)
        return rc;
    return sys_write(path, text, strlen(text));
}

static int keyboard_ready;

static void keyboard_start(void)
{
    if (keyboard_ready)
        return;
    sceSysmoduleLoadModule(SCE_SYSMODULE_IME);
    SceAppUtilInitParam init;
    SceAppUtilBootParam boot;
    memset(&init, 0, sizeof(init));
    memset(&boot, 0, sizeof(boot));
    sceAppUtilInit(&init, &boot);
    SceCommonDialogConfigParam config;
    sceCommonDialogConfigParamInit(&config);
    sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, (int *)&config.language);
    sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, (int *)&config.enterButtonAssign);
    sceCommonDialogSetConfigParam(&config);
    keyboard_ready = 1;
}

int sys_circle_confirms(void)
{
    keyboard_start();
    int enter = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
    sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &enter);
    return enter == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE;
}

// UTF-8 into UTF-16, the Basic Multilingual Plane only
static void to_utf16(const char *in, SceWChar16 *out, size_t size)
{
    size_t n = 0;
    const unsigned char *s = (const unsigned char *)in;
    while (*s && n + 1 < size)
    {
        unsigned c = *s++;
        if (c >= 0xe0 && s[0] && s[1])
        {
            c = (c & 0x0f) << 12 | (s[0] & 0x3fu) << 6 | (s[1] & 0x3fu);
            s += 2;
        }
        else if (c >= 0xc0 && s[0])
            c = (c & 0x1f) << 6 | (*s++ & 0x3fu);
        out[n++] = (SceWChar16)c;
    }
    out[n] = 0;
}

static void to_utf8(const SceWChar16 *in, char *out, size_t size)
{
    size_t n = 0;
    for (; *in; in++)
    {
        unsigned c = *in;
        size_t need = c < 0x80 ? 1 : c < 0x800 ? 2 : 3;
        if (n + need >= size)
            break;
        if (need == 1)
            out[n++] = (char)c;
        else if (need == 2)
        {
            out[n++] = (char)(0xc0 | c >> 6);
            out[n++] = (char)(0x80 | (c & 0x3f));
        }
        else
        {
            out[n++] = (char)(0xe0 | c >> 12);
            out[n++] = (char)(0x80 | (c >> 6 & 0x3f));
            out[n++] = (char)(0x80 | (c & 0x3f));
        }
    }
    out[n] = '\0';
}

int sys_keyboard(const char *title, const char *initial, SysKeyboard kind, size_t max, char *out, size_t size,
                 void (*draw)(void))
{
    static SceWChar16 title16[SCE_IME_DIALOG_MAX_TITLE_LENGTH + 1], initial16[PW_URL_SIZE + 1],
        text16[PW_URL_SIZE + 1];
    keyboard_start();
    if (max > PW_URL_SIZE)
        max = PW_URL_SIZE;
    to_utf16(title, title16, sizeof(title16) / sizeof(title16[0]));
    to_utf16(initial, initial16, max + 1);
    memset(text16, 0, sizeof(text16));

    SceImeDialogParam param;
    sceImeDialogParamInit(&param);
    param.supportedLanguages = SCE_IME_LANGUAGE_ENGLISH;
    param.languagesForced = SCE_FALSE;
    param.type = kind == SYS_KEYBOARD_URL ? SCE_IME_TYPE_URL : SCE_IME_TYPE_BASIC_LATIN;
    param.option = SCE_IME_OPTION_NO_AUTO_CAPITALIZATION | SCE_IME_OPTION_NO_ASSISTANCE;
    param.dialogMode = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
    param.textBoxMode = SCE_IME_DIALOG_TEXTBOX_MODE_WITH_CLEAR;
    param.title = title16;
    param.maxTextLength = (SceUInt32)max;
    param.initialText = initial16;
    param.inputTextBuffer = text16;
    if (sceImeDialogInit(&param) < 0)
        return 0;

    while (sceImeDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED)
        draw();
    SceImeDialogResult result;
    memset(&result, 0, sizeof(result));
    sceImeDialogGetResult(&result);
    int entered = result.button == SCE_IME_DIALOG_BUTTON_ENTER;
    if (entered)
        to_utf8(text16, out, size);
    sceImeDialogTerm();
    return entered;
}

// taiHEN's, for unsafe homebrew (taihenUnsafe), which VitaShell uses too; not in taihen.h
int taiReloadConfig(void);

int sys_tai_reload(void)
{
    return taiReloadConfig();
}

void sys_reboot(void)
{
    scePowerRequestColdReset();
    for (;;)
        sceKernelDelayThread(1000 * 1000);
}

// The network, SSL and HTTP libraries, set up once
static int http_ready(void)
{
    static int ready;
    if (ready)
        return 0;
    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    sceSysmoduleLoadModule(SCE_SYSMODULE_HTTPS);
    static char net_memory[256 * 1024];
    SceNetInitParam net = {net_memory, sizeof(net_memory), 0};
    // Started only when it isn't yet: sceNetShowNetstat fails until it is
    if (sceNetShowNetstat() < 0 && sceNetInit(&net) < 0)
        return -1;
    sceNetCtlInit();
    sceSslInit(300 * 1024);
    if (sceHttpInit(64 * 1024) < 0)
        return -1;
    sceHttpsDisableOption(SCE_HTTPS_FLAG_SERVER_VERIFY);
    ready = 1;
    return 0;
}

int sys_http_get(const char *url, char *out, size_t size, char *error, size_t error_size)
{
    int template_id = -1, connection = -1, request = -1, rc = -1;
    if (size)
        out[0] = '\0';
    snprintf(error, error_size, "The network couldn't be started.");
    if (http_ready() < 0)
        return -1;
    template_id = sceHttpCreateTemplate("Patchwork " PATCHWORK_APP_VERSION " (PS Vita)", SCE_HTTP_VERSION_1_1, SCE_TRUE);
    if (template_id < 0)
        goto done;
    sceHttpSetResolveTimeOut(template_id, 5 * 1000 * 1000);
    sceHttpSetConnectTimeOut(template_id, 5 * 1000 * 1000);
    sceHttpSetRecvTimeOut(template_id, 5 * 1000 * 1000);
    sceHttpSetAutoRedirect(template_id, SCE_TRUE);
    snprintf(error, error_size, "That isn't an address the Vita can use.");
    connection = sceHttpCreateConnectionWithURL(template_id, url, SCE_FALSE);
    if (connection < 0)
        goto done;
    request = sceHttpCreateRequestWithURL(connection, SCE_HTTP_METHOD_GET, url, 0);
    if (request < 0)
        goto done;
    int sent = sceHttpSendRequest(request, NULL, 0);
    if (sent < 0)
    {
        snprintf(error, error_size, "The server didn't answer (error 0x%08X). Check the address and the Vita's Wi-Fi.",
                 (unsigned)sent);
        goto done;
    }
    int status = 0;
    sceHttpGetStatusCode(request, &status);
    if (status != 200)
    {
        if (status >= 500)
            snprintf(error, error_size,
                     "The server is down or busy right now (HTTP %d): its website may still be up. Try again later.",
                     status);
        else if (status == 404)
            snprintf(error, error_size, "The server has no AutoDiscover at this address (HTTP 404).");
        else
            snprintf(error, error_size, "The server answered with HTTP %d instead of AutoDiscover.", status);
        goto done;
    }
    size_t length = 0;
    while (length + 1 < size)
    {
        int n = sceHttpReadData(request, out + length, (unsigned)(size - 1 - length));
        if (n < 0)
        {
            snprintf(error, error_size, "The server's reply was cut short.");
            goto done;
        }
        if (n == 0)
            break;
        length += (size_t)n;
    }
    out[length] = '\0';
    rc = 0;
done:
    if (request >= 0)
        sceHttpDeleteRequest(request);
    if (connection >= 0)
        sceHttpDeleteConnection(connection);
    if (template_id >= 0)
        sceHttpDeleteTemplate(template_id);
    return rc;
}
