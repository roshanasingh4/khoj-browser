// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_TIME_LIMIT_H_
#define CHROME_BROWSER_KHOJ_KHOJ_TIME_LIMIT_H_

#include <string>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"

namespace content {
class WebContents;
}

// A daily limit for time on sites that are not learning sites
// (docs/adr/0022-daily-time-limits.md). Off by default.
//
// Who sets it: a guardian at khoj://guardian (stored with the PIN, see
// khoj_guardian.h), or a school with the Windows registry values
// DailyTimeLimitMinutes and WeekendTimeLimitMinutes under
// HKLM\SOFTWARE\Policies\Khoj (docs/school-setup.md). The school's values
// win, as operating-system policies win over the guardian's settings.
//
// What counts: the time that learning time measures (khoj_learning.h: a
// normal, non-private window in front, the student active in the last 90
// seconds or the tab playing sound, counted in 15-second ticks), on an
// http or https page that the classifier (khoj_classifier.h) did not find
// to be learning. Learning sites, and pages of mixed sites such as YouTube
// that matched a topic, never count. The student's own corrections on
// khoj://learning do not change what counts.
//
// When the time is used up, the page on screen and any new page of a site
// that is neither a learning nor a mixed site open khoj://blocked with the
// reason "timelimit". Pages of mixed sites still open and are checked as
// they are used. A guardian can add time for today with the PIN on that
// page. Five minutes before, a small pop-up says so (on computers).
//
// Only today's total is kept, in <user data dir>/Khoj Guardian/
// time-limit.json, with the date, extra minutes and whether the heads-up
// was shown. It covers every profile, never leaves the device, and resets
// at midnight in the device's local time.
namespace khoj {

// Minutes left when the heads-up is shown.
inline constexpr int kTimeLimitHeadsUpMinutes = 5;
// A guardian can add at most this many minutes in one day.
inline constexpr int kMaxExtraMinutesPerDay = 240;

enum class TimeLimitSource {
  kNone,          // No limit.
  kGuardian,      // Set on khoj://guardian.
  kSchool,        // Set by the school's policy.
  kOffBySchool,   // The school's policy turned limits off.
};

// The limit, as read from the guardian's settings and the school's policy.
struct TimeLimitConfig {
  TimeLimitSource source = TimeLimitSource::kNone;
  int weekday_minutes = 0;  // Monday to Friday. 0: no limit.
  int weekend_minutes = 0;  // Saturday and Sunday. 0: no limit.
};

// Today, as kept in time-limit.json.
struct TimeLimitDay {
  std::string date;  // YYYY-MM-DD, local time.
  int used_seconds = 0;
  int extra_minutes = 0;
  bool heads_up_shown = false;
};

// One per browser process (khoj_services.h). UI thread only.
class TimeLimit {
 public:
  TimeLimit();
  TimeLimit(const TimeLimit&) = delete;
  TimeLimit& operator=(const TimeLimit&) = delete;
  ~TimeLimit();

  // Reads the settings and today's file.
  void Start();
  // Reads the settings again (the guardian changed them).
  void Reload();
  // Writes today's total if it changed (finishes before shutdown).
  void Flush();

  // Called by the learning tracker on every tick that it measures, for the
  // tab on screen. `learning` is true if the classifier found the page to
  // be learning. Counts the time, shows the heads-up and, once the time is
  // used up, opens the block page in the tab.
  void OnTick(content::WebContents* contents,
              bool learning,
              base::TimeDelta tick);

  // True if a limit applies today and its time is used up. False until the
  // settings are read.
  bool IsTimeUp();

  // True if the guardian may add time today with the PIN: the limit is the
  // guardian's (not the school's) and today's extra time is not at its
  // maximum.
  bool CanAddTime();

  // Adds `minutes` (15, 30 or 60) for today. The caller checked the PIN.
  // Returns false if CanAddTime() is false or `minutes` is not allowed.
  bool AddTime(int minutes);

  // The state for khoj://learning, the new tab page, khoj://guardian and
  // khoj://blocked: "source" ("none", "guardian", "school", "schoolOff"),
  // "active" (a limit applies today), "weekend", "limitMinutes" (with extra
  // time), "extraMinutes", "usedMinutes", "remainingMinutes", "timeUp",
  // "weekdayMinutes", "weekendMinutes", "canAddTime".
  base::DictValue GetStatus();

 private:
  void OnConfigRead(TimeLimitConfig config);
  void OnDayRead(TimeLimitDay day);
  // Starts a new day at midnight.
  void RollOver();
  // Today's limit in minutes with extra time, or 0 for no limit.
  int TodayLimitMinutes() const;
  int RemainingSeconds() const;
  void ShowHeadsUp(content::WebContents* contents);

  bool config_loaded_ = false;
  bool day_loaded_ = false;
  TimeLimitConfig config_;
  TimeLimitDay today_;
  bool dirty_ = false;
  scoped_refptr<base::SequencedTaskRunner> file_runner_;
  base::RepeatingTimer save_timer_;
  base::WeakPtrFactory<TimeLimit> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_TIME_LIMIT_H_
