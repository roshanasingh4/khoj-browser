// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_STUDENTS_H_
#define CHROME_BROWSER_KHOJ_KHOJ_STUDENTS_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"

namespace content {
class WebContents;
}

// Students on a shared family device (docs/adr/0024-students-on-shared-
// devices.md, khoj://students).
//
// Siblings often share one phone or one family computer. A guardian (with
// the guardian PIN) can add up to kMaxStudents students. Each student has
// their own learning time, their own day of the daily time limit, their own
// limit if the guardian sets one, and their own dashboard link if the
// guardian links one. The browser itself (history, sign-ins, downloads) is
// shared, unless the guardian turns on clearing it when students switch.
//
// This is Khoj's own layer, the same on every platform: Chromium on Android
// has a single profile, and Chromium's desktop profiles have no lock. It
// works on top of whichever profile is open.
//
// The list is kept in <user data dir>/Khoj Guardian/students.json, next to
// the guardian PIN. A student's own PIN is kept only as a salted hash
// (HashPinForStorage in khoj_guardian.h). Who is using Khoj now is kept in
// memory only: with two or more students, Khoj asks again at every start.
//
// With no students, Khoj behaves as before and nothing here is written. The
// first student added takes over the data kept before ("legacy"): the same
// learning.json and time-limit.json stay where they are and become theirs,
// so nothing is moved and nothing is lost.
//
// While nobody has picked their name (two or more students), learning time
// is not recorded, and the daily time limit counts the time for every
// student, so not picking is never a way around a limit (khoj_time_limit.h).
// While the guardian uses Khoj (after the guardian PIN on the picker),
// nothing is counted and no time limit applies, until someone picks a
// student or the browser restarts.
namespace khoj {

// chrome://students, shown as khoj://students: "Who is using Khoj?" and,
// for the guardian, the list of students.
inline constexpr char kStudentsHost[] = "students";
inline constexpr char kStudentsURL[] = "chrome://students/";

inline constexpr size_t kMaxStudents = 6;
// A name is 1 to this many characters (UTF-16 code units).
inline constexpr size_t kMaxStudentNameLength = 20;
// Avatar colours, as indices into the pages' palette.
inline constexpr int kStudentColorCount = 8;
// Classes 1 to 12; 0 means not set.
inline constexpr int kMaxStudentGrade = 12;

struct Student {
  Student();
  Student(const Student&);
  Student& operator=(const Student&);
  Student(Student&&);
  Student& operator=(Student&&);
  ~Student();

  bool has_pin() const { return !pin.empty(); }

  std::string id;  // 16 lower-case hex characters, random.
  std::string name;
  int grade = 0;
  int color = 0;
  // HashPinForStorage() of the student's PIN; empty for no PIN.
  base::DictValue pin;
  // Owns the data kept before students were added (see above).
  bool legacy = false;
  // The student's own daily limit, in place of the guardian's limit for the
  // device. A school's limit still wins.
  bool own_limit = false;
  int weekday_minutes = 60;
  int weekend_minutes = 60;
};

// What happens when one student hands over to another.
struct StudentSwitchSettings {
  // Close every other tab, so the next student does not see them.
  bool close_tabs = true;
  // Clear history, cookies and site data, cache and the downloads list.
  // Signs everyone out of websites.
  bool clear_data = false;
};

struct StudentList {
  StudentList();
  StudentList(const StudentList&);
  StudentList& operator=(const StudentList&);
  ~StudentList();

  std::vector<Student> students;
  StudentSwitchSettings settings;
};

base::DictValue StudentListToDict(const StudentList& list);
StudentList StudentListFromDict(const base::DictValue& dict);

// A student's PIN is 4 to 6 digits.
bool IsValidStudentPin(std::string_view pin);

// `name` without spaces around it, or empty if it is empty, too long or has
// control characters.
std::string NormalizeStudentName(std::string_view name);

// Where a learner's data is kept. `student` null means the device, as with
// no students. Blocking-free: only builds paths.
base::FilePath StudentLearningFile(const base::FilePath& profile_dir,
                                   const Student* student);
base::FilePath StudentTimeLimitFile(const Student* student);
base::FilePath StudentDashboardFile(const Student& student);

// Who is using Khoj now.
enum class ActiveLearner {
  kDevice,    // No students: everything as before.
  kStudent,   // A student picked their name (or is the only student).
  kNobody,    // Two or more students and nobody picked a name yet.
  kGuardian,  // The guardian, after their PIN: nothing is counted.
};

// Errors for SaveStudent: "invalid", "name", "duplicate", "full", "pin",
// "write". Empty on success.
using SaveStudentCallback =
    base::OnceCallback<void(const std::string& error, const std::string& id)>;

// One per browser process (khoj_services.h). UI thread only.
class Students {
 public:
  Students();
  Students(const Students&) = delete;
  Students& operator=(const Students&) = delete;
  ~Students();

  // Reads students.json.
  void Start();
  bool loaded() const { return loaded_; }
  // Runs `callback` once loaded (at once if it already is).
  void WhenLoaded(base::OnceClosure callback);

  const std::vector<Student>& list() const { return list_.students; }
  const StudentSwitchSettings& switch_settings() const {
    return list_.settings;
  }
  const Student* Find(std::string_view id) const;

  ActiveLearner active() const { return active_; }
  // The student using Khoj for kStudent, otherwise null.
  const Student* active_student() const;

  // The learning file of whoever uses `profile_dir` now, or nothing while
  // nobody (or the guardian) is using Khoj, or before the list is read.
  std::optional<base::FilePath> ActiveLearningFile(
      const base::FilePath& profile_dir) const;

  // The learning files a dashboard link reports for every open profile: a
  // student's own link (`student_id`), or the device's link (empty), which
  // reports every student together, as one device.
  std::vector<base::FilePath> ReportLearningFiles(
      const std::string& student_id) const;

  // Picks a student (the caller checked their PIN). If someone else was
  // using Khoj, applies the switch settings, keeping `picker_tab` open.
  void Choose(const std::string& id, content::WebContents* picker_tab);
  // The guardian uses Khoj (the caller checked the guardian PIN).
  void ChooseGuardian(content::WebContents* picker_tab);

  // Checks a student's PIN on a background sequence. Wrong PINs count
  // toward a wait, as for the guardian PIN, but separately from it.
  void VerifyPin(const std::string& id,
                 const std::string& pin,
                 base::OnceCallback<void(bool)> callback);
  // Seconds before a student's PIN may be tried again, or 0.
  int PinRetryAfterSeconds() const;

  // Guardian changes (the caller checked the guardian PIN).
  //
  // Adds `student` (empty id) or updates the student with its id. `pin`:
  // nothing keeps the current PIN, empty removes it, digits set a new one.
  void SaveStudent(Student student,
                   std::optional<std::string> pin,
                   SaveStudentCallback callback);
  // Removes a student and deletes their learning time, day of the time
  // limit and dashboard link.
  bool RemoveStudent(const std::string& id);
  void SaveSwitchSettings(const StudentSwitchSettings& settings);

 private:
  void OnLoaded(StudentList list);
  void OnPinHashed(Student student,
                   SaveStudentCallback callback,
                   base::DictValue hash);
  void Store(Student student, SaveStudentCallback callback);
  void Save();
  // Keeps `active_` sensible after the list changed.
  void UpdateActive();
  // Tells the time limit and the dashboards.
  void NotifyChanged();
  // Opens khoj://students once per start when two or more students share
  // the device and nobody has picked a name; tries again for a while until
  // a browser window (or Android tab model) is ready.
  void TryOpenPicker();
  void RecordPinAttempt(bool ok);

  bool loaded_ = false;
  StudentList list_;
  ActiveLearner active_ = ActiveLearner::kDevice;
  std::string active_id_;
  std::vector<base::OnceClosure> waiting_;
  bool picker_opened_ = false;
  int picker_tries_ = 0;
  base::RepeatingTimer picker_timer_;
  int pin_failures_ = 0;
  base::TimeTicks pin_retry_at_;
  scoped_refptr<base::SequencedTaskRunner> file_runner_;
  base::WeakPtrFactory<Students> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_STUDENTS_H_
