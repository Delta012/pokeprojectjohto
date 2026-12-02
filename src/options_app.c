#include "options_app.h"

#include <nitro/spi/ARM9/pm.h>

#include "global.h"

#include "constants/species.h"

#include "data/resdat.naix"
#include "msgdata/msg.naix"
#include "msgdata/msg/msg_0045.h"

#include "bg_window.h"
#include "font.h"
#include "gf_gfx_loader.h"
#include "menu_input_state.h"
#include "msgdata.h"
#include "options.h"
#include "render_text.h"
#include "render_window.h"
#include "screen_fade.h"
#include "sound.h"
#include "sprite.h"
#include "sprite_system.h"
#include "system.h"
#include "touchscreen.h"
#include "sound_playback.h"
#include "sound_system.h"
#include "wireless_status_icon.h"
#include "vram_transfer_manager.h"



typedef struct OptionsApp_MenuEntry {
    u16 numStrings;
    u16 value;
    String *strings[20];
} OptionsApp_MenuEntry;

enum {
    MENU_ENTRY_TEXT_SPEED,
    MENU_ENTRY_BATTLE_SCENE,
    MENU_ENTRY_BATTLE_STYLE,
    MENU_ENTRY_SOUND_METHOD,
    MENU_ENTRY_FRAME,
    // Added settings. Exp Share/Exp Mode drive the exp system (battle code).
    // Button Mode was removed entirely from this overlay.
    MENU_ENTRY_3D_CAMERA,
    MENU_ENTRY_AUTOSAVE,
    MENU_ENTRY_SEND_TO_BOXES,
    MENU_ENTRY_GIVE_NICKNAMES,
    MENU_ENTRY_EXP_SHARE,
    MENU_ENTRY_EXP_MODE,
    MENU_ENTRY_BGM_VOLUME,
    MENU_ENTRY_SFX_VOLUME,
    MENU_ENTRY_CRIES_VOLUME,
    MENU_ENTRY_STEP_VOLUME,
    MENU_ENTRY_GB_SOUNDS,
    MENU_ENTRY_6,

    MENU_ENTRY_COUNT,

    MENU_ENTRY_NONE = MENU_ENTRY_COUNT, // fresh open: nothing under the cursor
};

// Fixed row slots: window rows, backdrop bands, arrow sprite pairs.
// Not the menu entry count (MENU_ENTRY_6 is just the button-row sentinel).
#define OPTION_ROW_COUNT 6

typedef struct OptionsApp_Data {
    enum HeapID heapID;
    u32 exitState;
    u32 setupAndFreeState;
    u32 fadeUnused; // unused, game writes 0 here when it's about to start a fade, but never reads from here
    u32 exitChoice : 2;
    u32 currentMenuEntryId : 5; // MENU_ENTRY_NONE when nothing is selected
    u32 optionPage : 2; // active category tab page
    u32 closeConfirmPending : 1; // Yes/No prompt before leaving without saving
    u32 unk10_10 : 11; // unused
    u32 reloadFrameGfx : 1;
    u32 unk10_22 : 10; // unused
    BgConfig *bgConfig;
    Options options;
    Options *playerOptionsUnused; // unused copy of playerOptions
    MenuInputStateMgr *menuInputPtr;
    Options *playerOptions;
    MsgData *msgData;
    u8 filler2C[0x8];
    union {
        Window asArray[7];
        struct {
            Window optionsTitle;
            Window selectedOption;
            Window frameAndTextSpeedTest;
            Window quitButton;
            Window confirmButton;
            Window categoryTabs;
            Window resetButton;
        };
    } windows;
    OptionsApp_MenuEntry menuEntries[MENU_ENTRY_COUNT];
    u8 savedValues[MENU_ENTRY_COUNT]; // values when the menu opened (or Reset wrote)
    SpriteSystem *spriteRenderer;
    SpriteManager *spriteGfxHandler;
    Sprite *sprites[16];
    u8 filler308[20];
    u32 menuInputState;
    u8 textPrinter;
    String *bandText;    // wrapped full text of the help band
    String *bandVisible; // the two-line slice currently shown (printer reads it while typing)
    u16 bandScrollLine;  // index of the first visible line within bandText
    u16 bandLineCount;   // total wrapped lines of bandText
    u16 bandScrollTimer; // frames until the band advances one line
    u16 bandScrollFrame; // 1..16 while the band pixels slide, 0 when idle
    u8 *bandScratch;     // pixel copy of the visible lines, slide source
    u8 bandPreviewTyped; // Text Speed preview already typed on this print
} OptionsApp_Data; // size: 0x634

// How far left each row's value erase band reaches, from the stock base x 108.
// Labels are centred on 181 and start no earlier than x 140, so only Frame
// still needs its wider stock band.
static const s8 sOptionsApp_ClearRectXOffsets[MENU_ENTRY_COUNT] = {
    0,
    0,
    0,
    0,
    -0x10, // Frame: wider stock erase band
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
};

static const u32 sOptionsAppBgLayers[5] = {
    GF_BG_LYR_MAIN_0,
    GF_BG_LYR_MAIN_1,
    GF_BG_LYR_MAIN_2,
    GF_BG_LYR_SUB_0,
    GF_BG_LYR_SUB_1,
};

static const int sNumChoicesPerMenuEntry[MENU_ENTRY_COUNT] = {
    6, 2, 2, 2, 20,
    2, // 3D Camera
    2, // Autosave
    2, // Send to Boxes
    2, // Give Nicknames
    2, // Exp Share
    2, // Exp Mode
    11, // Background Music volume, 0-10
    11, // Sound Effects volume, 0-10
    11, // Pokémon Cries volume, 0-10
    11, // Step Effects volume, 0-10
    2,  // GB Sounds
    2,  // button-row carousel: Reset / Confirm / Close
};

// Cursor border (GF_BG_LYR_MAIN_0 vertical scroll) per row slot, top to
// bottom; pages index by slot, not by menu entry. Stock offsets were
// -8..-128; +1 here matches the screen-wide 1 px shift.
static const int sOptionRowBorderYCoords[OPTION_ROW_COUNT] = {
    -7, -31, -55, -79, -103, -127
};

// Centre x of a row's carousel value label, window-local pixels: the stock
// value position from the original FRAME row, which every added row shares.
#define OPTION_CHOICE_LABEL_CENTER_X 174

// The options backdrop (NARC_a_0_7_2 member 17 -> GF_BG_LYR_MAIN_2) bakes
// three empty tab squares into the title band right of "Settings", at screen
// x 64-119, 128-183 and 192-247 (y 0-23). The categoryTabs window starts at
// screen x 64 (tile 8), so the square centres are window-local x 28, 92, 156.
static const u16 sCategoryTabLabelXCoords[3] = { 28, 92, 156 };
static const u16 sCategoryTabMsgIds[3] = {
    msg_0045_00063, // General
    msg_0045_00064, // Battle
    msg_0045_00065, // Audio
};

// Row-label msg ids, indexed by menu entry id (MENU_ENTRY_6 excluded).
static const u16 sOptionEntryLabelMsgIds[MENU_ENTRY_6] = {
    msg_0045_00001, // Text Speed
    msg_0045_00002, // Battle Animations
    msg_0045_00003, // Battle Style
    msg_0045_00004, // Sound Output
    msg_0045_00006, // Frame Type
    msg_0045_00066, // 3D Camera
    msg_0045_00067, // Autosave
    msg_0045_00068, // Send to Boxes
    msg_0045_00069, // Give Nicknames
    msg_0045_00070, // Exp Share
    msg_0045_00071, // Exp Mode
    msg_0045_00072, // Background Music
    msg_0045_00073, // Sound Effects
    msg_0045_00074, // Pokémon Cries
    msg_0045_00098, // Step Effects
    msg_0045_00078, // GB Sounds
};

// Explanations shown on the top-screen help band for the row the cursor
// rests on, indexed by menu entry id (the button row clears the band).
static const u16 sOptionEntryDescriptionMsgIds[MENU_ENTRY_6] = {
    msg_0045_00079, // Text Speed
    msg_0045_00080, // Battle Animations
    msg_0045_00081, // Battle Style
    msg_0045_00082, // Sound Output
    msg_0045_00083, // Frame Type
    msg_0045_00084, // 3D Camera
    msg_0045_00085, // Autosave
    msg_0045_00086, // Send to Boxes
    msg_0045_00087, // Give Nicknames
    msg_0045_00088, // Exp Share
    msg_0045_00089, // Exp Mode
    msg_0045_00090, // Background Music
    msg_0045_00091, // Sound Effects
    msg_0045_00092, // Pokémon Cries
    msg_0045_00099, // Step Effects
    msg_0045_00093, // GB Sounds
};

// Option pages, one per title-band tab; tapping a tab shows that page's rows
// in the top-down row slots. The Confirm/Quit buttons are sprite-based and
// sit below the row window, so they are visible on every page.
static const u8 sOptionPageRowCounts[NELEMS(sCategoryTabMsgIds)] = { 6, 4, 6 };
static const u8 sOptionPageEntries[NELEMS(sCategoryTabMsgIds)][OPTION_ROW_COUNT] = {
    { MENU_ENTRY_TEXT_SPEED, MENU_ENTRY_3D_CAMERA, MENU_ENTRY_AUTOSAVE,
      MENU_ENTRY_SEND_TO_BOXES, MENU_ENTRY_GIVE_NICKNAMES, MENU_ENTRY_FRAME },
    { MENU_ENTRY_BATTLE_SCENE, MENU_ENTRY_BATTLE_STYLE,
      MENU_ENTRY_EXP_SHARE, MENU_ENTRY_EXP_MODE },
    { MENU_ENTRY_SOUND_METHOD, MENU_ENTRY_BGM_VOLUME,
      MENU_ENTRY_SFX_VOLUME, MENU_ENTRY_CRIES_VOLUME, MENU_ENTRY_STEP_VOLUME,
      MENU_ENTRY_GB_SOUNDS },
};

// Text Speed's carousel slots in display order. The stored option value keeps
// the stock meanings (0 = slow, 1 = medium, 2 = fast) so old saves load
// unchanged, with 3 = very slow, 4 = very fast and 5 = ultra fast added.
static const u16 sTextSpeedChoiceMsgIds[6] = {
    msg_0045_00060, // VERY SLOW
    msg_0045_00009, // SLOW
    msg_0045_00010, // MEDIUM
    msg_0045_00011, // FAST
    msg_0045_00061, // VERY FAST
    msg_0045_00062, // ULTRA FAST
};
static const u8 sTextSpeedChoiceRawValues[6] = { 3, 0, 1, 2, 4, 5 };
static const u8 sTextSpeedRawToChoice[6] = { 1, 2, 3, 0, 4, 5 };

// Value strings for the added settings, indexed by (entry - first added
// entry). Stock rows are reused where possible: On/Off, Exp Mode's
// "Normal", volumes' "1".."10"; the new rows supply "Deferred" and "0".
static const u16 sExtraEntryChoiceMsgIds[MENU_ENTRY_6 - MENU_ENTRY_3D_CAMERA][11] = {
    { msg_0045_00013, msg_0045_00012 }, // 3D Camera: Off, On
    { msg_0045_00013, msg_0045_00012 }, // Autosave: Off, On
    { msg_0045_00013, msg_0045_00012 }, // Send to Boxes: Off, On
    { msg_0045_00013, msg_0045_00012 }, // Give Nicknames: Off, On
    { msg_0045_00013, msg_0045_00012 }, // Exp Share: Off, On
    { msg_0045_00018, msg_0045_00075 }, // Exp Mode: Normal, Deferred
    { msg_0045_00076, msg_0045_00020, msg_0045_00021, msg_0045_00022, msg_0045_00023, msg_0045_00024, msg_0045_00025, msg_0045_00026, msg_0045_00027, msg_0045_00028, msg_0045_00029 }, // 0..10
    { msg_0045_00076, msg_0045_00020, msg_0045_00021, msg_0045_00022, msg_0045_00023, msg_0045_00024, msg_0045_00025, msg_0045_00026, msg_0045_00027, msg_0045_00028, msg_0045_00029 }, // 0..10
    { msg_0045_00076, msg_0045_00020, msg_0045_00021, msg_0045_00022, msg_0045_00023, msg_0045_00024, msg_0045_00025, msg_0045_00026, msg_0045_00027, msg_0045_00028, msg_0045_00029 }, // 0..10
    { msg_0045_00076, msg_0045_00020, msg_0045_00021, msg_0045_00022, msg_0045_00023, msg_0045_00024, msg_0045_00025, msg_0045_00026, msg_0045_00027, msg_0045_00028, msg_0045_00029 }, // Step Effects: 0..10
    { msg_0045_00013, msg_0045_00012 }, // GB Sounds: Off, On
};

static const TouchscreenHitbox sOptionsAppTouchscreenHitboxes[20] = {
    { .rect = { .top = 26, .bottom = 46, .left = 114, .right = 153 } },
    { .rect = { .top = 26, .bottom = 46, .left = 160, .right = 200 } },
    { .rect = { .top = 26, .bottom = 46, .left = 209, .right = 249 } },
    { .rect = { .top = 50, .bottom = 70, .left = 114, .right = 153 } },
    { .rect = { .top = 50, .bottom = 70, .left = 209, .right = 249 } },
    { .rect = { .top = 74, .bottom = 93, .left = 114, .right = 153 } },
    { .rect = { .top = 74, .bottom = 93, .left = 209, .right = 249 } },
    { .rect = { .top = 98, .bottom = 117, .left = 114, .right = 153 } },
    { .rect = { .top = 98, .bottom = 117, .left = 209, .right = 249 } },
    { .rect = { .top = 122, .bottom = 142, .left = 114, .right = 153 } },
    { .rect = { .top = 122, .bottom = 142, .left = 209, .right = 249 } },
    { .rect = { .top = 146, .bottom = 166, .left = 112, .right = 152 } },
    { .rect = { .top = 146, .bottom = 166, .left = 209, .right = 254 } },
    { .rect = { .top = 172, .bottom = 191, .left = 128, .right = 180 } },
    { .rect = { .top = 172, .bottom = 191, .left = 183, .right = 255 } },
    { .rect = { .top = 0, .bottom = 23, .left = 64, .right = 119 } },   // General tab
    { .rect = { .top = 0, .bottom = 23, .left = 128, .right = 183 } },  // Battle tab
    { .rect = { .top = 0, .bottom = 23, .left = 192, .right = 247 } },  // Audio tab
    { .rect = { .top = 172, .bottom = 191, .left = 4, .right = 68 } },  // Reset button
    { TOUCHSCREEN_RECTLIST_END },
};

// Hitboxes 0-12 (carousel arrows) map to {row slot, side}; the entry behind
// a slot depends on the active page. Indexes 13-19 (Confirm, Quit, the three
// tabs, Reset) are matched directly in OptionsApp_HandleInput.
static const u32 sOptionsAppHitboxRowSides[13][2] = {
    { 0, 3 },
    { 0, 4 },
    { 0, 4 },
    { 1, 3 },
    { 1, 4 },
    { 2, 3 },
    { 2, 4 },
    { 3, 3 },
    { 3, 4 },
    { 4, 3 },
    { 4, 4 },
    { 5, 3 },
    { 5, 4 },
};

static const UnmanagedSpriteTemplate sOptionsAppSpriteTemplates[16] = {
    {
     .resourceSet = 0,
     .x = 112,
     .y = 23,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 0,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
     },
    {
     .resourceSet = 1,
     .x = 117,
     .y = 47,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 0,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
     },
    {
     .resourceSet = 1,
     .x = 117,
     .y = 71,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 0,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
     },
    {
     .resourceSet = 1,
     .x = 117,
     .y = 95,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 0,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
     },
    {
     .resourceSet = 1,
     .x = 117,
     .y = 119,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 0,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
     },
    {
     .resourceSet = 1,
     .x = 117,
     .y = 143,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 0,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
     },
    {
     .resourceSet = 2,
     .x = 214,
     .y = 143,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 0,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
     },
    {
     .resourceSet = 3,
     .x = 188,
     .y = 169,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 1,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
     },
    {
     .resourceSet = 3,
     .x = 116,
     .y = 169,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 1,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
    },
    {
     .resourceSet = 1,
     .x = 117,
     .y = 23,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 0,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
    },
    {
     .resourceSet = 2,
     .x = 214,
     .y = 23,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 0,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
    },
    {
     .resourceSet = 2,
     .x = 214,
     .y = 47,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 0,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
    },
    {
     .resourceSet = 2,
     .x = 214,
     .y = 71,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 0,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
    },
    {
     .resourceSet = 2,
     .x = 214,
     .y = 95,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 0,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
    },
    {
     .resourceSet = 2,
     .x = 214,
     .y = 119,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 0,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
    },
    {
     .resourceSet = 3,
     .x = 4,
     .y = 169,
     .z = 0,
     .animation = 0,
     .drawPriority = 1,
     .pal = 1,
     .vram = NNS_G2D_VRAM_TYPE_2DMAIN,
     .paletteMode = 0,
     .unk_1C = 0,
     .unk_20 = 0,
     .unk_24 = 0,
    },
};

// Carousel arrow sprite slots per row slot (templates sit at fixed screen
// y 23, 47, ... 143): {left, right}. Row slot < page row count is visible;
// empty rows hide their arrows.
static const s8 sRowArrowSprites[OPTION_ROW_COUNT][2] = {
    { 9,  10 }, // row y 23
    { 1,  11 }, // row y 47
    { 2,  12 }, // row y 71
    { 3,  13 }, // row y 95
    { 4,  14 }, // row y 119
    { 5,  6 },  // row y 143
};

static void OptionsApp_SetupGraphicsBanks(void);
static void OptionsApp_OnVBlank(OptionsApp_Data *data);
static BOOL OptionsApp_Setup(OptionsApp_Data *data);
static BOOL OptionsApp_Free(OptionsApp_Data *data);
static void OptionsApp_SetupBgConfig(OptionsApp_Data *data);
static void OptionsApp_FreeBgConfig(OptionsApp_Data *data);
static void OptionsApp_SetupGraphicsData(OptionsApp_Data *data);
static void OptionsApp_FreeGraphicsDummy(OptionsApp_Data *data);
static void OptionsApp_SetupWindows(OptionsApp_Data *data);
static void OptionsApp_FreeWindows(OptionsApp_Data *data);
static void OptionsApp_PrintSelectionDescription(OptionsApp_Data *data);
static void OptionsApp_RefreshBand(OptionsApp_Data *data);
static void OptionsApp_UpdateBandScroll(OptionsApp_Data *data);
static void OptionsApp_PrintButtonLabels(OptionsApp_Data *data);
static void OptionsApp_BeginCloseConfirm(OptionsApp_Data *data);
static void OptionsApp_CancelCloseConfirm(OptionsApp_Data *data);
static void OptionsApp_SetupInterfaceText(OptionsApp_Data *data);
static void OptionsApp_LoadMenuEntriesData(OptionsApp_Data *data);
static void OptionsApp_SnapshotValues(OptionsApp_Data *data);
static BOOL OptionsApp_HasPendingChanges(const OptionsApp_Data *data);
static void OptionsApp_UpdateMenuEntry(OptionsApp_Data *data, u16 menuEntryId);
static BOOL OptionsApp_UpdateMenuEntryCarousel(OptionsApp_Data *data, u32 menuEntryId, OptionsApp_MenuEntry *menuEntry, s32 offset);
static void OptionsApp_HandleKeyInput(OptionsApp_Data *data, OptionsApp_MenuEntry *menuEntry);
static void OptionsApp_HandleInput(OptionsApp_Data *data);
static void OptionsApp_UpdateSelectionHighlight(OptionsApp_Data *data, u32 menuEntryId);
static void OptionsApp_HideBorderOnConfirmRow(OptionsApp_Data *data);
static int OptionsApp_GetEntrySlot(const OptionsApp_Data *data, u32 menuEntryId);
static void OptionsApp_PrintOptionRowLabels(OptionsApp_Data *data);
static void OptionsApp_UpdateCategoryTabLabels(OptionsApp_Data *data);
static void OptionsApp_UpdateRowArrowVisibility(OptionsApp_Data *data);
static void OptionsApp_MoveSelectionCursor(OptionsApp_Data *data, s32 direction);
static void OptionsApp_SwitchOptionPage(OptionsApp_Data *data, u32 page);
static void OptionsApp_ResetToDefaults(OptionsApp_Data *data);
static void OptionsApp_SetupSpriteRenderer(OptionsApp_Data *data);
static void OptionsApp_FreeSpriteRenderer(OptionsApp_Data *data);
static void OptionsApp_SetupSprites(OptionsApp_Data *data);
static BOOL OptionsApp_ConfirmAndQuitButtonsAreDoneAnimating(OptionsApp_Data *data);

BOOL OptionsMenu_Init(OverlayManager *manager, int *state) {
    OptionsApp_Args *args = OverlayManager_GetArgs(manager);
    Heap_Create(HEAP_ID_3, HEAP_ID_OPTIONS_APP, 0x30000);

    OptionsApp_Data *data = OverlayManager_CreateAndGetData(manager, sizeof(OptionsApp_Data), HEAP_ID_OPTIONS_APP);
    memset(data, 0, sizeof(OptionsApp_Data));

    data->options.textSpeed = Options_GetTextSpeed(args->options);
    data->options.battleScene = Options_GetBattleScene(args->options);
    data->options.battleStyle = Options_GetBattleStyle(args->options);
    data->options.soundMethod = Options_GetSoundMethod(args->options);
    data->options.frame = Options_GetFrame(args->options);
    data->options.camera3D = Options_GetCamera3D(args->options);
    data->options.autosave = Options_GetAutosave(args->options);
    data->options.sendToBoxes = Options_GetSendToBoxes(args->options);
    data->options.giveNicknames = Options_GetGiveNicknames(args->options);
    data->options.expShare = Options_GetExpShare(args->options);
    data->options.expMode = Options_GetExpMode(args->options);
    data->options.bgmVolume = Options_GetBgmVolume(args->options);
    data->options.sfxVolume = Options_GetSfxVolume(args->options);
    data->options.criesVolume = Options_GetCriesVolume(args->options);
    data->options.gbSounds = Options_GetGBSounds(args->options);
    data->options.stepVolume = Options_GetStepVolume(args->options);

    data->menuInputPtr = args->menuInputStateMgr;
    data->currentMenuEntryId = MENU_ENTRY_NONE;
    data->playerOptionsUnused = args->options;
    data->heapID = HEAP_ID_OPTIONS_APP;
    data->playerOptions = args->options;
    data->menuInputState = MenuInputStateMgr_GetState(data->menuInputPtr);
    data->bandText = String_New(160, data->heapID);
    data->bandVisible = String_New(160, data->heapID);
    data->bandScratch = Heap_Alloc(data->heapID, 27 * 4 * 32); // 4bpp, 216x32 px
    if (data->bandScratch != NULL) {
        memset(data->bandScratch, 0, 27 * 4 * 32);
    }

    TextFlags_SetCanABSpeedUpPrint(FALSE);
    TextFlags_SetCanTouchSpeedUpPrint(FALSE);

    SetMasterBrightnessByColor(PM_LCD_TOP, RGB_BLACK);
    SetMasterBrightnessByColor(PM_LCD_BOTTOM, RGB_BLACK);

    return TRUE;
}

BOOL OptionsMenu_Exit(OverlayManager *manager, int *state) {
    OptionsApp_Data *data = OverlayManager_GetData(manager);

    if (data->exitChoice == 1) {
        data->options.textSpeed = sTextSpeedChoiceRawValues[data->menuEntries[MENU_ENTRY_TEXT_SPEED].value];
        data->options.battleScene = data->menuEntries[MENU_ENTRY_BATTLE_SCENE].value ^ 1;
        data->options.battleStyle = data->menuEntries[MENU_ENTRY_BATTLE_STYLE].value;
        data->options.soundMethod = data->menuEntries[MENU_ENTRY_SOUND_METHOD].value ^ 1;
        data->options.frame = data->menuEntries[MENU_ENTRY_FRAME].value;

        data->options.camera3D = data->menuEntries[MENU_ENTRY_3D_CAMERA].value ^ 1;
        data->options.autosave = data->menuEntries[MENU_ENTRY_AUTOSAVE].value ^ 1;
        data->options.sendToBoxes = data->menuEntries[MENU_ENTRY_SEND_TO_BOXES].value ^ 1;
        data->options.giveNicknames = data->menuEntries[MENU_ENTRY_GIVE_NICKNAMES].value ^ 1;
        data->options.expShare = data->menuEntries[MENU_ENTRY_EXP_SHARE].value ^ 1;
        data->options.expMode = data->menuEntries[MENU_ENTRY_EXP_MODE].value;
        data->options.bgmVolume = data->menuEntries[MENU_ENTRY_BGM_VOLUME].value;
        data->options.sfxVolume = data->menuEntries[MENU_ENTRY_SFX_VOLUME].value;
        data->options.criesVolume = data->menuEntries[MENU_ENTRY_CRIES_VOLUME].value;
        data->options.stepVolume = data->menuEntries[MENU_ENTRY_STEP_VOLUME].value;
        data->options.gbSounds = data->menuEntries[MENU_ENTRY_GB_SOUNDS].value;

        Options_SetTextSpeed(data->playerOptions, data->options.textSpeed);
        Options_SetBattleScene(data->playerOptions, data->options.battleScene);
        Options_SetBattleStyle(data->playerOptions, data->options.battleStyle);
        Options_SetSoundMethod(data->playerOptions, data->options.soundMethod);
        Options_SetFrame(data->playerOptions, data->options.frame);
        Options_SetCamera3D(data->playerOptions, data->options.camera3D);
        Options_SetAutosave(data->playerOptions, data->options.autosave);
        Options_SetSendToBoxes(data->playerOptions, data->options.sendToBoxes);
        Options_SetGiveNicknames(data->playerOptions, data->options.giveNicknames);
        Options_SetExpShare(data->playerOptions, data->options.expShare);
        Options_SetExpMode(data->playerOptions, data->options.expMode);
        Options_SetBgmVolume(data->playerOptions, data->options.bgmVolume);
        Options_SetSfxVolume(data->playerOptions, data->options.sfxVolume);
        Options_SetCriesVolume(data->playerOptions, data->options.criesVolume);
        Options_SetStepVolume(data->playerOptions, data->options.stepVolume);
        Options_SetGBSounds(data->playerOptions, data->options.gbSounds);
        Sound_SetLiveVolumes((s32)data->options.bgmVolume, (s32)data->options.sfxVolume, (s32)data->options.criesVolume, (s32)data->options.stepVolume);
    } else if (data->exitChoice == 2) {
        GF_SndSetMonoFlag(data->options.soundMethod);
        Options_SetTextSpeed(data->playerOptions, data->options.textSpeed);
        // Close without saving: push the saved levels back over any live previews
        Sound_SetLiveVolumes((s32)Options_GetBgmVolume(data->playerOptions), (s32)Options_GetSfxVolume(data->playerOptions), (s32)Options_GetCriesVolume(data->playerOptions), (s32)Options_GetStepVolume(data->playerOptions));
        SoundSys_ApplyGBSounds(Options_GetGBSounds(data->playerOptions));
    }

    TextFlags_SetCanABSpeedUpPrint(TRUE);
    TextFlags_SetCanTouchSpeedUpPrint(TRUE);

    OverlayManager_FreeData(manager);
    Heap_Destroy(data->heapID);

    return TRUE;
}

BOOL OptionsMenu_Main(OverlayManager *manager, int *state) {
    OptionsApp_Data *data = OverlayManager_GetData(manager);
    switch (data->exitState) {
    case 0:
        if (!OptionsApp_Setup(data)) {
            return FALSE;
        }

        data->fadeUnused = 0;
        BeginNormalPaletteFade(FADE_BOTH_SCREENS, FADE_TYPE_BRIGHTNESS_IN, FADE_TYPE_BRIGHTNESS_IN, RGB_BLACK, 6, 1, data->heapID);
        SpriteSystem_DrawSprites(data->spriteGfxHandler);
        break;
    case 1:
        SpriteSystem_DrawSprites(data->spriteGfxHandler);
        if (!IsPaletteFadeFinished()) {
            return FALSE;
        }
        break;
    case 2:
        if (data->exitChoice != 0) {
            SpriteSystem_DrawSprites(data->spriteGfxHandler);
            break;
        }
        OptionsApp_HandleInput(data);
        OptionsApp_UpdateBandScroll(data);
        SpriteSystem_DrawSprites(data->spriteGfxHandler);
        return FALSE;
    case 3:
        SpriteSystem_DrawSprites(data->spriteGfxHandler);
        if (!OptionsApp_ConfirmAndQuitButtonsAreDoneAnimating(data)) {
            data->fadeUnused = 0;
            BeginNormalPaletteFade(FADE_BOTH_SCREENS, FADE_TYPE_BRIGHTNESS_OUT, FADE_TYPE_BRIGHTNESS_OUT, RGB_BLACK, 6, 1, data->heapID);
            break;
        }
        return FALSE;
    case 4:
        if (TextPrinterCheckActive(data->textPrinter)) {
            RemoveTextPrinter(data->textPrinter);
        }
        if (data->bandText != NULL) {
            String_Delete(data->bandText);
            data->bandText = NULL;
        }
        if (data->bandVisible != NULL) {
            String_Delete(data->bandVisible);
            data->bandVisible = NULL;
        }
        if (data->bandScratch != NULL) {
            Heap_Free(data->bandScratch);
            data->bandScratch = NULL;
        }
        SpriteSystem_DrawSprites(data->spriteGfxHandler);
        if (!IsPaletteFadeFinished()) {
            return FALSE;
        }
        break;
    case 5:
        if (OptionsApp_Free(data)) {
            return TRUE;
        }
        return FALSE;
    }

    data->exitState++;
    return FALSE;
}

static void OptionsApp_SetupGraphicsBanks(void) {
    GraphicsBanks banks = {
        .bg = GX_VRAM_BG_128_A,
        .subbg = GX_VRAM_SUB_BG_128_C,
        .obj = GX_VRAM_OBJ_16_G,
        .subobj = GX_VRAM_SUB_OBJ_16_I,
    };
    GfGfx_SetBanks(&banks);
}

static void OptionsApp_OnVBlank(OptionsApp_Data *data) {
    if (data->reloadFrameGfx) {
        LoadUserFrameGfx2(data->bgConfig, GF_BG_LYR_SUB_1, 0x6D, 15, data->menuEntries[MENU_ENTRY_FRAME].value, data->heapID);
        data->reloadFrameGfx = FALSE;
    }

    SpriteSystem_TransferOam();
    NNS_GfdDoVramTransfer();
    DoScheduledBgGpuUpdates(data->bgConfig);
    OS_SetIrqCheckFlag(OS_IE_VBLANK);
}

static BOOL OptionsApp_Setup(OptionsApp_Data *data) {
    switch (data->setupAndFreeState) {
    case 0:
        Main_SetVBlankIntrCB(NULL, NULL);
        HBlankInterruptDisable();

        GfGfx_DisableEngineAPlanes();
        GfGfx_DisableEngineBPlanes();
        GX_SetVisiblePlane(GX_PLANEMASK_NONE);
        GXS_SetVisiblePlane(GX_PLANEMASK_NONE);

        OptionsApp_SetupGraphicsBanks();

        GX_SetDispSelect(GX_DISP_SELECT_SUB_MAIN);

        ResetVisibleHardwareWindows(PM_LCD_TOP);
        ResetVisibleHardwareWindows(PM_LCD_BOTTOM);

        OptionsApp_SetupBgConfig(data);
        OptionsApp_SetupSpriteRenderer(data);
        break;

    case 1:
        OptionsApp_SetupGraphicsData(data);
        data->msgData = NewMsgDataFromNarc(MSGDATA_LOAD_LAZY, NARC_msgdata_msg, NARC_msg_msg_0045_bin, data->heapID);
        OptionsApp_LoadMenuEntriesData(data);
        OptionsApp_SnapshotValues(data); // baseline for the "changed?" question
        break;

    case 2:
        OptionsApp_SetupWindows(data);
        OptionsApp_SetupInterfaceText(data);
        GF_CreateVramTransferManager(32, data->heapID);
        GfGfx_EngineATogglePlanes(GX_PLANEMASK_OBJ, GF_PLANE_TOGGLE_ON);
        WirelessStatusIcon_CreateIfConnected();
        OptionsApp_SetupSprites(data);
        OptionsApp_UpdateRowArrowVisibility(data);

        Main_SetVBlankIntrCB((GFIntrCB)OptionsApp_OnVBlank, data);
        data->setupAndFreeState = 0;
        // The stock code always shows the cursor band when the screen opens;
        // with nothing selected (MENU_ENTRY_NONE) it must stay hidden.
        ToggleBgLayer(GF_BG_LYR_MAIN_0, (data->currentMenuEntryId == MENU_ENTRY_NONE) ? GF_PLANE_TOGGLE_OFF : GF_PLANE_TOGGLE_ON);
        return TRUE;
    }

    data->setupAndFreeState++;
    return FALSE;
}

static BOOL OptionsApp_Free(OptionsApp_Data *data) {
    switch (data->setupAndFreeState) {
    case 0:
        GF_DestroyVramTransferManager();
        OptionsApp_FreeWindows(data);

        for (int i = 0; i < MENU_ENTRY_COUNT - 1; i++) {
            for (int j = 0; j < data->menuEntries[i].numStrings; j++) {
                String_Delete(data->menuEntries[i].strings[j]);
            }
        }

        DestroyMsgData(data->msgData);
        OptionsApp_FreeGraphicsDummy(data);
        OptionsApp_FreeBgConfig(data);
        OptionsApp_FreeSpriteRenderer(data);
        break;
    case 1:
        Main_SetVBlankIntrCB(NULL, NULL);
        HBlankInterruptDisable();
        GfGfx_DisableEngineAPlanes();
        GfGfx_DisableEngineBPlanes();
        GX_SetVisiblePlane(GX_PLANEMASK_NONE);
        GXS_SetVisiblePlane(GX_PLANEMASK_NONE);
        data->setupAndFreeState = 0;
        return TRUE;
    }

    data->setupAndFreeState++;
    return FALSE;
}

static void OptionsApp_SetupBgConfig(OptionsApp_Data *data) {
    data->bgConfig = BgConfig_Alloc(data->heapID);
    GraphicsModes modes = {
        .dispMode = GX_DISPMODE_GRAPHICS,
        .bgMode = GX_BGMODE_0,
        .subMode = GX_BGMODE_0,
        ._2d3dMode = GX_BG0_AS_2D,
    };
    SetBothScreensModesAndDisable(&modes);

    BgTemplate templates[NELEMS(sOptionsAppBgLayers)] = {
        {
         .x = 0,
         .y = 0,
         .bufferSize = 0x800,
         .baseTile = 0,
         .size = GF_BG_SCR_SIZE_256x256,
         .colorMode = GX_BG_COLORMODE_16,
         .screenBase = GX_BG_SCRBASE_0xf800,
         .charBase = GX_BG_CHARBASE_0x00000,
         .bgExtPltt = GX_BG_EXTPLTT_01,
         .priority = 0,
         .areaOver = GX_BG_AREAOVER_XLU,
         .mosaic = FALSE,
         },
        {
         .x = 0,
         .y = 0,
         .bufferSize = 0x800,
         .baseTile = 0,
         .size = GF_BG_SCR_SIZE_256x256,
         .colorMode = GX_BG_COLORMODE_16,
         .screenBase = GX_BG_SCRBASE_0xf000,
         .charBase = GX_BG_CHARBASE_0x04000,
         .bgExtPltt = GX_BG_EXTPLTT_01,
         .priority = 1,
         .areaOver = GX_BG_AREAOVER_XLU,
         .mosaic = FALSE,
         },
        {
         .x = 0,
         .y = 0,
         .bufferSize = 0x800,
         .baseTile = 0,
         .size = GF_BG_SCR_SIZE_256x256,
         .colorMode = GX_BG_COLORMODE_16,
         .screenBase = GX_BG_SCRBASE_0xe800,
         .charBase = GX_BG_CHARBASE_0x00000,
         .bgExtPltt = GX_BG_EXTPLTT_01,
         .priority = 2,
         .areaOver = GX_BG_AREAOVER_XLU,
         .mosaic = FALSE,
         },
        {
         .x = 0,
         .y = 0,
         .bufferSize = 0x800,
         .baseTile = 0,
         .size = GF_BG_SCR_SIZE_256x256,
         .colorMode = GX_BG_COLORMODE_16,
         .screenBase = GX_BG_SCRBASE_0xf800,
         .charBase = GX_BG_CHARBASE_0x00000,
         .bgExtPltt = GX_BG_EXTPLTT_01,
         .priority = 1,
         .areaOver = GX_BG_AREAOVER_XLU,
         .mosaic = FALSE,
         },
        {
         .x = 0,
         .y = 0,
         .bufferSize = 0x800,
         .baseTile = 0,
         .size = GF_BG_SCR_SIZE_256x256,
         .colorMode = GX_BG_COLORMODE_16,
         .screenBase = GX_BG_SCRBASE_0xf000,
         .charBase = GX_BG_CHARBASE_0x08000,
         .bgExtPltt = GX_BG_EXTPLTT_01,
         .priority = 0,
         .areaOver = GX_BG_AREAOVER_XLU,
         .mosaic = FALSE,
         },
    };

    for (int i = 0; i < NELEMS(sOptionsAppBgLayers); i++) {
        InitBgFromTemplate(data->bgConfig, sOptionsAppBgLayers[i], &templates[i], GF_BG_TYPE_TEXT);
        BgClearTilemapBufferAndCommit(data->bgConfig, sOptionsAppBgLayers[i]);
    }

    BG_ClearCharDataRange(GF_BG_LYR_MAIN_0, 32, 0, data->heapID);
    BG_ClearCharDataRange(GF_BG_LYR_MAIN_1, 32, 0, data->heapID);
    BG_ClearCharDataRange(GF_BG_LYR_SUB_0, 32, 0, data->heapID);
    BG_ClearCharDataRange(GF_BG_LYR_SUB_1, 32, 0, data->heapID);
}

static void OptionsApp_FreeBgConfig(OptionsApp_Data *data) {
    FreeBgTilemapBuffer(data->bgConfig, GF_BG_LYR_SUB_1);
    FreeBgTilemapBuffer(data->bgConfig, GF_BG_LYR_SUB_0);
    FreeBgTilemapBuffer(data->bgConfig, GF_BG_LYR_MAIN_2);
    FreeBgTilemapBuffer(data->bgConfig, GF_BG_LYR_MAIN_1);
    FreeBgTilemapBuffer(data->bgConfig, GF_BG_LYR_MAIN_0);
    Heap_Free(data->bgConfig);
}

static void OptionsApp_SetupGraphicsData(OptionsApp_Data *data) {
    GfGfxLoader_GXLoadPal(NARC_a_0_7_2, 3, GF_PAL_LOCATION_SUB_BG, GF_PAL_SLOT_0_OFFSET, 0x40, data->heapID);
    GfGfxLoader_LoadCharData(NARC_a_0_7_2, 8, data->bgConfig, GF_BG_LYR_SUB_0, 0, 0, FALSE, data->heapID);
    GfGfxLoader_LoadScrnData(NARC_a_0_7_2, 19, data->bgConfig, GF_BG_LYR_SUB_0, 0, 0, FALSE, data->heapID);
    GfGfxLoader_GXLoadPal(NARC_a_0_7_2, 2, GF_PAL_LOCATION_MAIN_BG, GF_PAL_SLOT_0_OFFSET, 0x40, data->heapID);
    GfGfxLoader_LoadCharData(NARC_a_0_7_2, 7, data->bgConfig, GF_BG_LYR_MAIN_0, 0, 0, FALSE, data->heapID);
    // The backdrop art is 1 px too tall for the screen: scroll it, and the
    // text layer with it, up 1 px (yofs 1 samples the map from y=1). The
    // sprites and the cursor-band offsets (sOptionRowBorderYCoords) carry
    // the same -1 px so everything stays aligned.
    GfGfxLoader_LoadScrnData(NARC_a_0_7_2, 17, data->bgConfig, GF_BG_LYR_MAIN_2, 0, 0, FALSE, data->heapID);
    BgSetPosTextAndCommit(data->bgConfig, GF_BG_LYR_MAIN_2, BG_POS_OP_SET_Y, 1);
    BgSetPosTextAndCommit(data->bgConfig, GF_BG_LYR_MAIN_1, BG_POS_OP_SET_Y, 1);
    GfGfxLoader_LoadScrnData(NARC_a_0_7_2, 18, data->bgConfig, GF_BG_LYR_MAIN_0, 0, 0, FALSE, data->heapID);

    BgSetPosTextAndCommit(data->bgConfig, GF_BG_LYR_MAIN_0, BG_POS_OP_SET_Y, sOptionRowBorderYCoords[0]);
}

static void OptionsApp_FreeGraphicsDummy(OptionsApp_Data *data) {
    // empty, maybe would've been used to free graphics data?
}

// render_window_internal.h cannot be included alongside render_window.h
// (redeclared symbols); this is the one helper this file needs from it.
void BlitPixelRect4Bit(void *src, u16 srcX, u16 srcY, u16 srcWidth, u16 srcHeight, void *dest, u16 destWidth, u16 destHeight, u16 destX, u16 destY, u16 width, u16 height);

static void OptionsApp_SetupWindows(OptionsApp_Data *data) {
    AddWindowParameterized(data->bgConfig, &data->windows.optionsTitle, GF_BG_LYR_MAIN_1, 1, 0, 12, 3, 13, 0xA);
    AddWindowParameterized(data->bgConfig, &data->windows.selectedOption, GF_BG_LYR_MAIN_1, 1, 3, 30, 18, 13, 0x2E);
    AddWindowParameterized(data->bgConfig, &data->windows.quitButton, GF_BG_LYR_MAIN_1, 24, 21, 7, 3, 13, 0x24A);
    // Exactly the visible band: 4 tiles tall, so band text can never be
    // drawn on the frame's border rows — the slide happens inside these
    // pixels (see OptionsApp_UpdateBandScroll).
    AddWindowParameterized(data->bgConfig, &data->windows.frameAndTextSpeedTest, GF_BG_LYR_SUB_1, 2, 19, 27, 4, 12, 0x1);
    AddWindowParameterized(data->bgConfig, &data->windows.confirmButton, GF_BG_LYR_MAIN_1, 15, 21, 7, 3, 13, 0x25F);
    AddWindowParameterized(data->bgConfig, &data->windows.categoryTabs, GF_BG_LYR_MAIN_1, 8, 0, 24, 3, 13, 0x274);
    // Bottom-left corner: same size/style as Confirm & Quit, 1 tile in from
    // the left edge to mirror Quit's margin on the right.
    AddWindowParameterized(data->bgConfig, &data->windows.resetButton, GF_BG_LYR_MAIN_1, 1, 21, 7, 3, 13, 0x2BC);

    LoadUserFrameGfx2(data->bgConfig, GF_BG_LYR_SUB_1, 0x6D, 15, data->options.frame, data->heapID);
    LoadFontPal0(GF_PAL_LOCATION_MAIN_BG, GF_PAL_SLOT_13_OFFSET, data->heapID);
    LoadFontPal0(GF_PAL_LOCATION_SUB_BG, GF_PAL_SLOT_13_OFFSET, data->heapID);
    LoadFontPal1(GF_PAL_LOCATION_MAIN_BG, GF_PAL_SLOT_12_OFFSET, data->heapID);
    LoadFontPal1(GF_PAL_LOCATION_SUB_BG, GF_PAL_SLOT_12_OFFSET, data->heapID);

    FillWindowPixelBuffer(&data->windows.optionsTitle, 0x00);
    FillWindowPixelBuffer(&data->windows.selectedOption, 0x00);
    FillWindowPixelBuffer(&data->windows.quitButton, 0x00);
    FillWindowPixelBuffer(&data->windows.confirmButton, 0x00);
    FillWindowPixelBuffer(&data->windows.categoryTabs, 0x00);
    FillWindowPixelBuffer(&data->windows.resetButton, 0x00);
    FillWindowPixelBuffer(&data->windows.frameAndTextSpeedTest, 0xFF);

    ClearWindowTilemap(&data->windows.frameAndTextSpeedTest);
    ClearWindowTilemap(&data->windows.selectedOption);
    ClearWindowTilemap(&data->windows.optionsTitle);
    ClearWindowTilemap(&data->windows.categoryTabs);
    ClearWindowTilemap(&data->windows.resetButton);

    DrawFrameAndWindow2(&data->windows.frameAndTextSpeedTest, TRUE, 0x6D, 15);
}

static void OptionsApp_FreeWindows(OptionsApp_Data *data) {
    EraseFrameAndWindow1(&data->windows.selectedOption, FALSE);
    ClearFrameAndWindow2(&data->windows.frameAndTextSpeedTest, FALSE);

    for (u16 i = 0; i < NELEMS(data->windows.asArray); i++) {
        ClearWindowTilemapAndCopyToVram(&data->windows.asArray[i]);
        FillWindowPixelBuffer(&data->windows.asArray[i], 0x00);
        ClearWindowTilemap(&data->windows.asArray[i]);
        RemoveWindow(&data->windows.asArray[i]);
    }
}

static void OptionsApp_SetupInterfaceText(OptionsApp_Data *data) {
    u16 i;
    String *tmpString = String_New(40, data->heapID);

    ReadMsgDataIntoString(data->msgData, msg_0045_00000, tmpString); // Settings
    AddTextPrinterParameterizedWithColor(&data->windows.optionsTitle, 0, tmpString, 0, 6, TEXT_SPEED_INSTANT, MAKE_TEXT_COLOR(15, 2, 0), NULL);

    // Setting name labels for the active page's row slots
    OptionsApp_PrintOptionRowLabels(data);

    OptionsApp_PrintButtonLabels(data); // Confirm/Close/Reset

    for (i = 0; i < MENU_ENTRY_COUNT; i++) {
        OptionsApp_UpdateMenuEntry(data, i);
    }
    OptionsApp_PrintSelectionDescription(data);

    CopyWindowToVram(&data->windows.optionsTitle);
    CopyWindowToVram(&data->windows.selectedOption);
    CopyWindowToVram(&data->windows.quitButton);
    CopyWindowToVram(&data->windows.confirmButton);
    CopyWindowToVram(&data->windows.resetButton);
    CopyWindowToVram(&data->windows.frameAndTextSpeedTest);
    OptionsApp_UpdateCategoryTabLabels(data);

    String_Delete(tmpString);
}

// Battle Animations and Sound Output load labels from the sequential vanilla
// pool in raw order; swap the two strings in place to display them with the
// second choice first, without renumbering the pool.
static void OptionsApp_SwapTwoStateLabels(OptionsApp_Data *data, u16 entry) {
    String *tmp = data->menuEntries[entry].strings[0];
    data->menuEntries[entry].strings[0] = data->menuEntries[entry].strings[1];
    data->menuEntries[entry].strings[1] = tmp;
}

static void OptionsApp_LoadMenuEntriesData(OptionsApp_Data *data) {
    u16 i, j;
    u16 msgNum = 3; // TEXT_SPEED labels come from sTextSpeedChoiceMsgIds; the shared pool continues after its 3 stock rows
    for (i = 0; i < MENU_ENTRY_COUNT - 1; i++) {
        if (i == MENU_ENTRY_FRAME) {
            msgNum += 2; // skip the removed Button Mode rows ("Normal", "L=A")
        }
        data->menuEntries[i].numStrings = sNumChoicesPerMenuEntry[i];
        for (j = 0; j < sNumChoicesPerMenuEntry[i]; j++) {
            if (i == MENU_ENTRY_TEXT_SPEED) {
                data->menuEntries[i].strings[j] = NewString_ReadMsgData(data->msgData, sTextSpeedChoiceMsgIds[j]);
            } else if (i > MENU_ENTRY_FRAME) {
                data->menuEntries[i].strings[j] = NewString_ReadMsgData(data->msgData, sExtraEntryChoiceMsgIds[i - (MENU_ENTRY_FRAME + 1)][j]); // Added settings
            } else {
                data->menuEntries[i].strings[j] = NewString_ReadMsgData(data->msgData, msg_0045_00009 + msgNum++); // Option values
            }
        }
    }

    OptionsApp_SwapTwoStateLabels(data, MENU_ENTRY_BATTLE_SCENE); // "Battle Animations": Off, On
    OptionsApp_SwapTwoStateLabels(data, MENU_ENTRY_SOUND_METHOD); // "Sound Output": Mono, Stereo

    data->menuEntries[MENU_ENTRY_TEXT_SPEED].value = (data->options.textSpeed < NELEMS(sTextSpeedRawToChoice)) ? sTextSpeedRawToChoice[data->options.textSpeed] : 2;
    data->menuEntries[MENU_ENTRY_BATTLE_SCENE].value = data->options.battleScene ^ 1;
    data->menuEntries[MENU_ENTRY_BATTLE_STYLE].value = data->options.battleStyle;
    data->menuEntries[MENU_ENTRY_SOUND_METHOD].value = data->options.soundMethod ^ 1;

    data->menuEntries[MENU_ENTRY_FRAME].value = data->options.frame;
    data->menuEntries[MENU_ENTRY_6].value = 0;
    // Added settings: seed from the save. Old saves hold garbage in the new
    // words, so clamp volumes to 0-10 and normalize the two-state rows; those
    // rows display Off first, so slot = stored raw (0 = On) flipped.
    data->menuEntries[MENU_ENTRY_3D_CAMERA].value = (data->options.camera3D ? 1 : 0) ^ 1;
    data->menuEntries[MENU_ENTRY_AUTOSAVE].value = (data->options.autosave ? 1 : 0) ^ 1;
    data->menuEntries[MENU_ENTRY_SEND_TO_BOXES].value = (data->options.sendToBoxes ? 1 : 0) ^ 1;
    data->menuEntries[MENU_ENTRY_GIVE_NICKNAMES].value = (data->options.giveNicknames ? 1 : 0) ^ 1;
    data->menuEntries[MENU_ENTRY_EXP_SHARE].value = (data->options.expShare ? 1 : 0) ^ 1;
    data->menuEntries[MENU_ENTRY_EXP_MODE].value = data->options.expMode;
    data->menuEntries[MENU_ENTRY_BGM_VOLUME].value = (data->options.bgmVolume < 11) ? data->options.bgmVolume : 10;
    data->menuEntries[MENU_ENTRY_SFX_VOLUME].value = (data->options.sfxVolume < 11) ? data->options.sfxVolume : 10;
    data->menuEntries[MENU_ENTRY_CRIES_VOLUME].value = (data->options.criesVolume < 11) ? data->options.criesVolume : 10;
    data->menuEntries[MENU_ENTRY_STEP_VOLUME].value = (data->options.stepVolume < 11) ? data->options.stepVolume : 10;
    data->menuEntries[MENU_ENTRY_GB_SOUNDS].value = data->options.gbSounds;
}

// remember the values the menu opened with (or that Reset just wrote), so
// leaving can tell "edited and rolled back" from a real pending change;
// MENU_ENTRY_6 is the button row, no saved state behind it
static void OptionsApp_SnapshotValues(OptionsApp_Data *data) {
    u16 i;
    for (i = 0; i < MENU_ENTRY_6; i++) {
        data->savedValues[i] = (u8)data->menuEntries[i].value;
    }
}

static BOOL OptionsApp_HasPendingChanges(const OptionsApp_Data *data) {
    u16 i;
    for (i = 0; i < MENU_ENTRY_6; i++) {
        if ((u8)data->menuEntries[i].value != data->savedValues[i]) {
            return TRUE;
        }
    }
    return FALSE;
}

// Row slot the entry occupies on the active page, or -1 when the entry lives
// on another page. MENU_ENTRY_6 (the button row) has no row slot.
static int OptionsApp_GetEntrySlot(const OptionsApp_Data *data, u32 menuEntryId) {
    u16 slot;

    for (slot = 0; slot < sOptionPageRowCounts[data->optionPage]; slot++) {
        if (sOptionPageEntries[data->optionPage][slot] == menuEntryId) {
            return slot;
        }
    }
    return -1;
}

// Setting name labels, printed top-down in the active page's row slots.
static void OptionsApp_PrintOptionRowLabels(OptionsApp_Data *data) {
    u16 i;
    String *tmpString = String_New(40, data->heapID);

    for (i = 0; i < sOptionPageRowCounts[data->optionPage]; i++) {
        u16 entryId = sOptionPageEntries[data->optionPage][i];
        String_SetEmpty(tmpString);
        ReadMsgDataIntoString(data->msgData, sOptionEntryLabelMsgIds[entryId], tmpString); // Setting name
        AddTextPrinterParameterizedWithColor(&data->windows.selectedOption, 0, tmpString, 0, i * 24 + 4, TEXT_SPEED_NOTRANSFER, MAKE_TEXT_COLOR(15, 2, 0), NULL);
    }

    String_Delete(tmpString);
}

// The help band window is 27x4 tiles: text starts at x=4, keeps 4 px of
// air, and fills two 16 px lines. Longer descriptions scroll one line at a
// time (see OptionsApp_UpdateBandScroll).
#define BAND_TEXT_WIDTH_PX (27 * 8 - 8)
#define BAND_WINDOW_WIDTH_PX (27 * 8)
#define BAND_TEXT_HEIGHT_PX 32
#define BAND_TEXT_LINE_MAX 2   // lines on screen at rest
#define BAND_SCROLL_PX 16      // one line height, stepped 1 px/frame
#define BAND_SCROLL_FRAMES 30      // per two-line view, ~0.5 s
#define BAND_SCROLL_RESET_FRAMES 60 // the last view holds ~1 s before resetting

// The printer only breaks lines at CHAR_LF, and glyphs past the window
// edge are lost. Greedy word-wrap the decoded String in place (spaces
// become CHAR_LF) using real glyph widths. Returns the wrapped line count;
// lines past BAND_TEXT_LINE_MAX are scrolled.
static u16 OptionsApp_WrapBandText(String *string) {
    u16 *text = String_cstr(string);
    u32 lineWidth = 0;
    u32 lines = 0;
    s32 wrapAt = -1;
    u32 lineWidthAtWrap = 0;
    u32 i = 0;

    while (text[i] != EOS) {
        u16 ch = text[i];
        if (ch == CHAR_LF) {
            lines++;
            lineWidth = 0;
            wrapAt = -1;
            i++;
            continue;
        }
        u32 glyphWidth = FontID_GetGlyphWidth(1, ch);
        if (lineWidth + glyphWidth > BAND_TEXT_WIDTH_PX) {
            if (wrapAt >= 0) {
                text[wrapAt] = CHAR_LF;
                lineWidth = lineWidth - lineWidthAtWrap + glyphWidth;
                lines++;
                wrapAt = -1;
            } else {
                lineWidth += glyphWidth; // one word wider than the band: let it clip
            }
        } else {
            lineWidth += glyphWidth;
        }
        if (ch == CHAR_SPACE) {
            wrapAt = (s32)i;
            lineWidthAtWrap = lineWidth;
        }
        i++;
    }
    return (u16)(lines + 1);
}

// Print bandText's BAND_TEXT_LINE_MAX-line slice starting at
// bandScrollLine. The slice lives in bandVisible because the streaming
// printer keeps reading it while it types.
static void OptionsApp_RefreshBand(OptionsApp_Data *data) {
    const u16 *src = String_cstr(data->bandText);
    u16 *dst = String_cstr(data->bandVisible);
    u16 line;
    u32 out = 0;
    u32 breaks = 0;

    for (line = 0; line < data->bandScrollLine && *src != EOS; line++) {
        u16 ch;
        do {
            ch = *src++;
        } while (ch != CHAR_LF && ch != EOS);
    }
    while (*src != EOS) {
        if (*src == CHAR_LF) {
            if (breaks + 1 >= BAND_TEXT_LINE_MAX) {
                break; // the next line is beyond the window
            }
            breaks++;
        }
        dst[out++] = *src++;
    }
    dst[out] = EOS;

    if (!data->closeConfirmPending && data->currentMenuEntryId == MENU_ENTRY_TEXT_SPEED
        && data->bandScrollLine == 0 && !data->bandPreviewTyped) {
        // Text Speed previews itself: type the text at the selected speed,
        // but only on the first view of a fresh print — not every scroll.
        data->bandPreviewTyped = TRUE;
        data->textPrinter = AddTextPrinterParameterizedWithColor(&data->windows.frameAndTextSpeedTest, 1, data->bandVisible, 4, 0, Options_GetTextFrameDelay(data->playerOptions), MAKE_TEXT_COLOR(1, 2, 15), NULL);
    } else {
        AddTextPrinterParameterizedWithColor(&data->windows.frameAndTextSpeedTest, 1, data->bandVisible, 4, 0, TEXT_SPEED_INSTANT, MAKE_TEXT_COLOR(1, 2, 15), NULL);
        CopyWindowToVram(&data->windows.frameAndTextSpeedTest);
    }
}

// Describe the row the cursor rests on. The button row and the fresh-open
// state (MENU_ENTRY_NONE) clear the band; the close-confirmation prompt
// shows its own question instead.
static void OptionsApp_PrintSelectionDescription(OptionsApp_Data *data) {
    u16 msgId;

    if (TextPrinterCheckActive(data->textPrinter)) {
        RemoveTextPrinter(data->textPrinter); // stop an in-flight preview first
    }
    data->bandScrollFrame = 0;

    FillWindowPixelBuffer(&data->windows.frameAndTextSpeedTest, 0xFF);
    CopyWindowToVram(&data->windows.frameAndTextSpeedTest);
    data->bandLineCount = 0;
    if (data->closeConfirmPending) {
        msgId = msg_0045_00095; // "Do you want to exit without saving?"
    } else if (data->currentMenuEntryId == MENU_ENTRY_6 || data->currentMenuEntryId == MENU_ENTRY_NONE) {
        return;
    } else {
        msgId = sOptionEntryDescriptionMsgIds[data->currentMenuEntryId];
    }

    String_SetEmpty(data->bandText);
    ReadMsgDataIntoString(data->msgData, msgId, data->bandText);
    data->bandLineCount = OptionsApp_WrapBandText(data->bandText);
    data->bandScrollLine = 0;
    data->bandScrollTimer = BAND_SCROLL_FRAMES;
    data->bandPreviewTyped = FALSE; // fresh description: the preview may type it
    OptionsApp_RefreshBand(data);
}

// Advance the band one line every BAND_SCROLL_FRAMES by snapshotting the
// window pixels to bandScratch and re-blitting them 1 px higher each frame:
// the slide stays strictly inside the window, never touching the frame
// border. The reprint after a slide reuses the carried-over line's pixels,
// so only the new line appears. The last view resets to the top without
// sliding; scrolling is paused while a Text Speed preview is typing.
static void OptionsApp_UpdateBandScroll(OptionsApp_Data *data) {
    Window *band = &data->windows.frameAndTextSpeedTest;

    if (data->bandScrollFrame != 0) {
        u16 f = data->bandScrollFrame;
        // scratch rows f..31 (everything that survived moving up f px) -> rows 0..
        BlitPixelRect4Bit(data->bandScratch, 0, f, BAND_WINDOW_WIDTH_PX, BAND_TEXT_HEIGHT_PX - f,
                          band->pixelBuffer, BAND_WINDOW_WIDTH_PX, BAND_TEXT_HEIGHT_PX,
                          0, 0, BAND_WINDOW_WIDTH_PX, BAND_TEXT_HEIGHT_PX - f);
        FillWindowPixelRect(band, 0xFF, 0, BAND_TEXT_HEIGHT_PX - f, BAND_WINDOW_WIDTH_PX, f);
        CopyWindowToVram(band);
        if (++data->bandScrollFrame > BAND_SCROLL_PX) {
            data->bandScrollLine++;
            data->bandScrollFrame = 0;
            FillWindowPixelBuffer(band, 0xFF);
            OptionsApp_RefreshBand(data);
            // the final view holds twice as long before the reset
            data->bandScrollTimer = (data->bandScrollLine + BAND_TEXT_LINE_MAX >= data->bandLineCount)
                                        ? BAND_SCROLL_RESET_FRAMES : BAND_SCROLL_FRAMES;
        }
        return;
    }
    if (data->bandLineCount <= BAND_TEXT_LINE_MAX || TextPrinterCheckActive(data->textPrinter)) {
        return;
    }
    if (data->bandScrollTimer != 0 && --data->bandScrollTimer == 0) {
        if (data->bandScratch == NULL
            || data->bandScrollLine + 1 + BAND_TEXT_LINE_MAX > data->bandLineCount) {
            data->bandScrollLine = 0; // nothing after this view: reset and repeat
            FillWindowPixelBuffer(band, 0xFF);
            OptionsApp_RefreshBand(data);
        } else {
            BlitPixelRect4Bit(band->pixelBuffer, 0, 0, BAND_WINDOW_WIDTH_PX, BAND_TEXT_HEIGHT_PX,
                              data->bandScratch, BAND_WINDOW_WIDTH_PX, BAND_TEXT_HEIGHT_PX,
                              0, 0, BAND_WINDOW_WIDTH_PX, BAND_TEXT_HEIGHT_PX);
            data->bandScrollFrame = 1;
        }
        data->bandScrollTimer = BAND_SCROLL_FRAMES;
    }
}

// Confirm/Close/Reset window labels. While the close-confirmation prompt is
// pending the labels read Yes/No and Reset is hidden (label and sprite).
static void OptionsApp_PrintButtonLabels(OptionsApp_Data *data) {
    String *tmpString = String_New(40, data->heapID);

    FillWindowPixelBuffer(&data->windows.quitButton, 0x00);
    FillWindowPixelBuffer(&data->windows.confirmButton, 0x00);
    FillWindowPixelBuffer(&data->windows.resetButton, 0x00);
    String_SetEmpty(tmpString);
    ReadMsgDataIntoString(data->msgData, data->closeConfirmPending ? msg_0045_00097 : msg_0045_00008, tmpString); // NO / CLOSE
    AddTextPrinterParameterizedWithColor(&data->windows.quitButton, 0, tmpString, 0, 6, TEXT_SPEED_NOTRANSFER, MAKE_TEXT_COLOR(15, 2, 0), NULL);
    String_SetEmpty(tmpString);
    ReadMsgDataIntoString(data->msgData, data->closeConfirmPending ? msg_0045_00096 : msg_0045_00007, tmpString); // YES / CONFIRM
    AddTextPrinterParameterizedWithColor(&data->windows.confirmButton, 0, tmpString, 0, 6, TEXT_SPEED_NOTRANSFER, MAKE_TEXT_COLOR(15, 2, 0), NULL);
    if (!data->closeConfirmPending) {
        ReadMsgDataIntoString(data->msgData, msg_0045_00077, tmpString); // RESET
        AddTextPrinterParameterizedWithColor(&data->windows.resetButton, 0, tmpString, 0, 6, TEXT_SPEED_NOTRANSFER, MAKE_TEXT_COLOR(15, 2, 0), NULL);
    }
    CopyWindowToVram(&data->windows.quitButton);
    CopyWindowToVram(&data->windows.confirmButton);
    CopyWindowToVram(&data->windows.resetButton);
    if (data->sprites[15] != NULL) {
        Sprite_SetDrawFlag(data->sprites[15], !data->closeConfirmPending);
    }

    String_Delete(tmpString);
}

// Leave without saving: the exit path (exitChoice == 2) re-applies the
// saved values, which with no changes is what is already live.
// pressedButtonSprite gets the press animation: 7 = Close, 8 = Yes.
static void OptionsApp_ExitUnsaved(OptionsApp_Data *data, u32 pressedButtonSprite) {
    MenuInputStateMgr_SetState(data->menuInputPtr, MENU_INPUT_STATE_BUTTONS);
    PlaySE(SEQ_SE_GS_GEARCANCEL);
    Sprite_SetAnimCtrlSeq(data->sprites[pressedButtonSprite], 3);
    data->exitChoice = 2;
}

// Close or B was pressed: park the cursor on the button row, show the
// "exit without saving?" prompt, and swap Confirm/Close to Yes/No.
static void OptionsApp_BeginCloseConfirm(OptionsApp_Data *data) {
    data->closeConfirmPending = TRUE;
    if (data->menuEntries[MENU_ENTRY_6].value > 1) {
        data->menuEntries[MENU_ENTRY_6].value = 1; // walk off Reset before it disappears
    }
    data->currentMenuEntryId = MENU_ENTRY_6;
    OptionsApp_PrintButtonLabels(data);
    OptionsApp_UpdateSelectionHighlight(data, data->currentMenuEntryId);
    OptionsApp_PrintSelectionDescription(data);
    PlaySE(SEQ_SE_DP_SELECT);
}

// No (B or the No button): restore the labels and the selected row's help.
static void OptionsApp_CancelCloseConfirm(OptionsApp_Data *data) {
    data->closeConfirmPending = FALSE;
    OptionsApp_PrintButtonLabels(data);
    OptionsApp_PrintSelectionDescription(data);
    PlaySE(SEQ_SE_GS_GEARCANCEL);
}

// Category labels, centred in the title band's three tab squares. Same font
// and color as the "Settings" title; the active page's label is raised 1 px
// as the selection marker (keeps the effect free of new artwork).
static void OptionsApp_UpdateCategoryTabLabels(OptionsApp_Data *data) {
    u16 i;
    u16 x;
    String *tmpString = String_New(40, data->heapID);

    FillWindowPixelBuffer(&data->windows.categoryTabs, 0x00);
    for (i = 0; i < NELEMS(sCategoryTabMsgIds); i++) {
        String_SetEmpty(tmpString);
        ReadMsgDataIntoString(data->msgData, sCategoryTabMsgIds[i], tmpString);
        x = sCategoryTabLabelXCoords[i] - FontID_String_GetWidth(0, tmpString, 0) / 2;
        AddTextPrinterParameterizedWithColor(&data->windows.categoryTabs, 0, tmpString, x, (i == data->optionPage) ? 5 : 6, TEXT_SPEED_NOTRANSFER, MAKE_TEXT_COLOR(15, 2, 0), NULL);
    }
    CopyWindowToVram(&data->windows.categoryTabs);

    String_Delete(tmpString);
}

// Arrows only exist for the active page's rows; empty rows hide theirs.
static void OptionsApp_UpdateRowArrowVisibility(OptionsApp_Data *data) {
    u16 slot;
    u16 dir;

    for (slot = 0; slot < OPTION_ROW_COUNT; slot++) {
        BOOL visible = (slot < sOptionPageRowCounts[data->optionPage]);
        for (dir = 0; dir < 2; dir++) {
            Sprite *sprite = data->sprites[sRowArrowSprites[slot][dir]];
            Sprite_SetDrawFlag(sprite, visible);
            if (visible) {
                Sprite_SetAnimCtrlSeq(sprite, 0);
            }
        }
    }
}

// D-pad up/down walks the active page's rows, then the always-present
// button-row entry, wrapping.
static void OptionsApp_MoveSelectionCursor(OptionsApp_Data *data, s32 direction) {
    u32 count = sOptionPageRowCounts[data->optionPage] + 1;
    u32 pos;

    if (data->currentMenuEntryId == MENU_ENTRY_NONE) {
        // Fresh open: Down lands on the page's first row, Up jumps
        // straight to the button row (like walking up from the first row).
        data->currentMenuEntryId = (direction < 0) ? MENU_ENTRY_6 : sOptionPageEntries[data->optionPage][0];
        OptionsApp_UpdateSelectionHighlight(data, data->currentMenuEntryId);
        OptionsApp_PrintSelectionDescription(data);
        return;
    }
    if (data->currentMenuEntryId == MENU_ENTRY_6) {
        pos = count - 1;
    } else {
        pos = (u32)OptionsApp_GetEntrySlot(data, data->currentMenuEntryId);
    }
    pos = (pos + (u32)(direction + (s32)count)) % count;
    data->currentMenuEntryId = (pos + 1 == count) ? MENU_ENTRY_6 : sOptionPageEntries[data->optionPage][pos];
    OptionsApp_UpdateSelectionHighlight(data, data->currentMenuEntryId);
    OptionsApp_PrintSelectionDescription(data);
}

static void OptionsApp_SwitchOptionPage(OptionsApp_Data *data, u32 page) {
    u16 i;

    if (page == data->optionPage || page >= NELEMS(sOptionPageRowCounts)) {
        return;
    }
    data->optionPage = page;

    // Keep the cursor on its entry when that entry is on the new page,
    // otherwise drop it onto the new page's first row. "Nothing selected"
    // survives the switch.
    if (data->currentMenuEntryId != MENU_ENTRY_6
     && data->currentMenuEntryId != MENU_ENTRY_NONE
     && OptionsApp_GetEntrySlot(data, data->currentMenuEntryId) < 0) {
        data->currentMenuEntryId = sOptionPageEntries[page][0];
    }

    FillWindowPixelBuffer(&data->windows.selectedOption, 0x00);
    OptionsApp_PrintOptionRowLabels(data);
    for (i = 0; i < sOptionPageRowCounts[page]; i++) {
        OptionsApp_UpdateMenuEntry(data, sOptionPageEntries[page][i]);
    }
    OptionsApp_UpdateRowArrowVisibility(data);
    OptionsApp_UpdateCategoryTabLabels(data);
    OptionsApp_UpdateSelectionHighlight(data, data->currentMenuEntryId);
    OptionsApp_PrintSelectionDescription(data);
    PlaySE(SEQ_SE_DP_SELECT);
}

// Reset button / Y key: snap every option back to its Options_Init default
// and preview it live, but write nothing to the saved options — like any
// carousel change it is a pending edit until Confirm, so leaving without
// saving discards the reset too (and the exit prompt shows for it).
static void OptionsApp_ResetToDefaults(OptionsApp_Data *data) {
    u16 i;

    // values are carousel slots; the Off-first rows show On in slot 1
    data->menuEntries[MENU_ENTRY_TEXT_SPEED].value = 2;     // Medium
    data->menuEntries[MENU_ENTRY_BATTLE_SCENE].value = 1;   // On
    data->menuEntries[MENU_ENTRY_BATTLE_STYLE].value = 1;   // Set
    data->menuEntries[MENU_ENTRY_SOUND_METHOD].value = 1;   // Stereo (row shows Mono first)
    data->menuEntries[MENU_ENTRY_FRAME].value = 0;          // frame type 1
    data->menuEntries[MENU_ENTRY_3D_CAMERA].value = 1;      // On
    data->menuEntries[MENU_ENTRY_AUTOSAVE].value = 1;       // On
    data->menuEntries[MENU_ENTRY_SEND_TO_BOXES].value = 1;  // On
    data->menuEntries[MENU_ENTRY_GIVE_NICKNAMES].value = 1; // On
    data->menuEntries[MENU_ENTRY_EXP_SHARE].value = 1;      // On
    data->menuEntries[MENU_ENTRY_EXP_MODE].value = 1;       // Deferred
    data->menuEntries[MENU_ENTRY_BGM_VOLUME].value = 10;
    data->menuEntries[MENU_ENTRY_SFX_VOLUME].value = 10;
    data->menuEntries[MENU_ENTRY_CRIES_VOLUME].value = 10;
    data->menuEntries[MENU_ENTRY_STEP_VOLUME].value = 10;
    data->menuEntries[MENU_ENTRY_GB_SOUNDS].value = 0;      // Off (stored default)

    // Side effects (mono flag, frame GFX reload, ...) run through the
    // entries' update path, same as at setup; keep the help band on the
    // selected row.
    for (i = 0; i < MENU_ENTRY_COUNT; i++) {
        OptionsApp_UpdateMenuEntry(data, i);
    }
    OptionsApp_PrintSelectionDescription(data);

    Sprite_SetAnimCtrlSeq(data->sprites[15], 3); // press animation
    PlaySE(SEQ_SE_GS_GEARCANCEL);
}

// Live-apply all four volume rows from the carousel's current values, so
// moving one row never reverts the other rows' unsaved previews to their
// saved levels (each change previews the whole set).
static void OptionsApp_ApplyLiveVolumes(const OptionsApp_Data *data) {
    Sound_SetLiveVolumes((s32)data->menuEntries[MENU_ENTRY_BGM_VOLUME].value,
                         (s32)data->menuEntries[MENU_ENTRY_SFX_VOLUME].value,
                         (s32)data->menuEntries[MENU_ENTRY_CRIES_VOLUME].value,
                         (s32)data->menuEntries[MENU_ENTRY_STEP_VOLUME].value);
}

static void OptionsApp_UpdateMenuEntry(OptionsApp_Data *data, u16 menuEntryId) {
    String *choice;
    u16 x;
    int slot = OptionsApp_GetEntrySlot(data, menuEntryId);

    // A slot of -1 (entry on another page, or the button row) skips the
    // redraw; its side effects at the bottom still apply. Each row shows a
    // single carousel value inside the backdrop band, centred between its
    // arrow sprites.
    if (slot >= 0) {
        FillWindowPixelRect(&data->windows.selectedOption, 0, 108 + sOptionsApp_ClearRectXOffsets[menuEntryId], slot * 24 + 4, 384, 24);
        choice = data->menuEntries[menuEntryId].strings[data->menuEntries[menuEntryId].value];
        x = OPTION_CHOICE_LABEL_CENTER_X - FontID_String_GetWidth(0, choice, 0) / 2;
        AddTextPrinterParameterizedWithColor(&data->windows.selectedOption, 0, choice, x, slot * 24 + 4, TEXT_SPEED_NOTRANSFER, MAKE_TEXT_COLOR(15, 2, 0), NULL);
        CopyWindowToVram(&data->windows.selectedOption);
    }

    switch (menuEntryId) {
    case MENU_ENTRY_FRAME:
        data->reloadFrameGfx = TRUE;
        break;
    case MENU_ENTRY_TEXT_SPEED:
        Options_SetTextSpeed(data->playerOptions, sTextSpeedChoiceRawValues[data->menuEntries[menuEntryId].value]);
        if (data->currentMenuEntryId == MENU_ENTRY_TEXT_SPEED) {
            OptionsApp_PrintSelectionDescription(data); // retype the band at the new speed
        }
        break;
    case MENU_ENTRY_SOUND_METHOD:
        GF_SndSetMonoFlag(data->menuEntries[menuEntryId].value ^ 1); // slot 0 = Mono after the display swap
        break;
    case MENU_ENTRY_GB_SOUNDS:
        SoundSys_ApplyGBSounds(data->menuEntries[menuEntryId].value);
        break;
    // All four volume rows preview live: the still-playing BGM, the click
    // SE that follows this hook, and (from the change call sites, never here
    // at setup/repaint) OptionsApp_PlayCrySample() each show the new levels.
    case MENU_ENTRY_BGM_VOLUME:
    case MENU_ENTRY_SFX_VOLUME:
    case MENU_ENTRY_CRIES_VOLUME:
    case MENU_ENTRY_STEP_VOLUME:
        OptionsApp_ApplyLiveVolumes(data);
        break;
    }
}

// The carousel never wraps: a step past the row's first or last choice does
// nothing and returns FALSE, so callers can skip repaint/SE/sample for it.
static BOOL OptionsApp_UpdateMenuEntryCarousel(OptionsApp_Data *data, u32 menuEntryId, OptionsApp_MenuEntry *menuEntry, s32 offset) {
    s32 newValue;

    if (offset == 0) {
        return FALSE;
    }

    newValue = (s32)menuEntry->value + offset;
    if (newValue < 0 || newValue >= (s32)menuEntry->numStrings) {
        return FALSE;
    }
    menuEntry->value = (u16)newValue;

    int slot = OptionsApp_GetEntrySlot(data, menuEntryId);
    if (slot >= 0) {
        Sprite_SetAnimCtrlSeq(data->sprites[sRowArrowSprites[slot][offset > 0]], 1);
    }
    return TRUE;
}

// Cries-row sample (only from real carousel changes): stop any cry still on
// PV/CHORUS first, so every step is heard at the new level even on fast moves
static void OptionsApp_PlayCrySample(void) {
    StopCry(0);
    PlayCry(SPECIES_PIKACHU, 0);
}

static void OptionsApp_HandleKeyInput(OptionsApp_Data *data, OptionsApp_MenuEntry *menuEntry) {
    // L/R cycle the category pages in a loop. The shoulder buttons only show
    // up in newKeysRaw (newKeys is masked to dpad + face buttons).
    // SwitchOptionPage ignores the no-op case and plays its own SE.
    if (!data->closeConfirmPending && (gSystem.newKeysRaw & PAD_BUTTON_R)) {
        OptionsApp_SwitchOptionPage(data, (data->optionPage + 1) % NELEMS(sOptionPageRowCounts));
    } else if (!data->closeConfirmPending && (gSystem.newKeysRaw & PAD_BUTTON_L)) {
        OptionsApp_SwitchOptionPage(data, (data->optionPage + NELEMS(sOptionPageRowCounts) - 1) % NELEMS(sOptionPageRowCounts));
    }

    // Y resets every row to its default, same as the Reset button.
    if (!data->closeConfirmPending && (gSystem.newKeys & PAD_BUTTON_Y)) {
        OptionsApp_ResetToDefaults(data);
    }

    if (data->currentMenuEntryId != MENU_ENTRY_6 && data->currentMenuEntryId != MENU_ENTRY_NONE) {
        BOOL carouselMoved = FALSE;
        if (gSystem.newKeys & PAD_KEY_RIGHT) {
            carouselMoved = OptionsApp_UpdateMenuEntryCarousel(data, data->currentMenuEntryId, menuEntry, 1);
        } else if (gSystem.newKeys & PAD_KEY_LEFT) {
            carouselMoved = OptionsApp_UpdateMenuEntryCarousel(data, data->currentMenuEntryId, menuEntry, -1);
        }
        if (carouselMoved) {
            OptionsApp_UpdateMenuEntry(data, data->currentMenuEntryId);
            PlaySE(SEQ_SE_DP_SELECT);
            if (data->currentMenuEntryId == MENU_ENTRY_CRIES_VOLUME) {
                OptionsApp_PlayCrySample();
            }
        }
    } else if (data->currentMenuEntryId == MENU_ENTRY_6) {
        // Button-row carousel: on screen left-to-right Reset, Confirm,
        // Close; values 2, 1, 0. Left walks left; like the option rows the
        // carousel does not wrap at the ends. During the close-confirmation
        // prompt Reset is hidden, so only Yes(1)/No(0) remain.
        u32 buttonMax = data->closeConfirmPending ? 1 : 2;
        BOOL buttonMoved = FALSE;
        if (gSystem.newKeys & PAD_KEY_LEFT) {
            if (data->menuEntries[data->currentMenuEntryId].value < buttonMax) {
                data->menuEntries[data->currentMenuEntryId].value++;
                buttonMoved = TRUE;
            }
        } else if (gSystem.newKeys & PAD_KEY_RIGHT) {
            if (data->menuEntries[data->currentMenuEntryId].value > 0) {
                data->menuEntries[data->currentMenuEntryId].value--;
                buttonMoved = TRUE;
            }
        }
        if (buttonMoved) {
            OptionsApp_UpdateSelectionHighlight(data, data->currentMenuEntryId);
            PlaySE(SEQ_SE_DP_SELECT);
        }
    }

    // While the close-confirmation prompt is up the answer is Yes/No only
    // (Left/Right on the button row); the rest of the menu is locked.
    if (!data->closeConfirmPending && (gSystem.newKeys & PAD_KEY_UP)) {
        OptionsApp_MoveSelectionCursor(data, -1);
        PlaySE(SEQ_SE_DP_SELECT);
    } else if (!data->closeConfirmPending && (gSystem.newKeys & PAD_KEY_DOWN)) {
        OptionsApp_MoveSelectionCursor(data, 1);
        PlaySE(SEQ_SE_DP_SELECT);
    } else if (gSystem.newKeys & PAD_BUTTON_A) {
        if (data->closeConfirmPending) {
            if (data->menuEntries[data->currentMenuEntryId].value == 1) { // Yes: leave without saving
                OptionsApp_ExitUnsaved(data, 8); // press the Yes (Confirm-slot) button
            } else { // No: back to the normal menu
                OptionsApp_CancelCloseConfirm(data);
            }
        } else if (data->currentMenuEntryId == MENU_ENTRY_6
                   && data->menuEntries[data->currentMenuEntryId].value == 2) {
            OptionsApp_ResetToDefaults(data); // A on Reset
        } else if (data->currentMenuEntryId == MENU_ENTRY_6
                   && data->menuEntries[data->currentMenuEntryId].value == 0) {
            if (!OptionsApp_HasPendingChanges(data)) {
                OptionsApp_ExitUnsaved(data, 7); // Close with nothing changed: press Close, leave at once
            } else {
                OptionsApp_BeginCloseConfirm(data); // Close: confirm before discarding
            }
        } else {
            // A is Confirm wherever the cursor stands, not just on the
            // button row; the exit block commits from the menu values.
            MenuInputStateMgr_SetState(data->menuInputPtr, MENU_INPUT_STATE_BUTTONS);
            PlaySE(SEQ_SE_DP_SAVE);
            Sprite_SetAnimCtrlSeq(data->sprites[8], 3);
            data->exitChoice = 1;
        }
    } else if (gSystem.newKeys & PAD_BUTTON_B) {
        if (data->closeConfirmPending) {
            OptionsApp_CancelCloseConfirm(data); // B answers "No"
        } else if (!OptionsApp_HasPendingChanges(data)) {
            OptionsApp_ExitUnsaved(data, 7); // B with nothing changed: press Close, leave at once
        } else {
            OptionsApp_BeginCloseConfirm(data); // B asks before discarding
        }
    }
}

static void OptionsApp_HandleInput(OptionsApp_Data *data) {
    if (gSystem.touchNew != 0) {
        const int hitboxIndex = TouchscreenHitbox_FindRectAtTouchNew(sOptionsAppTouchscreenHitboxes);
        switch (hitboxIndex) {
        case -1:
            break;

        case 15: // General tab
            if (!data->closeConfirmPending) {
                OptionsApp_SwitchOptionPage(data, 0);
            }
            break;

        case 16: // Battle tab
            if (!data->closeConfirmPending) {
                OptionsApp_SwitchOptionPage(data, 1);
            }
            break;

        case 17: // Audio tab
            if (!data->closeConfirmPending) {
                OptionsApp_SwitchOptionPage(data, 2);
            }
            break;

        case 18: // Reset button
            if (!data->closeConfirmPending) {
                OptionsApp_ResetToDefaults(data);
            }
            break;

        case 13: // Confirm button; during the prompt it is "Yes"
            data->currentMenuEntryId = MENU_ENTRY_6;
            OptionsApp_HideBorderOnConfirmRow(data);
            if (data->closeConfirmPending) {
                data->exitChoice = 2; // Yes: leave without saving
                PlaySE(SEQ_SE_GS_GEARCANCEL);
            } else {
                data->exitChoice = 1;
                PlaySE(SEQ_SE_DP_SAVE);
            }
            data->menuInputState = 1;
            MenuInputStateMgr_SetState(data->menuInputPtr, MENU_INPUT_STATE_TOUCH);
            data->menuEntries[data->currentMenuEntryId].value = 1;
            OptionsApp_UpdateSelectionHighlight(data, data->currentMenuEntryId);
            Sprite_SetAnimCtrlSeq(data->sprites[8], 3);
            break;

        case 14: // Close button; during the prompt it is "No"
            if (data->closeConfirmPending) {
                OptionsApp_CancelCloseConfirm(data); // No: stay in the menu
                break;
            }
            if (!OptionsApp_HasPendingChanges(data)) {
                // nothing changed: leave without the prompt, pressing Close
                data->exitChoice = 2;
                PlaySE(SEQ_SE_GS_GEARCANCEL);
                data->menuInputState = 1;
                MenuInputStateMgr_SetState(data->menuInputPtr, MENU_INPUT_STATE_TOUCH);
                Sprite_SetAnimCtrlSeq(data->sprites[7], 3);
                break;
            }
            OptionsApp_BeginCloseConfirm(data); // asks "exit without saving?"
            break;

        default: {
            // every remaining hitbox is a carousel arrow: 3 = left, 4 = right;
            // it picks the entry the active page shows in that row slot
            u32 row = sOptionsAppHitboxRowSides[hitboxIndex][0];
            if (row >= sOptionPageRowCounts[data->optionPage]) {
                break; // row slot empty on this page
            }
            data->currentMenuEntryId = sOptionPageEntries[data->optionPage][row];
            OptionsApp_MenuEntry *entry = &data->menuEntries[data->currentMenuEntryId];

            u32 value = sOptionsAppHitboxRowSides[hitboxIndex][1];
            if (OptionsApp_UpdateMenuEntryCarousel(data, data->currentMenuEntryId, entry, (value == 3) ? -1 : 1)) {
                OptionsApp_UpdateMenuEntry(data, data->currentMenuEntryId);
                PlaySE(SEQ_SE_DP_SELECT);
                if (data->currentMenuEntryId == MENU_ENTRY_CRIES_VOLUME) {
                    OptionsApp_PlayCrySample();
                }
            }
            OptionsApp_UpdateSelectionHighlight(data, data->currentMenuEntryId);
            OptionsApp_HideBorderOnConfirmRow(data);
            data->menuInputState = 1;
            break;
        }
        }
    } else if (gSystem.newKeys != 0 || gSystem.newKeysRaw != 0) {
        // newKeysRaw additionally covers L/R; unused keys fall through.
        // Nothing selected means no entry to hand over; HandleKeyInput
        // only dereferences it for carousels, which its guards skip then.
        OptionsApp_HandleKeyInput(data, (data->currentMenuEntryId == MENU_ENTRY_NONE) ? NULL : &data->menuEntries[data->currentMenuEntryId]);
    }
}

static void OptionsApp_UpdateSelectionHighlight(OptionsApp_Data *data, u32 menuEntryId) {
    if (menuEntryId == MENU_ENTRY_NONE) {
        Sprite_SetAnimCtrlSeq(data->sprites[7], 0);
        Sprite_SetAnimCtrlSeq(data->sprites[8], 0);
        Sprite_SetAnimCtrlSeq(data->sprites[15], 0);
        ToggleBgLayer(GF_BG_LYR_MAIN_0, GF_PLANE_TOGGLE_OFF);
    } else if (menuEntryId == MENU_ENTRY_6) {
        ToggleBgLayer(GF_BG_LYR_MAIN_0, GF_PLANE_TOGGLE_OFF);
        if (data->menuEntries[menuEntryId].value == 0) {  // Close
            Sprite_SetAnimCtrlSeq(data->sprites[7], 1);
            Sprite_SetAnimCtrlSeq(data->sprites[8], 0);
            Sprite_SetAnimCtrlSeq(data->sprites[15], 0);
        } else if (data->menuEntries[menuEntryId].value == 1) {  // Confirm
            Sprite_SetAnimCtrlSeq(data->sprites[7], 0);
            Sprite_SetAnimCtrlSeq(data->sprites[8], 1);
            Sprite_SetAnimCtrlSeq(data->sprites[15], 0);
        } else {  // Reset
            Sprite_SetAnimCtrlSeq(data->sprites[7], 0);
            Sprite_SetAnimCtrlSeq(data->sprites[8], 0);
            Sprite_SetAnimCtrlSeq(data->sprites[15], 1);
        }
    } else {
        BgSetPosTextAndCommit(data->bgConfig, GF_BG_LYR_MAIN_0, BG_POS_OP_SET_Y, sOptionRowBorderYCoords[OptionsApp_GetEntrySlot(data, menuEntryId)]);
        Sprite_SetAnimCtrlSeq(data->sprites[7], 0);
        Sprite_SetAnimCtrlSeq(data->sprites[8], 0);
        Sprite_SetAnimCtrlSeq(data->sprites[15], 0);
        ToggleBgLayer(GF_BG_LYR_MAIN_0, GF_PLANE_TOGGLE_ON);
    }
}

static void OptionsApp_HideBorderOnConfirmRow(OptionsApp_Data *data) {
    if (data->currentMenuEntryId == MENU_ENTRY_6) {
        ToggleBgLayer(GF_BG_LYR_MAIN_0, GF_PLANE_TOGGLE_OFF);
    }
}

static void OptionsApp_SetupSpriteRenderer(OptionsApp_Data *data) {
    GfGfx_EngineATogglePlanes(GX_PLANEMASK_OBJ, GF_PLANE_TOGGLE_ON);
    GfGfx_EngineBTogglePlanes(GX_PLANEMASK_OBJ, GF_PLANE_TOGGLE_ON);

    data->spriteRenderer = SpriteSystem_Alloc(data->heapID);
    data->spriteGfxHandler = SpriteManager_New(data->spriteRenderer);

    const OamManagerParam oamManagerParam = {
        .fromOBJmain = 0,
        .numOBJmain = 128,
        .fromAffineMain = 0,
        .numAffineMain = 32,
        .fromOBJsub = 0,
        .numOBJsub = 128,
        .fromAffineSub = 0,
        .numAffineSub = 32,
    };
    const OamCharTransferParam oamTransferParam = {
        .maxTasks = 9,
        .sizeMain = 0x400,
        .sizeSub = 0x400,
        .charModeMain = GX_OBJVRAMMODE_CHAR_1D_32K,
        .charModeSub = GX_OBJVRAMMODE_CHAR_1D_32K,
    };
    SpriteSystem_Init(data->spriteRenderer, &oamManagerParam, &oamTransferParam, 32);
    SpriteSystem_InitSprites(data->spriteRenderer, data->spriteGfxHandler, NELEMS(data->sprites));

    ResdatIdList fileIdList = {
        .charRes = NARC_resdat_resdat_00000022_bin,
        .plttRes = NARC_resdat_resdat_00000023_bin,
        .cellRes = NARC_resdat_resdat_00000021_bin,
        .animRes = NARC_resdat_resdat_00000020_bin,
        .mcelRes = 0xFFFF,
        .manmRes = 0xFFFF,
        .headerId = NARC_resdat_resdat_00000077_bin,
    };
    SpriteSystem_LoadResourceDataFromFileIdList(data->spriteRenderer, data->spriteGfxHandler, &fileIdList);

    G2dRenderer_SetSubSurfaceCoords(SpriteSystem_GetRenderer(data->spriteRenderer), FX32_CONST(0), FX32_CONST(256));
}

static void OptionsApp_FreeSpriteRenderer(OptionsApp_Data *data) {
    SpriteSystem_DestroySpriteManager(data->spriteRenderer, data->spriteGfxHandler);
    SpriteSystem_Free(data->spriteRenderer);
    data->spriteGfxHandler = NULL;
}

static void OptionsApp_SetupSprites(OptionsApp_Data *data) {
    for (u16 i = 0; i < NELEMS(data->sprites); i++) {
        // Slot 0 is the retired Text Speed cursor button: every row is a
        // carousel now, so it is never created and nothing can redraw it.
        if (i == 0) {
            data->sprites[i] = NULL;
            continue;
        }
        data->sprites[i] = SpriteSystem_CreateSpriteFromResourceHeader(data->spriteRenderer, data->spriteGfxHandler, &sOptionsAppSpriteTemplates[i]);
        thunk_Sprite_SetPriority(data->sprites[i], 2);
        Sprite_SetAnimActiveFlag(data->sprites[i], TRUE);
    }

    Sprite_SetDrawFlag(data->sprites[7], TRUE);
}

static BOOL OptionsApp_ConfirmAndQuitButtonsAreDoneAnimating(OptionsApp_Data *data) {
    if (Sprite_IsAnimated(data->sprites[7]) == 0 && Sprite_IsAnimated(data->sprites[8]) == 0) {
        return FALSE;
    }

    return TRUE;
}
