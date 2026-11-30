#ifndef POKEHEARTGOLD_GF_RTC_H
#define POKEHEARTGOLD_GF_RTC_H

#include <nitro/rtc/ARM9/api.h>

#include "system.h"

#include "save.h"

typedef enum RTC_TimeOfDay {
    RTC_TIMEOFDAY_MORN = 0,
    RTC_TIMEOFDAY_DAY,
    RTC_TIMEOFDAY_EVE,
    RTC_TIMEOFDAY_NITE,
    RTC_TIMEOFDAY_LATE, // not produced anymore: the in-game clock's season table folds late night into NITE; kept so consumers and the wild-param mapping stay simple
    RTC_TIMEOFDAY_COUNT,
} TIMEOFDAY;

typedef enum TimeOfDayWildParam {
    TIMEOFDAY_WILD_MORN,
    TIMEOFDAY_WILD_DAY,
    TIMEOFDAY_WILD_NITE,
    TIMEOFDAY_WILD_MAX,
} TimeOfDayWildParam;

struct GF_RTC_DateTime {
    RTCDate date;
    RTCTime time;
};

// In-game clock: replaces the real time-of-day. Runs only while the game runs (Timer3-based, so
// sleep/DS-off freezes it). 12 in-game seconds pass per real second: 1 in-game day (86400 in-game
// s) = 120 real min. Saved in SysInfo.game_clock_seconds; date/weekday/month/year stay real.
#define GAME_CLOCK_SECONDS_PER_DAY 86400
#define GAME_CLOCK_START_SECONDS   (10 * 3600) // seed for new games and pre-clock saves: 10:00
#define GAME_CLOCK_SECONDS_PER_REAL_SECOND 12 // clock rate: 12 in-game seconds per real second

typedef enum GameClockSeason {
    SEASON_SPRING,
    SEASON_SUMMER,
    SEASON_AUTUMN,
    SEASON_WINTER,
} GameClockSeason;

void GF_GameClock_Start(SaveData *saveData); // bind saved clock to the frame update; seeds it when never seeded
u32 GF_GameClock_GetTotalSeconds(void);      // total in-game seconds; 0 while no clock bound (before NewGame/Continue)
s64 GF_RTC_RealDateTimeToSec(void);          // real date + real hardware time, for elapsed-real-time users
GameClockSeason GF_RTC_GetSeason(void);      // season from the real month (northern hemisphere)

BOOL IsNighttime(void);
void GF_RTC_CopyTime(RTCTime *time);
void GF_RTC_CopyDate(RTCDate *date);
void GF_RTC_CopyDateTime(RTCDate *date, RTCTime *time);
TIMEOFDAY GF_RTC_GetTimeOfDay(void);
TIMEOFDAY GF_RTC_GetTimeOfDayByHour(s32 hour);
int GF_RTC_GetPeriodStartHour(GameClockSeason season, TIMEOFDAY period); // first hour whose row shows `period` (MORN/EVE start)
TimeOfDayWildParam GF_RTC_GetTimeOfDayWildParam(void);
TimeOfDayWildParam GF_RTC_GetTimeOfDayWildParamByHour(s32 hour);
void GF_InitRTCWork(void);
void GF_RTC_UpdateOnFrame(void);
s32 GF_RTC_TimeToSec(void);
s32 GF_RTC_GetDayOfYear(const RTCDate *date);
void GF_RTC_UnfreezeTime(void);
void GF_RTC_SetAndFreezeTime(s32 hour, s32 minute);

// doesn't match as a static inline
#define RngSeedFromRTC() ({                                                                                                                      \
    RTCDate date;                                                                                                                                \
    RTCTime time;                                                                                                                                \
    GF_RTC_CopyDateTime(&date, &time);                                                                                                           \
    date.year + date.month * 0x100 * date.day * 0x10000 + time.hour * 0x10000 + (time.minute + time.second) * 0x1000000 + gSystem.vblankCounter; \
})

#endif // POKEHEARTGOLD_GF_RTC_H
