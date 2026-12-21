// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_EYE_CARE_H_
#define CHROME_BROWSER_KHOJ_KHOJ_EYE_CARE_H_

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "build/build_config.h"

namespace content {
class WebContents;
}

#if BUILDFLAG(IS_ANDROID)
namespace messages {
class MessageWrapper;
enum class DismissReason;
}  // namespace messages
#endif

// Eye care breaks (docs/adr/0029-eye-care.md). Comfort, not treatment.
//
// The learning tracker's 15-second ticks (khoj_learning.h) measure how long
// the student has used Khoj without a break, on any page. A break is 5
// minutes with no tick (Khoj not in front, the student away, the screen
// off). After a stretch of the chosen length (45 minutes by default; 30, 45,
// 60 or off), a small, quiet message suggests a break: on computers the same
// kind of pop-up as the time limit's heads-up, on Android one of Chromium's
// messages at the top of the tab. It never blocks a page. "Remind me in 10
// minutes" is offered once per stretch. An optional 20-20-20 reminder (off
// by default) asks every 20 minutes to look at something far away for 20
// seconds.
//
// Nothing is shown during an exam (khoj_exam.h) or while a class session or
// school time applies (khoj_classroom.h); a reminder that fell due then
// comes once it ends.
//
// The student chooses on khoj://learning. A guardian (with the PIN) sets the
// default on khoj://guardian and can keep reminders on: the student may
// then choose another length but not "off".
//
// "Check your eyes": on a page zoomed above 125%, the site is noted (as a
// 32-bit hash, for today only). A day with zoom above 125% on 3 or more
// sites is a zoomed day; 3 zoomed days in 14 days show a kind card on
// khoj://learning suggesting an eye test. It is a health inference, so it
// is shown only to the student, never to a guardian page or a dashboard,
// and never leaves the device. Hiding it keeps it away for 90 days.
//
// Kept in <user data dir>/Khoj Guardian/eye-care.json, per learner (the
// device, or each student; the first student keeps the device's entry):
// the student's choices, today's longest stretch and breaks, the zoomed
// days of the last 14 days and when the card was hidden. UI thread only.
namespace khoj {

// Break lengths a student or guardian can choose, in minutes. 0 is off.
inline constexpr int kDefaultEyeBreakMinutes = 45;
inline constexpr int kEyeBreakSnoozeMinutes = 10;
// This long with no tick is a break.
inline constexpr int kEyeRestMinutes = 5;
// Only a stretch of at least this long ends in a break that is counted.
inline constexpr int kEyeMinStretchMinutes = 10;
inline constexpr int kEyeTwentyMinutes = 20;
// Zoom above this factor counts toward "Check your eyes".
inline constexpr double kEyeZoomFactor = 1.25;
inline constexpr int kEyeZoomSitesPerDay = 3;
inline constexpr int kEyeZoomDaysNeeded = 3;
inline constexpr int kEyeZoomWindowDays = 14;
inline constexpr int kEyeCheckHideDays = 90;

// 0 (off), 30, 45 or 60.
bool IsValidEyeBreakMinutes(int minutes);

// The page zoom factor for a Chromium zoom level (1.2 to the power of the
// level, as blink::ZoomLevelToZoomFactor).
double EyeZoomFactorForLevel(double zoom_level);

// One learner's entry in eye-care.json.
struct EyeCareLearner {
  EyeCareLearner();
  EyeCareLearner(const EyeCareLearner&);
  EyeCareLearner& operator=(const EyeCareLearner&);
  ~EyeCareLearner();

  // The student's own break length, or -1 to follow the guardian's default.
  int break_minutes = -1;
  bool twenty = false;
  // Today (YYYY-MM-DD, local time): the longest stretch and breaks taken.
  std::string date;
  int longest_seconds = 0;
  int breaks = 0;
  // Sites zoomed above 125% today, as hashes, and the zoomed days.
  std::string zoom_date;
  std::vector<uint32_t> zoom_sites;
  std::vector<std::string> zoom_days;
  // "Check your eyes" stays hidden until this date (empty: not hidden).
  std::string check_hidden_until;
};

base::DictValue EyeCareLearnerToDict(const EyeCareLearner& learner);
EyeCareLearner EyeCareLearnerFromDict(const base::DictValue& dict);

// Today's date `today` (YYYY-MM-DD) and the learner's zoomed days: true if
// the "Check your eyes" card is due.
bool EyeCheckDue(const EyeCareLearner& learner, const std::string& today);

// The guardian's default, from the guardian settings (khoj_guardian.h).
struct EyeCareDefaults {
  int break_minutes = kDefaultEyeBreakMinutes;
  // The student cannot choose "off" (only with a guardian PIN).
  bool locked = false;
};

// The break length that applies for `learner`.
int EffectiveEyeBreakMinutes(const EyeCareLearner& learner,
                             const EyeCareDefaults& defaults);

// One per browser process (khoj_services.h).
class EyeCare {
 public:
  EyeCare();
  EyeCare(const EyeCare&) = delete;
  EyeCare& operator=(const EyeCare&) = delete;
  ~EyeCare();

  // Reads the guardian's default and eye-care.json.
  void Start();
  // Reads the guardian's default again (the guardian changed it).
  void Reload();
  // Writes what changed (finishes before shutdown).
  void Flush();

  // Every learning tick, for the tab on screen (khoj_learning.cc).
  void OnTick(content::WebContents* contents, base::TimeDelta tick);
  // A tick during an exam: the stretch goes on, nothing is shown.
  void OnQuietTick(base::TimeDelta tick);

  // A student was removed: forgets their entry.
  void ForgetStudent(const std::string& student_id);

  // For khoj://learning only: "available" (a learner is using Khoj),
  // "breakMinutes", "twenty", "locked", "defaultMinutes",
  // "longestMinutes", "breaks", "currentMinutes" and "eyeCheck".
  base::DictValue GetStatus();
  // The student's choices. False if not allowed or nobody is using Khoj.
  bool SetChoices(int break_minutes, bool twenty);
  // Hides "Check your eyes" for kEyeCheckHideDays.
  void HideEyeCheck();

 private:
  struct Loaded;
  void OnLoaded(std::unique_ptr<Loaded> loaded);
  void OnDefaultsRead(EyeCareDefaults defaults);
  // The key of whoever uses Khoj now ("device" or a student id), or nothing.
  std::optional<std::string> ActiveKey() const;
  EyeCareLearner& Entry(const std::string& key);
  void RollOver(EyeCareLearner& learner);
  void Count(content::WebContents* contents,
             base::TimeDelta tick,
             bool quiet);
  void ResetStretch();
  void NoteZoom(content::WebContents* contents, EyeCareLearner& learner);
  void Save();

  enum class Kind { kBreak, kTwenty };
  void Show(content::WebContents* contents, Kind kind, bool offer_snooze);
  void Snooze();
#if BUILDFLAG(IS_ANDROID)
  void OnMessageAction(bool snooze);
  void OnMessageDismissed(messages::DismissReason reason);
  std::unique_ptr<messages::MessageWrapper> message_;
#endif

  bool loaded_ = false;
  EyeCareDefaults defaults_;
  std::map<std::string, EyeCareLearner> learners_;
  bool dirty_ = false;

  // The stretch now, in memory only.
  std::string stretch_key_;
  int stretch_seconds_ = 0;
  base::TimeTicks last_tick_;
  int next_break_at_ = 0;  // Seconds into the stretch; 0: not set yet.
  int next_twenty_at_ = 0;
  bool snoozed_ = false;

  scoped_refptr<base::SequencedTaskRunner> file_runner_;
  base::RepeatingTimer save_timer_;
  base::WeakPtrFactory<EyeCare> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_EYE_CARE_H_
