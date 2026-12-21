// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_LEARNING_H_
#define CHROME_BROWSER_KHOJ_KHOJ_LEARNING_H_

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/timer/timer.h"
#include "base/values.h"

class Profile;

// Learning time, measured and kept on this computer (khoj://learning).
//
// Every 15 seconds, if a Khoj window is in front, the student has used the
// keyboard or mouse in the last 90 seconds (or the tab is playing sound, as
// in a video lesson) and the active tab is a learning page (see
// khoj_classifier.h), 15 seconds are added to that page's site, subject and
// topic for today. Incognito and Guest windows are never measured.
//
// The data is stored per profile in <profile>/Khoj Learning/learning.json,
// for 90 days. On a device shared by students (khoj_students.h), each
// student has their own file, learning-<student id>.json, next to it (the
// first student keeps learning.json); while nobody has picked their name,
// nothing is recorded. It holds sites, subjects and topics with seconds per day, and
// the student's corrections; never addresses, titles or searches.
// The student can see, correct and delete it in khoj://learning.
//
// The same ticks on pages that are not learning count toward the daily time
// limit, if a guardian or school set one (khoj_time_limit.h).
//
// If a guardian linked the browser to a dashboard, only daily minutes per
// subject and the blocked-page count leave the computer
// (docs/dashboard-protocol.md).
namespace khoj {

// Override values for a site, besides a subject id.
inline constexpr char kNotLearning[] = "not_learning";

// Totals for one day, as sent to a dashboard.
struct DayTotals {
  DayTotals();
  DayTotals(const DayTotals&);
  DayTotals& operator=(const DayTotals&);
  ~DayTotals();

  std::string date;                     // YYYY-MM-DD, local time.
  std::map<std::string, int> minutes;   // subject id -> minutes (> 0).
  int blocked = 0;
};

// Today's date in local time, as YYYY-MM-DD.
std::string LocalDateString(base::Time time);

// The learning file in `profile_dir`: the device's (empty `student_id`) or a
// student's. Only builds the path.
base::FilePath LearningDataFile(const base::FilePath& profile_dir,
                                std::string_view student_id);

class LearningTracker {
 public:
  LearningTracker();
  LearningTracker(const LearningTracker&) = delete;
  LearningTracker& operator=(const LearningTracker&) = delete;
  ~LearningTracker();

  // Starts measuring. UI thread.
  void Start();

  // Writes unsaved time to disk (on a background sequence that finishes
  // before shutdown).
  void Flush();

  // Counts a page the family filter blocked, for whoever uses the profile
  // now. Like the methods below that take a profile, it uses the active
  // student's file (khoj_students.h), and does nothing (or replies with
  // nothing) while nobody has picked their name.
  void RecordBlocked(const base::FilePath& profile_dir);

  // The data for khoj://learning for the last `days` days: a dictionary
  // ready for the page (see webui/learning/learning.ts).
  void GetSummary(const base::FilePath& profile_dir,
                  int days,
                  base::OnceCallback<void(base::DictValue)> callback);

  // Sets how a site counts: a subject id, kNotLearning, or empty to go back
  // to automatic.
  void SetSiteOverride(const base::FilePath& profile_dir,
                       const std::string& domain,
                       const std::string& value,
                       base::OnceCallback<void(bool)> callback);

  // Deletes all learning data of the profile.
  void ClearHistory(const base::FilePath& profile_dir,
                    base::OnceCallback<void(bool)> callback);

  // Deletes these learning files (a student was removed).
  void DeleteFiles(std::vector<base::FilePath> files);

  // Totals of every listed learning file (LearningDataFile()) for each date
  // in `dates`, with the student's corrections applied.
  void GetDayTotals(std::vector<base::FilePath> files,
                    std::vector<std::string> dates,
                    base::OnceCallback<void(std::vector<DayTotals>)> callback);

 private:
  // Unsaved seconds, by learning file, then date, site and key
  // ("s:<subject>" or "t:<topic>"), and blocked pages by file and date.
  using SiteSeconds = std::map<std::string, std::map<std::string, int>>;
  struct Pending {
    Pending();
    Pending(const Pending&);
    Pending& operator=(const Pending&);
    ~Pending();
    std::map<std::string, SiteSeconds> seconds;  // date -> site -> key -> s.
    std::map<std::string, int> blocked;          // date -> count.
  };

  void Tick();
  // `file`: a learning file (LearningDataFile()).
  void Add(const base::FilePath& file,
           const std::string& domain,
           const std::string& subject,
           const std::string& topic);

  std::map<base::FilePath, Pending> pending_;
  // Every file read and write runs here, in order.
  scoped_refptr<base::SequencedTaskRunner> file_runner_;
  base::RepeatingTimer tick_timer_;
  base::RepeatingTimer flush_timer_;
  base::WeakPtrFactory<LearningTracker> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_LEARNING_H_
