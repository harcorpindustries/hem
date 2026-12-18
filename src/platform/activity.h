/*
 * Keep a run going at full speed while it runs: the operating system is told that the process
 * is doing work the user asked for, so it does not nap the process or let the system fall
 * asleep while idle.
 *
 *   macOS    an NSProcessInfo activity (NSActivityUserInitiated |
 *            NSActivityIdleSystemSleepDisabled): no App Nap, no timer coalescing, no idle
 *            system sleep; the display may still sleep
 *   Windows  a power request (PowerRequestSystemRequired): no idle system sleep
 *   others   nothing
 *
 * The activity is counted: it is held from the first hem_activity_begin to the last matching
 * hem_activity_end, from any thread, so a run in the app, an MCP job and an API run can
 * overlap.
 */
#ifndef HEM_PLATFORM_ACTIVITY_H
#define HEM_PLATFORM_ACTIVITY_H

void hem_activity_begin(void);
void hem_activity_end(void);

/** Begin when `want` and not yet held by this holder, end when held and not `want`; `held`
 *  is the holder's flag (start it at 0). For loops that know each frame whether a run goes. */
void hem_activity_hold(int *held, int want);

/** Holders now. */
int hem_activity_count(void);

/** 1 while the operating system's activity is held (always 0 where there is none). */
int hem_activity_os_held(void);

#endif
