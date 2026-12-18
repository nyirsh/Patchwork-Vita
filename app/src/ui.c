#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <malloc.h>
#include <stdlib.h>
#include <psp2/pvf.h>
#include <vita2d.h>

#define WIDTH 960
#define HEIGHT 544
// The footer top, and how far the menu may reach above it
#define FOOTER_TOP 509
#define MENU_BOTTOM 500

// vita2d colours are 0xAABBGGRR
#define RGB(r, g, b) (0xff000000u | ((unsigned)(b) << 16) | ((unsigned)(g) << 8) | (unsigned)(r))

// Refresh palette
static const uint32_t bg = RGB(22, 13, 29), panel = RGB(37, 26, 50), white = RGB(245, 241, 250),
                      muted = RGB(180, 168, 198), green = RGB(128, 209, 46), red = RGB(255, 115, 125),
                      blue = RGB(120, 155, 255), orange = RGB(255, 173, 80), highlight = RGB(56, 40, 76),
                      dim_blue = RGB(92, 116, 196), faded = RGB(132, 118, 150), shade = 0xb01d0d16u;

// The system font, drawn by the app rather than by vita2d own text: vita2d renders each character
// once, at one size, and stretches it to every other, which blurs it. Here each size has its own
// handle on the font, set to that size, and its own glyphs, which land on whole pixels and stay sharp
#define FONT_SIZES 10
#define ATLAS_W 512
#define ATLAS_H 256
#define GLYPH_MARGIN 1
#define FONT_GLYPHS 320

typedef struct
{
    unsigned character;
    short x, y, w, h; // in the atlas
    short left, top;  // from the pen to the glyph top left
    int advance64;    // how far the pen moves, in 64ths of a pixel
} Glyph;

typedef struct
{
    int px;
    ScePvfFontId handle;
    vita2d_texture *atlas;
    int shelf_x, shelf_y, shelf_h;
    Glyph glyphs[FONT_GLYPHS];
    unsigned glyph_count;
} Font;

static ScePvfLibId pvf;
static ScePvfFontIndex pvf_index;
static Font *fonts[FONT_SIZES];
static unsigned font_count;
static int circle_confirms;

static void make_shapes(void);
static int font_init(void);

int ui_init(void)
{
    if (vita2d_init() < 0)
        return -1;
    vita2d_set_clear_color(bg);
    if (font_init() < 0)
        return -1;
    make_shapes();
    return 0;
}

void ui_set_circle_confirms(int circle)
{
    circle_confirms = circle;
}

static uint32_t tone(UiTone t, uint32_t usual)
{
    switch (t)
    {
    case UI_TONE_GREEN:
        return green;
    case UI_TONE_ORANGE:
        return orange;
    case UI_TONE_RED:
        return red;
    case UI_TONE_FADED:
        return faded;
    default:
        return usual;
    }
}

static void rect(int x, int y, int w, int h, uint32_t c)
{
    vita2d_draw_rectangle((float)x, (float)y, (float)w, (float)h, c);
}

// A card with rounded corners
static void card(int x, int y, int w, int h, uint32_t c)
{
    const int r = 10;
    rect(x + r, y, w - 2 * r, h, c);
    rect(x, y + r, r, h - 2 * r, c);
    rect(x + w - r, y + r, r, h - 2 * r, c);
    vita2d_draw_fill_circle((float)(x + r), (float)(y + r), (float)r, c);
    vita2d_draw_fill_circle((float)(x + w - r), (float)(y + r), (float)r, c);
    vita2d_draw_fill_circle((float)(x + r), (float)(y + h - r), (float)r, c);
    vita2d_draw_fill_circle((float)(x + w - r), (float)(y + h - r), (float)r, c);
}

static void *pvf_alloc(void *userdata, unsigned int size)
{
    (void)userdata;
    return memalign(sizeof(int), (size + sizeof(int) - 1) / sizeof(int) * sizeof(int));
}

static void *pvf_realloc(void *userdata, void *old, unsigned int size)
{
    (void)userdata;
    return realloc(old, (size + sizeof(int) - 1) / sizeof(int) * sizeof(int));
}

static void pvf_free(void *userdata, void *p)
{
    (void)userdata;
    free(p);
}

// The font library, set up as vita2d sets it, and the system default font in it
static int font_init(void)
{
    ScePvfError error = 0;
    ScePvfInitRec init = {NULL, FONT_SIZES, NULL, NULL, pvf_alloc, pvf_realloc, pvf_free};
    pvf = scePvfNewLib(&init, &error);
    if (error)
        return -1;
    scePvfSetEM(pvf, 72.0f / (10.125f * 128.0f));
    scePvfSetResolution(pvf, 128.0f, 128.0f);
    ScePvfFontStyleInfo style;
    memset(&style, 0, sizeof(style));
    style.languageCode = SCE_PVF_DEFAULT_LANGUAGE_CODE;
    style.familyCode = SCE_PVF_DEFAULT_FAMILY_CODE;
    style.style = SCE_PVF_DEFAULT_STYLE_CODE;
    pvf_index = scePvfFindOptimumFont(pvf, &style, &error);
    return error ? -1 : 0;
}

// The font at size px
static Font *font_at(int px)
{
    for (unsigned i = 0; i < font_count; i++)
        if (fonts[i]->px == px)
            return fonts[i];
    if (font_count == FONT_SIZES)
        return fonts[font_count - 1];
    ScePvfError error = 0;
    ScePvfFontId handle = scePvfOpen(pvf, pvf_index, 0, &error);
    Font *font = calloc(1, sizeof(Font));
    if (error || !font)
    {
        free(font);
        return font_count ? fonts[0] : NULL;
    }
    float points = 10.125f * (float)px * 0.72f / 10.0f;
    scePvfSetCharSize(handle, points, points);
    font->px = px;
    font->handle = handle;
    font->atlas = vita2d_create_empty_texture_format(ATLAS_W, ATLAS_H, SCE_GXM_TEXTURE_FORMAT_U8_R111);
    vita2d_texture_set_filters(font->atlas, SCE_GXM_TEXTURE_FILTER_POINT, SCE_GXM_TEXTURE_FILTER_POINT);
    fonts[font_count++] = font;
    return font;
}

// The character glyph in the font, rendered into its atlas the first time
// NULL if it has none or the atlas is full
static const Glyph *glyph_of(Font *font, unsigned character)
{
    for (unsigned i = 0; i < font->glyph_count; i++)
        if (font->glyphs[i].character == character)
            return &font->glyphs[i];
    if (!font->atlas || font->glyph_count == FONT_GLYPHS)
        return NULL;
    ScePvfCharInfo info;
    ScePvfIrect rect;
    if (scePvfGetCharInfo(font->handle, character, &info) < 0 ||
        scePvfGetCharImageRect(font->handle, character, &rect) < 0)
        return NULL;
    int w = rect.width + 2 * GLYPH_MARGIN, h = rect.height + 2 * GLYPH_MARGIN;
    // Shelves: along a row, then a new row under the tallest so far
    if (font->shelf_x + w > ATLAS_W)
    {
        font->shelf_x = 0;
        font->shelf_y += font->shelf_h;
        font->shelf_h = 0;
    }
    if (font->shelf_y + h > ATLAS_H)
        return NULL;
    int x = font->shelf_x, y = font->shelf_y;
    font->shelf_x += w;
    if (h > font->shelf_h)
        font->shelf_h = h;

    ScePvfUserImageBufferRec image;
    memset(&image, 0, sizeof(image));
    image.pixelFormat = SCE_PVF_USERIMAGE_DIRECT8;
    image.xPos64 = ((x + GLYPH_MARGIN) << 6) - info.glyphMetrics.horizontalBearingX64;
    image.yPos64 = ((y + GLYPH_MARGIN) << 6) + info.glyphMetrics.horizontalBearingY64;
    image.rect.width = ATLAS_W;
    image.rect.height = ATLAS_H;
    image.bytesPerLine = vita2d_texture_get_stride(font->atlas);
    image.buffer = (ScePvfU8 *)vita2d_texture_get_datap(font->atlas);
    if (scePvfGetCharGlyphImage(font->handle, character, &image) < 0)
        return NULL;

    Glyph *g = &font->glyphs[font->glyph_count++];
    g->character = character;
    g->x = (short)x;
    g->y = (short)y;
    g->w = (short)w;
    g->h = (short)h;
    g->left = (short)((info.glyphMetrics.horizontalBearingX64 >> 6) - GLYPH_MARGIN);
    g->top = (short)((info.glyphMetrics.horizontalBearingY64 >> 6) + GLYPH_MARGIN);
    g->advance64 = (int)info.glyphMetrics.horizontalAdvance64;
    return g;
}

// The next character of UTF-8 text, and where the one after it starts
static unsigned next_character(const char **text)
{
    const unsigned char *s = (const unsigned char *)*text;
    unsigned c = s[0];
    int extra = c >= 0xf0 ? 3 : c >= 0xe0 ? 2
                            : c >= 0xc0   ? 1
                                          : 0;
    if (extra)
        c &= 0x3f >> extra;
    s++;
    for (int i = 0; i < extra && (*s & 0xc0) == 0x80; i++)
        c = c << 6 | (*s++ & 0x3f);
    *text = (const char *)s;
    return c;
}

// Draws text with its baseline at y, if draw; returns its width
static int run_text(int x, int y, const char *s, uint32_t c, int px, int draw)
{
    Font *font = font_at(px);
    if (!font)
        return 0;
    int pen64 = x << 6;
    while (*s)
    {
        const Glyph *g = glyph_of(font, next_character(&s));
        if (!g)
            continue;
        if (draw)
            vita2d_draw_texture_tint_part(font->atlas, (float)((pen64 >> 6) + g->left), (float)(y - g->top),
                                          g->x, g->y, g->w, g->h, c);
        pen64 += g->advance64;
    }
    return ((pen64 + 32) >> 6) - x;
}

// The box the text is drawn pixels fill, from a pen at 0 on a baseline at 0: x from left to right,
// y from top to bottom (negative above the baseline)
static void ink(const char *s, int px, int *left, int *top, int *right, int *bottom)
{
    Font *font = font_at(px);
    *left = *top = 1 << 20;
    *right = *bottom = -(1 << 20);
    int pen64 = 0;
    while (font && *s)
    {
        const Glyph *g = glyph_of(font, next_character(&s));
        if (!g)
            continue;
        // The glyph without its margin
        int x0 = (pen64 >> 6) + g->left + GLYPH_MARGIN, y0 = -g->top + GLYPH_MARGIN;
        int x1 = x0 + g->w - 2 * GLYPH_MARGIN, y1 = y0 + g->h - 2 * GLYPH_MARGIN;
        if (x1 > x0 && y1 > y0)
        {
            *left = x0 < *left ? x0 : *left;
            *top = y0 < *top ? y0 : *top;
            *right = x1 > *right ? x1 : *right;
            *bottom = y1 > *bottom ? y1 : *bottom;
        }
        pen64 += g->advance64;
    }
    if (*left > *right)
        *left = *top = *right = *bottom = 0;
}

static int width(const char *s, int px)
{
    return run_text(0, 0, s, 0, px, 0);
}

// Text whose baseline is at y
static void text_on(int x, int y, const char *s, uint32_t c, int px)
{
    run_text(x, y, s, c, px, 1);
}

// Text with its top at y (its capitals start about a fifth of px lower), size px
static void text(int x, int y, const char *s, uint32_t c, int px)
{
    text_on(x, y + px * 9 / 10, s, c, px);
}

// Text cut short with "..." so it ends before right
static void text_fit(int x, int y, const char *s, uint32_t c, int px, int right)
{
    if (x + width(s, px) <= right)
    {
        text(x, y, s, c, px);
        return;
    }
    char cut[256];
    size_t n = strlen(s);
    if (n >= sizeof(cut) - 4)
        n = sizeof(cut) - 4;
    while (n > 0)
    {
        memcpy(cut, s, n);
        memcpy(cut + n, "...", 4);
        if (x + width(cut, px) <= right)
            break;
        n--;
    }
    text(x, y, cut, c, px);
}

#define GLYPH 16
#define START_HEIGHT 18
#define CHEVRON_W 18
#define CHEVRON_H 11
#define START_TEXT 12

#define LABEL_SIZE 16
#define FOOTER_HEIGHT (HEIGHT - FOOTER_TOP)

typedef enum
{
    SHAPE_CROSS,
    SHAPE_CIRCLE,
    SHAPE_TRIANGLE,
    SHAPE_SQUARE,
    SHAPE_DPAD,
    SHAPE_START,
    SHAPE_SELECT,
    SHAPE_UP,
    SHAPE_DOWN,
    SHAPE_COUNT,
} Shape;

static vita2d_texture *shapes[SHAPE_COUNT];
// The START and SELECT key caps' widths: their words, and room either side
static int start_width, select_width;

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi
                                : v;
}

// How far (x, y) is from the segment a-b
static float segment(float x, float y, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay;
    float t = clampf(((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
    float px = ax + t * dx - x, py = ay + t * dy - y;
    return sqrtf(px * px + py * py);
}

static float minf(float a, float b)
{
    return a < b ? a : b;
}

// A rounded rectangle [0, w) x [0, h) with corners of radius r: how far outside it (x, y) is
static float rounded_box(float x, float y, float w, float h, float r)
{
    float cx = clampf(x, r, w - r), cy = clampf(y, r, h - r);
    return sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)) - r;
}

static float distance(Shape shape, float x, float y, int w)
{
    const float c = GLYPH / 2.0f, line = 1.35f;
    switch (shape)
    {
    case SHAPE_CROSS:
        return minf(segment(x, y, 3.0f, 3.0f, 13.0f, 13.0f), segment(x, y, 13.0f, 3.0f, 3.0f, 13.0f)) - line - 0.15f;
    case SHAPE_CIRCLE:
        return fabsf(sqrtf((x - c) * (x - c) + (y - c) * (y - c)) - 5.9f) - line;
    case SHAPE_TRIANGLE:
    {
        const float top = 2.2f, bottom = 13.2f, left = 1.8f, right = 14.2f;
        return minf(minf(segment(x, y, c, top, left, bottom), segment(x, y, c, top, right, bottom)),
                    segment(x, y, left, bottom, right, bottom)) -
               line;
    }
    case SHAPE_SQUARE:
    {
        // The square outline: its border, inset so the line stays inside the glyph
        float d = fmaxf(fabsf(x - c), fabsf(y - c)) - 5.6f;
        return fabsf(d) - line;
    }
    case SHAPE_DPAD:
    {
        float bar = 2.3f, reach = 7.6f;
        float across = fmaxf(fabsf(x - c) - reach, fabsf(y - c) - bar);
        float down = fmaxf(fabsf(x - c) - bar, fabsf(y - c) - reach);
        return minf(across, down);
    }
    case SHAPE_START:
    case SHAPE_SELECT:
        return rounded_box(x, y, (float)w, START_HEIGHT, 4.5f);
    // The scroll marks: a chevron, CHEVRON_W x CHEVRON_H, pointing up or down
    case SHAPE_UP:
    case SHAPE_DOWN:
    {
        float tip = shape == SHAPE_UP ? 2.0f : CHEVRON_H - 2.0f, ends = shape == SHAPE_UP ? CHEVRON_H - 2.0f : 2.0f;
        return minf(segment(x, y, 2.0f, ends, CHEVRON_W / 2.0f, tip), segment(x, y, CHEVRON_W - 2.0f, ends, CHEVRON_W / 2.0f, tip)) - 1.5f;
    }
    default:
        return 1.0f;
    }
}

static vita2d_texture *make_shape(Shape shape, int w, int h)
{
    vita2d_texture *texture = vita2d_create_empty_texture((unsigned)w, (unsigned)h);
    if (!texture)
        return NULL;
    uint32_t *pixels = vita2d_texture_get_datap(texture);
    unsigned stride = vita2d_texture_get_stride(texture) / 4;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            int inside = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++)
                    inside += distance(shape, x + (sx + 0.5f) / 4.0f, y + (sy + 0.5f) / 4.0f, w) <= 0.0f;
            unsigned alpha = (unsigned)(inside * 255 / 16);
            // White, its coverage in alpha (0xAABBGGRR)
            pixels[y * stride + x] = alpha << 24 | 0x00ffffffu;
        }
    return texture;
}

static void make_shapes(void)
{
    start_width = width("START", START_TEXT) + 12;
    select_width = width("SELECT", START_TEXT) + 12;
    for (int i = 0; i < SHAPE_COUNT; i++)
        shapes[i] = i == SHAPE_START                   ? make_shape(SHAPE_START, start_width, START_HEIGHT)
                    : i == SHAPE_SELECT                ? make_shape(SHAPE_SELECT, select_width, START_HEIGHT)
                    : i == SHAPE_UP || i == SHAPE_DOWN ? make_shape((Shape)i, CHEVRON_W, CHEVRON_H)
                                                       : make_shape((Shape)i, GLYPH, GLYPH);
}

static int glyph_width(UiGlyph g)
{
    return g == UI_GLYPH_START ? start_width + 7 : g == UI_GLYPH_SELECT ? select_width + 7 : GLYPH + 6;
}

// A symbol at x, y: a 16-pixel square, or the START or SELECT key cap, which is 18 pixels tall and starts a pixel
// higher
static void glyph(int x, int y, UiGlyph g)
{
    Shape shape;
    switch (g)
    {
    case UI_GLYPH_CONFIRM:
        shape = circle_confirms ? SHAPE_CIRCLE : SHAPE_CROSS;
        break;
    case UI_GLYPH_BACK:
        shape = circle_confirms ? SHAPE_CROSS : SHAPE_CIRCLE;
        break;
    case UI_GLYPH_TRIANGLE:
        shape = SHAPE_TRIANGLE;
        break;
    case UI_GLYPH_SQUARE:
        shape = SHAPE_SQUARE;
        break;
    case UI_GLYPH_DPAD:
        shape = SHAPE_DPAD;
        break;
    case UI_GLYPH_START:
        shape = SHAPE_START;
        break;
    case UI_GLYPH_SELECT:
        shape = SHAPE_SELECT;
        break;
    default:
        return;
    }
    if (!shapes[shape])
        return;
    if (shape == SHAPE_START || shape == SHAPE_SELECT)
    {
        const char *word = shape == SHAPE_START ? "START" : "SELECT";
        int cap_width = shape == SHAPE_START ? start_width : select_width;
        vita2d_draw_texture_tint(shapes[shape], (float)x, (float)(y - 1), white);
        // The word on the cap, its drawn pixels in the cap middle
        int left, top, right, bottom;
        ink(word, START_TEXT, &left, &top, &right, &bottom);
        int pen = x + (cap_width - (right - left)) / 2 - left;
        int baseline = y - 1 + (START_HEIGHT - (bottom - top)) / 2 - top;
        text_on(pen, baseline, word, panel, START_TEXT);
        return;
    }
    vita2d_draw_texture_tint(shapes[shape], (float)x, (float)y, white);
}

// The controls in a strip from top, height tall: symbols and words centred on its middle line
static void hints(int x, int top, int height, const UiHint *list, unsigned count)
{
    const int middle2 = 2 * top + height;
    // The words capitals centred: they're about 0.72 of the size tall, and drawn from the baseline
    const int baseline = (middle2 + LABEL_SIZE * 72 / 100 + 1) / 2;
    for (unsigned i = 0; i < count; i++)
    {
        if (list[i].glyph != UI_GLYPH_NONE)
        {
            // START and SELECT caps are two pixels taller than the symbols, and glyph() draws them a pixel higher
            glyph(x, (middle2 - GLYPH) / 2, list[i].glyph);
            x += glyph_width(list[i].glyph);
        }
        text_on(x, baseline, list[i].label, white, LABEL_SIZE);
        x += width(list[i].label, LABEL_SIZE) + 30;
    }
}

static void header(void)
{
    text(28, 17, "Patchwork", white, 32);
    int left = 28 + width("Patchwork", 32) + 10;
    text(left, 31, "for LittleBigPlanet PS Vita", muted, 17);
    text(30, 58, "Version " PATCHWORK_APP_VERSION, faded, 15);
}

#define CARD_HEIGHT 54
#define CARD_STEP 60
#define HEADING_STEP 32

static int item_step(const UiItem *item)
{
    return item->heading ? HEADING_STEP : CARD_STEP;
}

// How tall items first to last are on screen, the last one gap aside
static int span(const UiItem *items, unsigned first, unsigned last)
{
    int h = 0;
    for (unsigned i = first; i <= last; i++)
        h += item_step(&items[i]);
    return h - (items[last].heading ? 0 : CARD_STEP - CARD_HEIGHT);
}

// The menu cards from top down, scrolled so the selected one shows
static void menu(const UiItem *items, unsigned count, unsigned selected, int top)
{
    if (!count)
        return;
    const int room = MENU_BOTTOM - top;
    unsigned first = 0;
    // Down as far as the selected one needs, and the one after it when there's one
    unsigned want = selected + 1 < count ? selected + 1 : selected;
    while (first < selected && span(items, first, want) > room)
        first++;
    // A heading stays with the items under it
    if (first > 0 && items[first - 1].heading && span(items, first - 1, want) <= room)
        first--;

    int y = top;
    unsigned i = first;
    for (; i < count && y + (items[i].heading ? HEADING_STEP : CARD_HEIGHT) <= MENU_BOTTOM; y += item_step(&items[i]), i++)
    {
        const UiItem *item = &items[i];
        if (item->heading)
        {
            text(32, y + 10, item->label, muted, 16);
            rect(32 + width(item->label, 16) + 14, y + 19, 900 - width(item->label, 16) - 18, 1, highlight);
            continue;
        }
        int on = i == selected;
        card(28, y, 904, CARD_HEIGHT, on ? highlight : panel);
        if (on)
            rect(28, y + 12, 4, CARD_HEIGHT - 24, blue);
        const int label_y = y + 5;
        text(48, label_y, item->label, on ? white : muted, 20);
        int x = 48 + width(item->label, 20) + 16;
        if (item->choice)
        {
            uint32_t arrows = on ? blue : dim_blue;
            if (!item->choice_first)
                text(x, label_y + 2, "<", arrows, 16);
            x += width("<  ", 16);
            text(x, label_y, item->choice, tone(item->choice_tone, arrows), 20);
            x += width(item->choice, 20);
            if (!item->choice_last)
                text(x + width("  ", 16), label_y + 2, ">", arrows, 16);
        }
        else if (item->value)
            text_fit(x, label_y + 3, item->value, on ? blue : dim_blue, 17, 912);
        if (item->description)
            text_fit(48, y + 30, item->description, tone(item->description_tone, faded), 15, 912);
    }
    // Where the list goes on out of sight: chevrons in the margin right of the cards, at its ends
    const float mark_x = 932 + (WIDTH - 932 - CHEVRON_W) / 2.0f;
    if (first > 0 && shapes[SHAPE_UP])
        vita2d_draw_texture_tint(shapes[SHAPE_UP], mark_x, (float)top + 4, blue);
    if (i < count && shapes[SHAPE_DOWN])
        vita2d_draw_texture_tint(shapes[SHAPE_DOWN], mark_x, (float)(y - (CARD_STEP - CARD_HEIGHT)) - CHEVRON_H - 4, blue);
}

// The popup's text from y, in a column w wide at x: broken into lines at spaces, a line starting "- "
// a bullet (its wrapped lines indented under its words), an empty line a half-line gap. Drawn if
// draw; returns how tall it is
static int popup_text(const char *at, int x, int y, int w, int draw)
{
    const int line_height = 24, bullet_indent = 18;
    int line_y = y;
    int indent = 0;
    while (*at)
    {
        if (*at == '\n')
        {
            // An empty line: a gap
            line_y += line_height / 2;
            at++;
            indent = 0;
            continue;
        }
        if (at[0] == '-' && at[1] == ' ')
        {
            if (draw)
                vita2d_draw_fill_circle((float)(x + 6), (float)(line_y + 16 * 9 / 10 - 5), 2.5f, muted);
            indent = bullet_indent;
            at += 2;
        }
        char line[200];
        size_t n = 0, fits = 0;
        while (at[n] && at[n] != '\n' && n < sizeof(line) - 1)
        {
            line[n] = at[n];
            line[n + 1] = '\0';
            if (width(line, 16) > w - indent)
                break;
            n++;
            if (!at[n] || at[n] == ' ' || at[n] == '\n')
                fits = n;
        }
        if (!fits)
            fits = n ? n : 1;
        memcpy(line, at, fits);
        line[fits] = '\0';
        if (draw)
            text(x + indent, line_y, line, muted, 16);
        at += fits;
        while (*at == ' ')
            at++;
        // The line's end: the next starts a new line, and ends a bullet
        if (*at == '\n')
        {
            at++;
            indent = 0;
        }
        line_y += line_height;
    }
    return line_y - y;
}

static void popup(const UiScreen *s)
{
    rect(0, 0, WIDTH, HEIGHT, shade);
    const char *body = s->popup_text ? s->popup_text : "";
    const int w = 640, x = (WIDTH - w) / 2;
    // As tall as its text, between the title and the buttons
    int h = 62 + popup_text(body, 0, 0, w - 56, 0) + 50;
    if (h < 190)
        h = 190;
    if (h > FOOTER_TOP - 20)
        h = FOOTER_TOP - 20;
    const int y = (HEIGHT - h) / 2 - 20 < 10 ? 10 : (HEIGHT - h) / 2 - 20;
    card(x, y, w, h, panel);
    text_fit(x + 28, y + 22, s->popup_title, white, 22, x + w - 28);
    popup_text(body, x + 28, y + 62, w - 56, 1);
    hints(x + 28, y + h - 44, FOOTER_HEIGHT, s->popup_hints, s->popup_hint_count);
}

void ui_draw(const UiScreen *s)
{
    vita2d_start_drawing();
    vita2d_clear_screen();
    header();
    int y = 92;
    if (s->title)
    {
        text(28, y, s->title, white, 22);
        if (s->note)
        {
            // Right-aligned: the words, the symbol and the words after it
            const char *after = s->note_after ? s->note_after : "";
            int symbol = s->note_glyph != UI_GLYPH_NONE ? glyph_width(s->note_glyph) + 4 : 0;
            int x = 932 - width(s->note, 15) - symbol - width(after, 15);
            uint32_t c = tone(s->note_tone, muted);
            text(x, y + 6, s->note, c, 15);
            x += width(s->note, 15);
            if (symbol)
            {
                // The symbol middle on the words capitals: they're about 0.72 of the size tall
                glyph(x + 4, y + 6 + 15 * 9 / 10 - 15 * 36 / 100 - GLYPH / 2, s->note_glyph);
                x += symbol;
            }
            text(x, y + 6, after, c, 15);
        }
        y += 36;
    }
    if (s->warning_title)
    {
        card(28, y, 904, 58, panel);
        rect(28, y + 12, 4, 34, orange);
        text(48, y + 6, s->warning_title, orange, 19);
        text_fit(48, y + 32, s->warning_text ? s->warning_text : "", muted, 15, 912);
        y += 68;
    }
    menu(s->items, s->count, s->selected, y);
    rect(0, FOOTER_TOP, WIDTH, HEIGHT - FOOTER_TOP, panel);
    hints(28, FOOTER_TOP, FOOTER_HEIGHT, s->hints, s->hint_count);
    if (s->popup_title)
        popup(s);
    vita2d_end_drawing();
    vita2d_common_dialog_update();
    vita2d_swap_buffers();
}
