#ifndef PATCHWORK_APP_UI_H
#define PATCHWORK_APP_UI_H

#include <stdint.h>

typedef enum
{
    UI_TONE_USUAL,
    UI_TONE_GREEN,
    UI_TONE_ORANGE,
    UI_TONE_RED,
    UI_TONE_FADED,
} UiTone;

typedef struct
{
    const char *label;
    // Under the label, small; NULL for none
    const char *description;
    UiTone description_tone;
    // What Left and Right choose ("On"), between arrows after the label; NULL for none
    const char *choice;
    UiTone choice_tone;
    int choice_first, choice_last;
    // A value shown after the label instead (a join key); NULL for none
    const char *value;
    // A heading over the items after it: label alone, small, never selected
    int heading;
} UiItem;

typedef enum
{
    UI_GLYPH_NONE,
    UI_GLYPH_CONFIRM,
    UI_GLYPH_BACK,
    UI_GLYPH_TRIANGLE,
    UI_GLYPH_SQUARE,
    UI_GLYPH_DPAD,
    UI_GLYPH_START,
    UI_GLYPH_SELECT,
} UiGlyph;

typedef struct
{
    UiGlyph glyph;
    const char *label;
} UiHint;

typedef struct
{
    // The screen's title under the header, and a note at its right; NULL for none. A note may have a
    // control's symbol in it, between note and note_after, and a colour (a warning's orange)
    const char *title, *note;
    UiGlyph note_glyph;
    const char *note_after;
    UiTone note_tone;
    // A warning card above the menu; NULL for none
    const char *warning_title, *warning_text;
    const UiItem *items;
    unsigned count, selected;
    const UiHint *hints;
    unsigned hint_count;
    // A message card over everything (a question, or what just happened); NULL for none
    const char *popup_title, *popup_text;
    const UiHint *popup_hints;
    unsigned popup_hint_count;
} UiScreen;

int ui_init(void);
void ui_set_circle_confirms(int circle_confirms);
// Draws the screen, and the system's dialog over it while one is open
void ui_draw(const UiScreen *screen);

#endif
