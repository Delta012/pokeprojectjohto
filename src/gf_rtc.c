#include "gf_rtc.h"

#include "global.h"

#include "sav_system_info.h"
#include "timer_3.h"

struct GFRtcWork {
    BOOL getDateTimeSuccess;
    BOOL getDateTimeLock;
    s32 getDateTimeSleep;
    RTCResult getDateTimeErrorCode;
    RTCDate date;       // 10
    RTCTime time;       // 20
    RTCDate date_async; // 2C
    RTCTime time_async; // 3C

    // used for rendering photos
    s32 frozenTimeState; // 3: in photo state; 0: normal operation
    RTCTime frozenTime;  // when frozenTimeState is 3, this is the time returned

    RTCTime real_time; // raw hardware time, kept even while the time-of-day is the in-game clock
};

struct GFRtcWork sRTCWork;

static SysInfo *sGameClockSys;     // set by GF_GameClock_Start; the counter lives inside the save
static u64 sGameClockStartTicks;   // Timer3 ticks when the clock was bound
static u64 sGameClockConsumedSecs; // real seconds already folded into game_clock_seconds

static void GF_RTC_GetDateTime(struct GFRtcWork *work);
static void GF_RTC_UnfreezeTimeInternal(struct GFRtcWork *work);
static void GF_GameClock_UpdateOnFrame(void);

static inline RTCDate *getDate(struct GFRtcWork *work) {
    return &work->date;
}

static inline RTCTime *getTime(struct GFRtcWork *work) {
    return (work->frozenTimeState == 3) ? &work->frozenTime : &work->time;
}

void GF_InitRTCWork(void) {
    RTC_Init();
    memset(&sRTCWork, 0, sizeof(sRTCWork));
    sRTCWork.getDateTimeSuccess = FALSE;
    sRTCWork.getDateTimeLock = FALSE;
    sRTCWork.getDateTimeSleep = 0;
    GF_RTC_GetDateTime(&sRTCWork);
    GF_RTC_UnfreezeTimeInternal(&sRTCWork);
}

void GF_RTC_UpdateOnFrame(void) {
    GF_GameClock_UpdateOnFrame();
    if (!sRTCWork.getDateTimeLock && ++sRTCWork.getDateTimeSleep > 10) {
        sRTCWork.getDateTimeSleep = 0;
        GF_RTC_GetDateTime(&sRTCWork);
    }
}

static void GF_RTC_GetDateTime_Callback(RTCResult result, void *arg) {
    struct GFRtcWork *work = arg;
    work->getDateTimeErrorCode = result;
    GF_ASSERT(result == RTC_RESULT_SUCCESS);
    work->getDateTimeSuccess = TRUE;
    work->date = work->date_async;
    work->real_time = work->time_async; // raw hardware time for GF_RTC_RealDateTimeToSec users
    if (sGameClockSys == NULL) {
        work->time = work->time_async; // no clock bound yet (title screen): hardware time still drives the time-of-day
    }
    work->getDateTimeLock = FALSE;
}

static void GF_RTC_GetDateTime(struct GFRtcWork *work) {
    work->getDateTimeLock = TRUE;
    work->getDateTimeErrorCode = RTC_GetDateTimeAsync(&work->date_async, &work->time_async, GF_RTC_GetDateTime_Callback, work);
    GF_ASSERT(work->getDateTimeErrorCode == RTC_RESULT_SUCCESS);
}

void GF_GameClock_Start(SaveData *saveData) {
    SysInfo *sys_info = Save_SysInfo_Get(saveData);

    if (sys_info->game_clock_seconds == 0) {
        // never seeded: zero-cleared block (new game) or a save written before the in-game clock existed
        sys_info->game_clock_seconds = GAME_CLOCK_START_SECONDS;
    }
    sGameClockSys = sys_info;
    sGameClockStartTicks = GetTimer3Ticks();
    sGameClockConsumedSecs = 0;
}

static void GF_GameClock_UpdateOnFrame(void) {
    u64 elapsedSecs;

    if (sGameClockSys == NULL) {
        return;
    }
    // Timer3 counts hardware time even while the game lags, and stops when the CPU halts (sleep/off)
    elapsedSecs = Timer3TicksToSeconds(GetTimer3Ticks() - sGameClockStartTicks);
    if (elapsedSecs > sGameClockConsumedSecs) {
        // A legit frame never spans > a few real seconds; a huge delta means the
        // tick source hiccuped - resync and drop it instead of teleporting the clock.
        u64 delta = elapsedSecs - sGameClockConsumedSecs;
        if (delta > 300) {
            sGameClockConsumedSecs = elapsedSecs;
        } else {
            // 12 in-game seconds per real second: one in-game day (86400 in-game s) passes in 120 real min
            sGameClockSys->game_clock_seconds += (u32)GAME_CLOCK_SECONDS_PER_REAL_SECOND * delta;
            sGameClockConsumedSecs = elapsedSecs;
        }
    }
    // The in-game clock drives the time-of-day: decode the counter into the work cache every frame.
    // In-game seconds land on multiples of 12 except the 10:00 seed.
    u32 total = sGameClockSys->game_clock_seconds;
    sRTCWork.time.hour = (total / 3600) % 24;
    sRTCWork.time.minute = (total / 60) % 60;
    sRTCWork.time.second = total % 60;
}

u32 GF_GameClock_GetTotalSeconds(void) {
    return (sGameClockSys != NULL) ? sGameClockSys->game_clock_seconds : 0;
}

s64 GF_RTC_RealDateTimeToSec(void) {
    return RTC_ConvertDateTimeToSecond(getDate(&sRTCWork), &sRTCWork.real_time);
}

GameClockSeason GF_RTC_GetSeason(void) {
    static const u8 sSeasonByMonth[12] = {
        SEASON_WINTER, SEASON_WINTER, SEASON_SPRING, SEASON_SPRING, SEASON_SPRING, SEASON_SUMMER,
        SEASON_SUMMER, SEASON_SUMMER, SEASON_AUTUMN, SEASON_AUTUMN, SEASON_AUTUMN, SEASON_WINTER,
    };

    return (GameClockSeason)sSeasonByMonth[getDate(&sRTCWork)->month - 1];
}

static void GF_RTC_SetAndFreezeTimeInternal(struct GFRtcWork *work, s32 hour, s32 minute) {
    work->frozenTimeState = 3;
    work->frozenTime.hour = hour;
    work->frozenTime.minute = minute;
}

static void GF_RTC_UnfreezeTimeInternal(struct GFRtcWork *work) {
    work->frozenTimeState = 0;
}

void GF_RTC_CopyDateTime(RTCDate *date, RTCTime *time) {
    GF_ASSERT(sRTCWork.getDateTimeSuccess == TRUE);
    *date = *getDate(&sRTCWork);
    *time = *getTime(&sRTCWork);
}

void GF_RTC_CopyTime(RTCTime *time) {
    GF_ASSERT(sRTCWork.getDateTimeSuccess == TRUE);
    *time = *getTime(&sRTCWork);
}

void GF_RTC_CopyDate(RTCDate *date) {
    GF_ASSERT(sRTCWork.getDateTimeSuccess == TRUE);
    *date = *getDate(&sRTCWork);
}

s32 GF_RTC_TimeToSec(void) {
    RTCTime *time = getTime(&sRTCWork);
    return 60 * time->minute + 3600 * time->hour + time->second;
}

static inline BOOL IsLeapYear(s32 year) {
    return ((year % 4) == 0 && (year % 100) != 0) || ((year % 400) == 0);
}

s32 GF_RTC_GetDayOfYear(const RTCDate *date) {
    s32 days;
    static const u16 sGF_DaysPerMonth[] = {
        0,   // Jan
        31,  // Feb
        59,  // Mar
        90,  // Apr
        120, // May
        151, // Jun
        181, // Jul
        212, // Aug
        243, // Sep
        273, // Oct
        304, // Nov
        334, // Dec
    };
    days = date->day;
    days += sGF_DaysPerMonth[date->month - 1];
    if (date->month >= 3 && IsLeapYear(date->year)) {
        days++;
    }
    //    {
    //        int check;
    //        date_stack = *date;
    //        date_stack.month = 1;
    //        date_stack.day = 1;
    //        check = RTC_ConvertDateToDay(date) - RTC_ConvertDateToDay(&date_stack);
    //        if (check + 1 != days) {
    //            OS_Printf("%d(Nitro) != %d(InHouse)", check + 1, days);
    //        }
    //        GF_ASSERT(check + 1 == days);
    //    }
    return days;
}

BOOL IsNighttime(void) {
    switch (GF_RTC_GetTimeOfDay()) {
    case RTC_TIMEOFDAY_NITE:
    case RTC_TIMEOFDAY_LATE:
        return TRUE;
    default:
        return FALSE;
    }
}

TIMEOFDAY GF_RTC_GetTimeOfDay(void) {
    RTCTime time;
    GF_RTC_CopyTime(&time);
    return GF_RTC_GetTimeOfDayByHour(time.hour);
}

TimeOfDayWildParam GF_RTC_GetTimeOfDayWildParam(void) {
    RTCTime time;
    GF_RTC_CopyTime(&time);
    return GF_RTC_GetTimeOfDayWildParamByHour(time.hour);
}

// In-game hour -> day period, per real-calendar season (rows = SEASON_* enum).
// Start included, end excluded: spring morning 5-10 day 10-17 evening 17-20 night 20-5;
// summer 4/9/19/21; autumn 6/10/18/20; winter 7/11/17/19 (each row wraps night past midnight).
// RTC_TIMEOFDAY_LATE is no longer produced (the four goal periods replace the vanilla five).
static const u8 sTimeOfDayBySeasonHour[4][24] = {
    /* spring */ RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_EVE, RTC_TIMEOFDAY_EVE, RTC_TIMEOFDAY_EVE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE,
    /* summer */ RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_EVE, RTC_TIMEOFDAY_EVE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE,
    /* autumn */ RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_EVE, RTC_TIMEOFDAY_EVE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE,
    /* winter */ RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_MORN, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_DAY, RTC_TIMEOFDAY_EVE, RTC_TIMEOFDAY_EVE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE, RTC_TIMEOFDAY_NITE,
};

int GF_RTC_GetPeriodStartHour(GameClockSeason season, TIMEOFDAY period) {
    int hour;
    for (hour = 0; hour < 24; hour++) {
        if (sTimeOfDayBySeasonHour[season][hour] == (u8)period) {
            return hour;
        }
    }
    return 0;
}

TIMEOFDAY GF_RTC_GetTimeOfDayByHour(s32 hour) {
    GF_ASSERT(hour >= 0 && hour < 24);
    return (TIMEOFDAY)sTimeOfDayBySeasonHour[GF_RTC_GetSeason()][hour];
}

TimeOfDayWildParam GF_RTC_GetTimeOfDayWildParamByHour(s32 hour) {
    switch (GF_RTC_GetTimeOfDayByHour(hour)) {
    case RTC_TIMEOFDAY_MORN:
        return TIMEOFDAY_WILD_MORN;
    case RTC_TIMEOFDAY_DAY:
    case RTC_TIMEOFDAY_EVE:
        return TIMEOFDAY_WILD_DAY;
    default:
        return TIMEOFDAY_WILD_NITE;
    }
}

void GF_RTC_UnfreezeTime(void) {
    GF_RTC_UnfreezeTimeInternal(&sRTCWork);
}

void GF_RTC_SetAndFreezeTime(s32 hour, s32 minute) {
    GF_RTC_SetAndFreezeTimeInternal(&sRTCWork, hour, minute);
}
