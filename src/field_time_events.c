#include "field_time_events.h"

#include "global.h"

#include "constants/sprites.h"

#include "pokeathlon/pokeathlon_save.h"

#include "apricorn_tree.h"
#include "friend_group.h"
#include "gf_3d_render.h"
#include "map_object.h"
#include "overlay_01.h"
#include "field/field_effect_manager.h"
#include "roamer.h"
#include "sav_system_info.h"
#include "save_misc_data.h"
#include "save_wifi_history.h"
#include "script.h"
#include "script_manager.h"
#include "sys_vars.h"
#include "friend_group_access.h"
#include "apricorn_box.h"
#include "frontier_field_support.h"
#include "field_misc_events.h"
#include "gear_phone_ring_manager.h"
#include "safari_zone_encounters.h"

void FieldSystem_StartBugContestTimer(FieldSystem *fieldSystem) {
    RTCDate date;
    RTCTime time;
    static u32 sLastIngameHour; // RAM-only; re-detected after soft reset
    static u32 sLastIngameHalfDays; // RAM-only; re-detected after soft reset
    u32 ingameHour = GF_GameClock_GetTotalSeconds() / 3600;
    u32 halfDays = GF_GameClock_GetTotalSeconds() / (GAME_CLOCK_SECONDS_PER_DAY / 2);
    SysInfo *si = Save_SysInfo_Get(fieldSystem->saveData);
    SysInfo_RTC *sysinfo = Save_SysInfo_RTC_Get(fieldSystem->saveData);
    if (!sysinfo->initialized) {
        return;
    }
    GF_RTC_CopyDateTime(&date, &time);
    FieldSystem_CheckDayChange(fieldSystem, sysinfo, &date);
    FieldSystem_CheckTimeAdvance(fieldSystem, sysinfo, &date, &time);
    // Apricorn regrowth follows the in-game clock: checked at every in-game hour change,
    // window itself is APRICORN_REGROW_INGAME_HOURS in apricorn_tree_sys.c
    if (ingameHour != sLastIngameHour) {
        sLastIngameHour = ingameHour;
        FieldSystem_RegrowApricornTrees(fieldSystem);
    }
    // Staged safari area growth: once Object Arrangement is unlocked (objectUnlockLevel != 0),
    // 6 timed steps walk the areas through the 7 object-level boost tiers (getObjectLevelBoost):
    // step k waits k half in-game days (0.5, 1, 1.5, 2, 2.5, 3) and raises the areas one tier.
    // Anchor + step count are saved in SysInfo (anchor 0 = seed it now); run-end level bonuses
    // still stack on top, staging stops at tier 7.
    if (halfDays != sLastIngameHalfDays) {
        sLastIngameHalfDays = halfDays;
        if (si->safari_growth_points < 6) {
            SafariZone *zone = Save_SafariZone_Get(fieldSystem->saveData);
            if (SafariZone_GetObjectUnlockLevel(zone) != 0) {
                if (si->safari_growth_anchor_halfdays == 0) {
                    si->safari_growth_anchor_halfdays = (u16)halfDays;
                } else if ((u16)(halfDays - si->safari_growth_anchor_halfdays) >= (u16)(si->safari_growth_points + 1)) {
                    int points;
                    si->safari_growth_anchor_halfdays = (u16)halfDays;
                    si->safari_growth_points++;
                    points = SafariZone_PointsToNextAreaLevel(zone);
                    if (points > 0) {
                        SaveData_SafariZone_CheckAreasWithUpdatedEncounters(fieldSystem->saveData, points);
                    }
                }
            }
        }
    }
}

void FieldSystem_CheckDayChange(FieldSystem *fieldSystem, SysInfo_RTC *sysinfo, RTCDate *date) {
    u32 day = RTC_ConvertDateToDay(date);
    if (day < (u32)(sysinfo->days_since_nitro_epoch)) {
        sysinfo->days_since_nitro_epoch = day;
        return;
    }
    if (day <= sysinfo->days_since_nitro_epoch) {
        return;
    }
    FieldSystem_HandleDaysPassed(fieldSystem, day - sysinfo->days_since_nitro_epoch);
    sysinfo->days_since_nitro_epoch = day;
}

void FieldSystem_CheckTimeAdvance(FieldSystem *fieldSystem, SysInfo_RTC *sysinfo, RTCDate *date, RTCTime *time) {
    u32 game_now = GF_GameClock_GetTotalSeconds();
    static u32 sLastIngameSeconds; // RAM-only sync anchor; reset each process (soft reset returns to the title)

    // Everything time-driven here follows the IN-GAME clock: call-answer window, call
    // cadence, Shaymin reset and the bug-contest window.
    if (sLastIngameSeconds == 0 || game_now < sLastIngameSeconds) {
        sLastIngameSeconds = game_now; // first frame after boot/load: no jump
    } else {
        // unanswered-call expiry; window = maxActiveDuration in the ring manager
        GearPhoneRingManager_HandleTimeAdvance(FieldSystem_GetGearPhoneRingManager(fieldSystem), game_now);
        u32 game_minutes = (game_now - sLastIngameSeconds) / 60;
        if (game_minutes > 0) {
            sLastIngameSeconds += game_minutes * 60;
            FieldSystem_HandleMinutesPassed(fieldSystem, game_minutes, time);
        }
    }

    // Saved mirror: date stays real, time is now the in-game clock (GF_RTC_CopyDateTime returns that mix),
    // so Field_GetHour/TimeOfDay/WildParam — scripts, battle, radio — see the in-game hour.
    sysinfo->date = *date;
    sysinfo->time = *time;
}

void FieldSystem_HandleDaysPassed(FieldSystem *fieldSystem, int days) {
    ClearDailyFlags(fieldSystem);
    Save_DullBadges(fieldSystem->saveData, days); // reset badge shininess..?
    Save_FriendGroup_AdvanceSeeds(Save_FriendGroup_Get(fieldSystem->saveData), days);
    Roamers_SetRand(Save_Roamers_Get(fieldSystem->saveData), Save_FriendGroup_GetCurrentSeed(Save_FriendGroup_Get(fieldSystem->saveData)));
    Party_UpdatePokerus(SaveArray_Party_Get(fieldSystem->saveData), days);
    Save_LCRNGAdvanceLotoID(fieldSystem->saveData, (u16)days);
    Save_VarsFlags_RandomizeVar4041(fieldSystem->saveData);
    BattleTower_InitSeed(fieldSystem->saveData);
    WiFiHistory_UpgradeAllLocationsState(Save_WiFiHistory_Get(fieldSystem->saveData));
    PhoneCallPersistentState_BlackBeltKenji_UpdateWaitDays(SaveData_GetPhoneCallPersistentState(fieldSystem->saveData), days);
    ApricornBox_AddJuiceMildnessForDays(Save_ApricornBox_Get(fieldSystem->saveData), days);
    PokeathlonSave_ResetDailyItemsBought(Save_Pokeathlon_Get(fieldSystem->saveData));
    Save_VarsFlags_UpdateBuenasPasswordSet(Save_VarsFlags_Get(fieldSystem->saveData));
}

void FieldSystem_HandleMinutesPassed(FieldSystem *fieldSystem, u32 minutes, RTCTime *time) {
    // minutes are in-game minutes: phone call cadence, Shaymin form reset and the bug-contest
    // window all follow the in-game clock (contest = BUG_CONTEST_INGAME_MINUTES, 6 in-game h = 30 real min)
    GearPhoneRingManager_AddMinutes(FieldSystem_GetGearPhoneRingManager(fieldSystem), minutes, 0);
    FieldSystem_IncrementBugContestTimer(fieldSystem, minutes);
    Party_TryResetShaymin(SaveArray_Party_Get(fieldSystem->saveData), minutes, time);
}

TIMEOFDAY Field_GetTimeOfDay(FieldSystem *fieldSystem) {
    return GF_RTC_GetTimeOfDayByHour(Save_SysInfo_RTC_Get(fieldSystem->saveData)->time.hour);
}

TimeOfDayWildParam Field_GetTimeOfDayWildParam(FieldSystem *fieldSystem) {
    return GF_RTC_GetTimeOfDayWildParamByHour(Save_SysInfo_RTC_Get(fieldSystem->saveData)->time.hour);
}

u32 Field_GetMonth(FieldSystem *fieldSystem) {
    return Save_SysInfo_RTC_Get(fieldSystem->saveData)->date.month;
}

u32 Field_GetDay(FieldSystem *fieldSystem) {
    return Save_SysInfo_RTC_Get(fieldSystem->saveData)->date.day;
}

u32 Field_GetHour(FieldSystem *fieldSystem) {
    return Save_SysInfo_RTC_Get(fieldSystem->saveData)->time.hour;
}

void FieldSystem_GetAdventureStartTime(FieldSystem *fieldSystem, RTCDate *date, RTCTime *time) {
    SysInfo_RTC *sysinfo = Save_SysInfo_RTC_Get(fieldSystem->saveData);
    RTC_ConvertSecondToDateTime(date, time, sysinfo->seconds_since_nitro_epoch);
}

void FieldSystem_GetGameClearTime(FieldSystem *fieldSystem, RTCDate *date, RTCTime *time) {
    SysInfo_RTC *sysinfo = Save_SysInfo_RTC_Get(fieldSystem->saveData);
    RTC_ConvertSecondToDateTime(date, time, sysinfo->seconds_at_game_clear);
}

void FieldSystem_SetGameClearTime(FieldSystem *fieldSystem) {
    SysInfo_RTC *sysinfo = Save_SysInfo_RTC_Get(fieldSystem->saveData);
    sysinfo->seconds_at_game_clear = GF_RTC_RealDateTimeToSec(); // real timestamp; the in-game clock is not a calendar
}

UnusedFieldModel *UnusedFieldModel_New(FieldSystem *fieldSystem, enum HeapID heapID) {
    UnusedFieldModel *model = Heap_Alloc(heapID, sizeof(UnusedFieldModel));
    MI_CpuClear8(model, sizeof(UnusedFieldModel));
    model->heapID = heapID;
    UnusedFieldModel_Load(fieldSystem, model);
    return model;
}

void UnusedFieldModel_Delete(UnusedFieldModel *model) {
    UnusedFieldModel_Unload(model);
    Heap_Free(model);
}

void FieldSystem_RegrowApricornTrees(FieldSystem *fieldSystem) {
    APRICORN_TREE *trees = Save_FieldApricornTrees_Get(fieldSystem->saveData);
    ApricornTrees_RegrowEmpty(trees);
}

void UnusedFieldModel_Load(FieldSystem *fieldSystem, UnusedFieldModel *model) {
    FieldEffectManager *fieldEffectManager = fieldSystem->fieldEffectManager;
    model->modelFile = Heap_Alloc(model->heapID, FieldEffectManager_GetNarcMemberSize(fieldEffectManager, 31));
    FieldEffectManager_ReadNarcMember(fieldEffectManager, 31, model->modelFile);
    GF3dRender_InitObjFromHeader(&model->renderObj, &model->model, &model->modelFile);
}

void UnusedFieldModel_Unload(UnusedFieldModel *model) {
    FieldEffectManager_HeapFree(model->modelFile); // function frees modelFile to heap
}

BOOL FieldSystem_ApricornTreeObject_HasApricorn(FieldSystem *fieldSystem, LocalMapObject *mapObject) {
    if (mapObject == NULL) {
        return FALSE;
    }
    u32 id = MapObject_GetSpriteID(mapObject);
    if (id != SPRITE_BONGURI_R && id != SPRITE_BONGURI_Y && id != SPRITE_BONGURI_B && id != SPRITE_BONGURI_G && id != SPRITE_BONGURI_P && id != SPRITE_BONGURI_W && id != SPRITE_BONGURI_BK) {
        return FALSE;
    }
    if (FieldSystem_ApricornTree_HasApricorn(fieldSystem, mapObject) != TRUE) {
        return FALSE;
    }
    return TRUE;
}

BOOL FieldSystem_ApricornTree_PickApricorn(FieldSystem *fieldSystem, LocalMapObject *mapObj) {
    ApricornTrees_PickApricorn(Save_FieldApricornTrees_Get(fieldSystem->saveData), MapObject_GetParam(mapObj, 0));
    return TRUE;
}

BOOL FieldSystem_ApricornTree_HasApricorn(FieldSystem *fieldSystem, LocalMapObject *mapObj) {
    APRICORN_TREE *trees = Save_FieldApricornTrees_Get(fieldSystem->saveData);
    int idx = MapObject_GetParam(mapObj, 0);
    return ApricornTrees_HasApricorn(trees, idx);
}

u32 FieldSystem_ApricornTree_TryGetApricorn(FieldSystem *fieldSystem, LocalMapObject *mapObject) {
    return ApricornTrees_TryGetApricorn(Save_FieldApricornTrees_Get(fieldSystem->saveData), MapObject_GetParam(mapObject, 0));
}

int FieldSystem_ApricornTree_GetApricorn(FieldSystem *fieldSystem, LocalMapObject *mapObject) {
    return ApricornTrees_GetApricorn(Save_FieldApricornTrees_Get(fieldSystem->saveData), MapObject_GetParam(mapObject, 0));
}
