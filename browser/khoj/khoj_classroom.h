// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_CLASSROOM_H_
#define CHROME_BROWSER_KHOJ_KHOJ_CLASSROOM_H_

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "url/gurl.h"

namespace content {
class WebContents;
}

// Class sessions and school time (docs/adr/0026-classroom-sessions.md).
//
// On a school's dashboard, a teacher can start a class session for a group
// ("Fractions, until 11:40: only these sites") and set the group's weekly
// school time. While the browser is linked to that dashboard (by the
// device's link, or by the own link of the student who is using Khoj, see
// khoj_students.h), it asks POST /api/v1/classroom with only its device
// token (docs/dashboard-protocol.md): every minute during school time or a
// session, and every 10 minutes otherwise. The answer is kept in
// <user data dir>/Khoj Guardian/classroom.json, so school time applies
// without a network and a session ends on time offline. A session started
// on the dashboard reaches only browsers that can reach the server.
//
// While a session runs, pages open only on the session's sites (and Khoj's
// learning sites if the teacher allowed them). During school time, pages
// open only on learning sites and the group's sites. Other pages show
// khoj://blocked with the reason "class": no "Ask my guardian" and no PIN.
// A mixed site such as YouTube is checked page by page as the time limit
// does: a page that matches a topic is learning. Exam mode wins over a
// class (khoj_exam.h); Khoj's adult list and Safe Browsing still apply.
// UI thread only.
namespace khoj {

// One weekly range of school time, in the school's wall clock time.
struct SchoolPeriod {
  int day = 1;           // 1 Monday ... 7 Sunday.
  int start_minute = 0;  // Minutes after midnight, 0 to 1439.
  int end_minute = 0;    // After start_minute, at most 1440 (midnight).
};

struct ClassSessionInfo {
  ClassSessionInfo();
  ClassSessionInfo(const ClassSessionInfo&);
  ClassSessionInfo& operator=(const ClassSessionInfo&);
  ~ClassSessionInfo();

  std::string id;
  std::string title;
  std::vector<std::string> sites;  // Site patterns (khoj_site_rules.h).
  bool learning_sites = false;
  base::Time starts_at;  // The server's clock.
  base::Time ends_at;
};

struct SchoolTimeInfo {
  SchoolTimeInfo();
  SchoolTimeInfo(const SchoolTimeInfo&);
  SchoolTimeInfo& operator=(const SchoolTimeInfo&);
  ~SchoolTimeInfo();

  std::string zone;           // Such as "Asia/Kolkata", for display only.
  int utc_offset_minutes = 0;  // The zone's offset when the server answered.
  std::vector<std::string> sites;
  std::vector<SchoolPeriod> periods;
};

// A checked answer of the dashboard.
struct ClassroomAnswer {
  ClassroomAnswer();
  ClassroomAnswer(const ClassroomAnswer&);
  ClassroomAnswer& operator=(const ClassroomAnswer&);
  ~ClassroomAnswer();

  // The server's clock minus the device's when the answer came.
  base::TimeDelta clock_offset;
  std::string school_name;
  std::optional<ClassSessionInfo> session;
  std::optional<SchoolTimeInfo> school_time;
};

// Reads the dashboard's answer, or nothing if it is not usable. `now` is
// the device's clock when it came.
std::optional<ClassroomAnswer> ParseClassroomAnswer(const base::DictValue& reply,
                                                    base::Time now);

// What applies now.
struct ClassRestriction {
  ClassRestriction();
  ClassRestriction(const ClassRestriction&);
  ClassRestriction& operator=(const ClassRestriction&);
  ~ClassRestriction();

  enum class Kind { kSession, kSchoolTime };
  Kind kind = Kind::kSchoolTime;
  std::string title;        // The lesson; empty for school time.
  std::string school_name;  // The dashboard's name.
  std::vector<std::string> sites;
  bool learning_sites = true;
  base::Time ends_at;  // The device's clock.
};

// The session or school time of `answer` at `now` (the device's clock). A
// session wins over school time.
std::optional<ClassRestriction> RestrictionAt(const ClassroomAnswer& answer,
                                              base::Time now);

// True if `url` is one of the restriction's own sites.
bool ClassAllowsSite(const ClassRestriction& restriction, const GURL& url);

class ClassroomClient {
 public:
  ClassroomClient();
  ClassroomClient(const ClassroomClient&) = delete;
  ClassroomClient& operator=(const ClassroomClient&) = delete;
  ~ClassroomClient();

  // Reads classroom.json and starts asking the dashboard.
  void Start();

  // What applies now for the link in use, or nothing.
  std::optional<ClassRestriction> Current() const;

  // For the safety throttle: true if a page may open `url` (http or https)
  // now. Learning and mixed sites open when learning sites are allowed;
  // pages on mixed sites are then checked by OnTick.
  bool AllowsNavigation(const GURL& url) const;

  // Every learning tick (khoj_learning.h), for the page on screen:
  // `learning` is true if the page counts as learning. Opens the block page
  // and returns true if the page is not allowed now.
  bool OnTick(content::WebContents* contents, bool learning);

  // For Khoj's pages: "active", and while active "kind" ("session" or
  // "schoolTime"), "title", "endsAt" (milliseconds since 1970, the
  // device's clock), "endsAtText" (such as "11:40") and "learningSites";
  // "linked" (a link to a dashboard with class sessions is in use) and
  // "schoolName".
  base::DictValue GetStatus() const;

  // Asks the dashboard now (a link changed).
  void Refresh();

 private:
  void OnLoaded(std::map<std::string, ClassroomAnswer> answers);
  void Tick();
  void Fetch(const std::string& key);
  void OnFetched(std::string key,
                 int status,
                 std::optional<std::string> body);
  void ScheduleNext(base::TimeDelta delay);
  // How long until the next check when the last one worked.
  base::TimeDelta NormalDelay() const;
  void Save();

  bool loaded_ = false;
  // By link: the student id (empty for the device's link), ":" and the
  // dashboard's device id.
  std::map<std::string, ClassroomAnswer> answers_;
  std::string current_key_;
  bool fetching_ = false;
  int failures_ = 0;
  base::TimeTicks next_fetch_;
  scoped_refptr<base::SequencedTaskRunner> file_runner_;
  base::RepeatingTimer timer_;
  base::WeakPtrFactory<ClassroomClient> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_CLASSROOM_H_
