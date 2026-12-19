// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_DASHBOARD_H_
#define CHROME_BROWSER_KHOJ_KHOJ_DASHBOARD_H_

#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "url/gurl.h"

namespace network {
class SimpleURLLoader;
}

// Link to a school or family dashboard (docs/dashboard-protocol.md).
//
// A guardian links the browser in khoj://guardian with the dashboard's
// address and a one-time pairing code. The browser then sends daily totals
// (minutes of learning per subject, blocked-page count) every few hours:
// never addresses, titles, searches or history. When a student taps "Ask my
// guardian" on a blocked page and sends a request, the browser also sends
// that site's host name and the student's note (docs/adr/0018), and later
// asks the dashboard for the guardian's decision.
//
// The link is stored in <user data dir>/Khoj Guardian/dashboard.json, next to
// the guardian PIN, and covers every profile of this browser.
namespace khoj {

struct DashboardState {
  DashboardState();
  DashboardState(const DashboardState&);
  DashboardState& operator=(const DashboardState&);
  ~DashboardState();

  bool linked = false;
  // The dashboard removed this device; shown until linked again.
  bool revoked = false;
  std::string server_url;
  std::string server_name;
  std::string device_id;
  std::string device_token;
  std::string device_name;
  int report_interval_hours = 6;
  base::Time last_report;            // Null if never.
  std::string last_reported_date;    // YYYY-MM-DD of the last report.
  // The dashboard accepts website requests (feature "site_requests").
  bool site_requests = false;
};

// Errors for SendSiteRequest: "not_linked", "unsupported", "network",
// "rate_limited", "server". Empty on success.
using SiteRequestCallback = base::OnceCallback<void(const std::string& error)>;

// Errors for khoj://guardian: "bad_url", "code_invalid", "network",
// "rate_limited", "server". Empty on success.
using LinkCallback = base::OnceCallback<void(const std::string& error)>;

// Returns the server's base URL (with a trailing slash) if `input` is an
// https:// URL, or http:// to a loopback host; otherwise an invalid GURL.
GURL ParseDashboardUrl(const std::string& input);

class DashboardClient {
 public:
  explicit DashboardClient(LearningTracker* tracker);
  DashboardClient(const DashboardClient&) = delete;
  DashboardClient& operator=(const DashboardClient&) = delete;
  ~DashboardClient();

  // Loads the link and starts reporting. UI thread.
  void Start();

  void GetState(base::OnceCallback<void(DashboardState)> callback);

  void Link(const std::string& server_url,
            const std::string& pairing_code,
            const std::string& device_name,
            LinkCallback callback);

  // Tells the server (best effort) and forgets the link.
  void Unlink(base::OnceCallback<void(bool)> callback);

  // Sends today and every day since the last report.
  void ReportNow();

  // Sends a student's request to allow `host` (normalized) with an
  // optional note, and records it in SiteRules (khoj_site_rules.h).
  void SendSiteRequest(const std::string& host,
                       const std::string& note,
                       SiteRequestCallback callback);

  // Asks the dashboard for decisions on pending requests, and sends any
  // that could not be sent before. Runs `done` when finished.
  void CheckSiteRequests(base::OnceClosure done);

 private:
  using ResponseCallback =
      base::OnceCallback<void(int status, std::optional<std::string> body)>;

  void OnLoaded(DashboardState state);
  void ScheduleReport(base::TimeDelta delay);
  void Post(const GURL& url,
            const std::string& body,
            const std::string& token,
            ResponseCallback callback);
  void OnResponse(network::SimpleURLLoader* loader,
                  ResponseCallback callback,
                  std::optional<std::string> body);
  void OnEnrolled(GURL server,
                  std::string device_name,
                  LinkCallback callback,
                  int status,
                  std::optional<std::string> body);
  void SendReport(std::vector<DayTotals> days);
  void OnReported(std::string last_date,
                  int status,
                  std::optional<std::string> body);
  void Save();
  // Reads "features" from an enroll or report reply.
  void ReadFeatures(const base::DictValue& reply);
  void OnSiteRequestSent(std::string host,
                         SiteRequestCallback callback,
                         int status,
                         std::optional<std::string> body);
  void OnStatuses(int status, std::optional<std::string> body);
  void FinishCheck();
  // Checks again soon while requests wait for an answer.
  void ScheduleRequestCheck();

  raw_ptr<LearningTracker> tracker_;
  std::optional<DashboardState> state_;  // Unset until loaded.
  std::vector<base::OnceClosure> waiting_for_load_;
  bool reporting_ = false;
  std::vector<std::unique_ptr<network::SimpleURLLoader>> loaders_;
  scoped_refptr<base::SequencedTaskRunner> file_runner_;
  base::OneShotTimer report_timer_;
  base::OneShotTimer requests_timer_;
  bool checking_ = false;
  std::vector<base::OnceClosure> check_waiters_;
  base::WeakPtrFactory<DashboardClient> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_DASHBOARD_H_
