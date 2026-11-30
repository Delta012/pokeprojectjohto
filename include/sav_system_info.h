#ifndef POKEHEARTGOLD_SAV_SYSTEM_INFO_H
#define POKEHEARTGOLD_SAV_SYSTEM_INFO_H

#include <nitro/rtc/ARM9/api.h>

#include "save.h"

typedef struct SysInfo_RTC {
    BOOL initialized;
    RTCDate date;
    RTCTime time;
    s32 days_since_nitro_epoch;
    s64 seconds_since_nitro_epoch;
    s64 seconds_at_game_clear;
    u32 unused_penalty_minutes; // retired RTC anti-cheat penalty: changing the real clock is a player choice; kept for save layout
} SysInfo_RTC;

typedef struct SysInfo {
    s64 rtc_offset;
    u8 mac_address[6];
    u8 birth_month;
    u8 birth_day;
    SysInfo_RTC rtc_info;
    u8 mysteryGiftActive;
    s32 dwcProfileId;
    u32 game_clock_seconds; // 0x50 in-game clock: total in-game seconds (86400/day); 0 = never seeded (zeroed init or pre-clock save)
    u16 safari_growth_anchor_halfdays; // 0x54 staged safari area growth: anchor in half-in-game-day units; 0 = never seeded
    u16 safari_growth_points; // 0x56 staged area level points given; the next point waits (points+1) half in-game days
    u8 padding_58[4];
} SysInfo;

u32 Save_SysInfo_sizeof(void);
void Save_SysInfo_Init(SysInfo *sys_info);
SysInfo *Save_SysInfo_Get(SaveData *saveData);
SysInfo_RTC *Save_SysInfo_RTC_Get(SaveData *saveData);
void Save_SysInfo_InitFromSystem(SysInfo *sys_info);
BOOL Save_SysInfo_MacAddressIsMine(SysInfo *sys_info);
BOOL Save_SysInfo_RTCOffsetIsMine(SysInfo *sys_info);
u8 Save_SysInfo_GetBirthMonth(SysInfo *sys_info);
u8 Save_SysInfo_GetBirthDay(SysInfo *sys_info);
u8 Save_SysInfo_GetMysteryGiftActive(SysInfo *sys_info);
void Save_SysInfo_SetMysteryGiftActive(SysInfo *sys_info, u8);
s32 Save_SysInfo_GetDwcProfileId(SysInfo *sys_info);
void Save_SysInfo_SetDwcProfileId(SysInfo *sys_info, s32);
void Save_SysInfo_RTC_Init(SysInfo_RTC *rtc_info);
void SysInfoRTC_HandleContinueOnNewConsole(SysInfo_RTC *rtc_info);

#endif
