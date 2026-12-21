// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_EXAM_H_
#define CHROME_BROWSER_KHOJ_KHOJ_EXAM_H_

#include <cstdint>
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
#include "base/types/expected.h"
#include "base/values.h"
#include "url/gurl.h"

namespace content {
class WebContents;
}

// Exam mode (docs/adr/0025-exam-mode.md, docs/exam-file.md).
//
// A teacher makes an exam file (.khojexam) on khoj://exam: a title, the
// test's start address, the sites the test needs, how long it lasts and a
// quit code, stored only as a salted PBKDF2-SHA256 hash. Starting the file
// on khoj://exam puts the whole browser (every profile) in exam mode until
// the time is up, the teacher types the quit code, or the guardian types
// the guardian PIN:
//  - the safety throttle (khoj_safety_throttle.h) cancels every page
//    navigation to a site that is not part of the exam and shows
//    khoj://exam with "This site is not part of the exam";
//  - a policy file, <user data dir>/Khoj Guardian/managed/zz-exam.json,
//    turns off developer tools, private and guest windows, new profiles,
//    downloads, printing (unless the file allows it), the password manager
//    and extensions, and blocks every address but the exam's sites, as
//    Chromium's own second line. It sorts after the guardian's
//    guardian.json, so it wins over it; the guardian's file is untouched;
//  - other tabs are closed, the test opens, and on computers the window is
//    kept in fullscreen;
//  - each time Khoj stops being the window in front (or, on Android, the
//    app goes to the background) is counted and shown when the exam ends.
//    The count stays on this device;
//  - page requests to the exam's https sites carry the header
//    X-Khoj-Exam-Key, so the test site can check that the student uses
//    Khoj in exam mode with this exact file;
//  - learning time and the daily time limit do not count.
// The state is kept in <user data dir>/Khoj Guardian/exam.json, so exam
// mode survives a restart. Times are the device's clock.
namespace khoj {

// chrome://exam, shown as khoj://exam.
inline constexpr char kExamHost[] = "exam";
// The request header with the exam key (docs/exam-file.md).
inline constexpr char kExamKeyHeader[] = "X-Khoj-Exam-Key";
// The format version in an exam file ("khojExam").
inline constexpr int kExamFileVersion = 1;
// An exam file is at most this many bytes.
inline constexpr size_t kMaxExamFileBytes = 64 * 1024;
// An exam lasts between these many minutes.
inline constexpr int kMinExamMinutes = 5;
inline constexpr int kMaxExamMinutes = 300;
// At most this many allowed sites.
inline constexpr size_t kMaxExamSites = 100;
// A title is at most this many characters (UTF-16 code units).
inline constexpr size_t kMaxExamTitle = 120;
// Iterations a quit code hash may use.
inline constexpr int kMinQuitCodeIterations = 100000;
inline constexpr int kMaxQuitCodeIterations = 2000000;
// Minutes left when the "5 minutes left" pop-up shows (computers).
inline constexpr int kExamHeadsUpMinutes = 5;

// Why an exam file was refused. The names are used by khoj://exam.
enum class ExamFileError {
  kTooLarge,    // "too_large"
  kNotJson,     // "not_json": not a JSON object, or not UTF-8.
  kVersion,     // "version": not a version 1 exam file.
  kUnknownKey,  // "unknown_key": a key this version does not have.
  kTitle,       // "title"
  kStartUrl,    // "start_url": not an https address with a host name.
  kSites,       // "sites"
  kDuration,    // "duration": no duration or end time, or out of range.
  kEndTime,     // "end_time": not YYYY-MM-DDTHH:MM:SSZ.
  kEnded,       // "ended": the end time has passed.
  kQuitCode,    // "quit_code"
  kOptions,     // "options": allowPrinting or clearSiteData not true/false.
  kRunning,     // "running": an exam already runs, or exam mode is loading.
};
const char* ExamFileErrorName(ExamFileError error);

struct ExamQuitCode {
  ExamQuitCode();
  ExamQuitCode(const ExamQuitCode&);
  ExamQuitCode& operator=(const ExamQuitCode&);
  ~ExamQuitCode();

  int iterations = 0;
  std::vector<uint8_t> salt;
  std::vector<uint8_t> hash;
};

// An exam file, checked.
struct ExamConfig {
  ExamConfig();
  ExamConfig(const ExamConfig&);
  ExamConfig& operator=(const ExamConfig&);
  ~ExamConfig();

  std::string title;
  GURL start_url;
  // As in the file: "example.com" (that host only) or "*.example.com"
  // (example.com and every subdomain). The start address's host is always
  // allowed, whether it is listed or not.
  std::vector<std::string> sites;
  int duration_minutes = 0;  // 0: no duration, only an end time.
  std::optional<base::Time> end_time;
  ExamQuitCode quit_code;
  bool allow_printing = false;
  bool clear_site_data = true;
  // Lower-case hex SHA-256 of the exact file.
  std::string config_key;
};

// Checks an exam file. `now` is used to refuse a file whose end time has
// passed; a null `now` skips that check (an exam that already started).
base::expected<ExamConfig, ExamFileError> ParseExamFile(std::string_view text,
                                                        base::Time now);

// Reads a time written exactly as "YYYY-MM-DDTHH:MM:SSZ" (UTC), as exam
// files and the dashboard's classroom answer (khoj_classroom.h) write it.
std::optional<base::Time> ParseUtcTime(std::string_view text);

// Lower-case hex SHA-256 of `text`: the config key.
std::string ExamConfigKey(std::string_view text);

// The X-Khoj-Exam-Key value for a request to `url`: lower-case hex SHA-256
// of the address without its #fragment, followed by the config key.
std::string ExamRequestKey(const GURL& url, std::string_view config_key);

// True if `host` (a normalized host name) is one of the exam's sites.
bool ExamAllowsHost(const ExamConfig& config, std::string_view host);

// When the exam ends if it starts at `start`: the duration or the end time,
// whichever comes first, and never later than kMaxExamMinutes after start.
base::Time ExamEndTime(const ExamConfig& config, base::Time start);

// The policies in zz-exam.json while the exam runs.
base::DictValue ExamPolicies(const ExamConfig& config);

// True if `code` matches the quit code. Slow (PBKDF2): not on the UI
// thread.
bool VerifyExamQuitCode(const ExamQuitCode& quit_code, std::string_view code);

enum class ExamEndReason {
  kTimeUp,    // "time"
  kQuitCode,  // "quitCode"
  kGuardian,  // "guardian"
};

// What the finish screen on khoj://exam shows. Kept in memory only.
struct ExamResult {
  std::string title;
  ExamEndReason reason = ExamEndReason::kTimeUp;
  base::Time started;
  base::Time ended;
  int left_count = 0;
};

// Exam mode, one per browser process. UI thread only. Created and loading
// exam.json on first use (GetExamMode() in khoj_services.h), before
// StartServices() if a restored tab needs it.
class ExamMode {
 public:
  ExamMode();
  ExamMode(const ExamMode&) = delete;
  ExamMode& operator=(const ExamMode&) = delete;
  ~ExamMode();

  // Loads exam.json. An exam that was running goes on; one whose end time
  // passed while Khoj was closed ends once the browser's windows are open.
  void Start();
  // Stops the timers (browser shutdown). The exam stays saved.
  void Shutdown();

  bool loaded() const { return loaded_; }
  // Runs `callback` once loaded (at once if it already is).
  void WhenLoaded(base::OnceClosure callback);

  // True while an exam runs. False until loaded.
  bool active() const { return config_.has_value(); }

  // While an exam runs: true if a page may open `url`. The exam's sites
  // (http and https), khoj://exam, about:blank and blob: addresses of the
  // exam's sites are allowed; everything else is not.
  bool AllowsNavigation(const GURL& url) const;
  // While an exam runs: the X-Khoj-Exam-Key value for a page request to
  // `url`, for https addresses of the exam's sites only.
  std::optional<std::string> RequestKeyFor(const GURL& url) const;

  // Starts the exam in `file_text`, checked again here. `initiator` is the
  // khoj://exam tab: other tabs are closed and the test opens. Returns the
  // error if the file is refused, or kRunning if an exam already runs.
  base::expected<void, ExamFileError> Begin(std::string file_text,
                                            content::WebContents* initiator);

  // Ends the exam (the caller checked the quit code or the PIN).
  void End(ExamEndReason reason);

  // Wrong quit codes in a row, for this browser session: after 5, wait 30
  // seconds, doubling up to 10 minutes.
  int QuitCodeRetryAfterSeconds() const;
  void RecordQuitCodeAttempt(bool ok);

  // For khoj://exam: "active", and while active "title", "startUrl",
  // "sites" (list), "startedAt" and "endsAt" (milliseconds since 1970),
  // "remainingSeconds", "leftCount", "configKey", "allowPrinting",
  // "clearSiteData", "retryAfterSeconds"; "result" with "title", "reason",
  // "startedAt", "endedAt", "leftCount" once an exam ended, until
  // ClearResult().
  base::DictValue GetStatus() const;
  void ClearResult();

  // The quit code and config key of the running exam, or null.
  const ExamQuitCode* quit_code() const {
    return config_ ? &config_->quit_code : nullptr;
  }
  const std::string* config_key() const {
    return config_ ? &config_->config_key : nullptr;
  }

 private:
  struct Saved;
  void OnLoaded(std::optional<Saved> saved);
  void StartTimer();
  // Every second: the time, the window in front, fullscreen.
  void Tick();
  void Save();
  // Closes every tab but `keep` and opens the test (posted from Begin).
  void OpenExamTabs(base::WeakPtr<content::WebContents> keep);
  void CloseExamTabsAndClearData();
  void ShowHeadsUp();

  bool loaded_ = false;
  std::vector<base::OnceClosure> waiting_;
  std::optional<ExamConfig> config_;
  std::string file_text_;
  base::Time started_;
  base::Time ends_at_;
  int left_count_ = 0;
  bool in_front_ = true;
  bool heads_up_shown_ = false;
  int fullscreen_cooldown_ = 0;
  // Ticks since loading, while an exam that already ended waits for the
  // browser's windows (Start()).
  int wait_for_windows_ = 0;
  std::optional<ExamResult> result_;
  int quit_failures_ = 0;
  base::TimeTicks quit_retry_at_;
  scoped_refptr<base::SequencedTaskRunner> file_runner_;
  base::RepeatingTimer tick_timer_;
  base::WeakPtrFactory<ExamMode> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_EXAM_H_
