// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_SITE_RULES_H_
#define CHROME_BROWSER_KHOJ_KHOJ_SITE_RULES_H_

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
#include "base/values.h"

// The guardian's own website rules, and students' requests to allow a site
// (docs/adr/0021-website-approval-requests.md).
//
// A guardian can block sites at khoj://guardian. When one of those sites is
// blocked, the student can tap "Ask my guardian" on khoj://blocked. The
// guardian then allows it, for today or always, with the PIN on the device,
// or from a linked dashboard (khoj_dashboard.h). Approvals only ever lift
// the guardian's own list: Khoj's adult list, the family filter (DNS), Safe
// Browsing and a school's policies stay in force.
//
// Everything is kept in <user data dir>/Khoj Guardian/sites.json, next to
// the guardian PIN (ADR 0007), and covers every profile. Like the other
// guardian files, someone with access to the computer's files can change
// it.
namespace khoj {

// Why Khoj blocked a site.
enum class BlockReason {
  kAdultList,     // Khoj's built-in blocklist of adult sites.
  kFamilyFilter,  // The family filter (Cloudflare for Families DNS).
  kGuardian,      // The guardian's list of blocked sites. Can be approved.
  // Today's time for sites that are not learning sites is used up
  // (khoj_time_limit.h). The guardian can add time.
  kTimeLimit,
  // A class session or school time from the school's dashboard allows only
  // some sites now (khoj_classroom.h). Nobody can lift it on the device.
  kClass,
};

// "adult", "filter", "guardian", "timelimit" or "class", as used in
// khoj://blocked addresses.
std::string_view BlockReasonName(BlockReason reason);
std::optional<BlockReason> BlockReasonFromName(std::string_view name);

// At most this many sites in each list, and this many requests.
inline constexpr size_t kMaxSiteRules = 500;
inline constexpr size_t kMaxSiteRequests = 50;
// Requests are forgotten after this long.
inline constexpr base::TimeDelta kSiteRequestLifetime = base::Days(30);
// A student's note is at most this many characters (UTF-16 code units).
inline constexpr size_t kMaxRequestNote = 140;

// A host name for a site rule or request: lower case, international names
// in their xn-- form, no trailing dot, at least two labels, not an IP
// address. Accepts a host or an address ("https://example.com/page").
// Returns an empty string if `input` is not usable.
std::string NormalizeSiteHost(std::string_view input);

// True if `host` is `rule` or a subdomain of it.
bool HostMatches(std::string_view host, std::string_view rule);

// Site patterns, as exam files (khoj_exam.h) and class sessions
// (khoj_classroom.h) list them: "example.com" is that host only,
// "*.example.com" is example.com and every subdomain. True if `pattern` is
// written exactly so, with a normalized host (NormalizeSiteHost).
bool IsValidSitePattern(std::string_view pattern);
// True if `host` (a normalized host; a trailing dot is ignored) matches one
// of `patterns`.
bool MatchesSitePatterns(std::string_view host,
                         const std::vector<std::string>& patterns);

enum class ApprovalScope {
  kToday,   // Until the end of the day on this device.
  kAlways,  // Added to the guardian's list of allowed sites.
};

struct SiteRequest {
  enum class Status { kPending, kApproved, kDenied, kExpired };

  SiteRequest();
  SiteRequest(const SiteRequest&);
  SiteRequest& operator=(const SiteRequest&);
  ~SiteRequest();

  std::string host;
  std::string note;
  base::Time created;
  Status status = Status::kPending;
  std::optional<ApprovalScope> scope;  // Set when approved.
  base::Time decided;                  // Null until decided.
  // The student sent it to the linked dashboard. `server_id` is the
  // dashboard's id for it, empty until the dashboard accepted it.
  bool to_dashboard = false;
  std::string server_id;
  // On a shared device (khoj_students.h): the student who asked, and the
  // dashboard link the request went to (a student's own link has their id;
  // empty for the device's link). Kept on the device only.
  std::string student_id;
  std::string dashboard_link;
};

struct SiteLists {
  SiteLists();
  SiteLists(const SiteLists&);
  SiteLists& operator=(const SiteLists&);
  ~SiteLists();

  std::vector<std::string> blocked;  // Sorted, unique.
  std::vector<std::string> allowed;  // Sorted, unique. Allowed always.
  std::string today_date;            // YYYY-MM-DD the `today` list is for.
  std::vector<std::string> today;    // Sorted, unique. Allowed today only.
  std::vector<SiteRequest> requests;  // Newest first, one per host.
};

base::DictValue SiteListsToDict(const SiteLists& lists);
SiteLists SiteListsFromDict(const base::DictValue& dict);

// The decision of the guardian's rules for `host` at `today` (YYYY-MM-DD):
// true if a blocked rule matches and no allow rule at least as specific
// does.
bool IsBlockedByLists(const SiteLists& lists,
                      std::string_view host,
                      std::string_view today);

// One per browser process (khoj_services.h). UI thread only.
class SiteRules {
 public:
  SiteRules();
  SiteRules(const SiteRules&) = delete;
  SiteRules& operator=(const SiteRules&) = delete;
  ~SiteRules();

  // Loads sites.json.
  void Start();
  bool loaded() const { return loaded_; }
  // Runs `callback` once loaded (at once if it already is).
  void WhenLoaded(base::OnceClosure callback);

  // False until loaded.
  bool IsBlockedByGuardian(std::string_view host) const;

  // The lists, with an outdated `today` list and old requests left out.
  SiteLists lists() const;
  // The request for `host`, if any.
  std::optional<SiteRequest> RequestFor(std::string_view host) const;

  // Guardian changes (the caller checked the PIN). Hosts must be
  // normalized (NormalizeSiteHost). Return false if a list is full.
  bool AddBlocked(const std::string& host);
  void RemoveBlocked(const std::string& host);
  // Allows `host` and marks its request approved.
  bool Approve(const std::string& host, ApprovalScope scope);
  void Deny(const std::string& host);
  // Removes `host` from the always and today lists.
  void RemoveApproval(const std::string& host);
  // Forgets everything (the guardian removed the PIN).
  void Clear();

  // Student requests. Replaces any earlier request for the same host.
  // `student_id` is the student who asked (or empty), `dashboard_link` the
  // link it is sent to (see SiteRequest).
  void AddRequest(const std::string& host,
                  const std::string& note,
                  bool to_dashboard,
                  const std::string& student_id = std::string(),
                  const std::string& dashboard_link = std::string());
  void SetServerId(const std::string& host, const std::string& server_id);
  // Requests sent to the dashboard link `dashboard_link` (empty: the
  // device's link) that wait for an answer.
  std::vector<SiteRequest> PendingDashboardRequests(
      const std::string& dashboard_link = std::string()) const;
  // A decision from the dashboard. `status` is the protocol's string.
  void ApplyDashboardDecision(const std::string& server_id,
                              const std::string& status,
                              const std::string& scope);
  // The dashboard link `dashboard_link` ended: its pending requests will get
  // no answer.
  void ExpireDashboardRequests(
      const std::string& dashboard_link = std::string());

 private:
  void OnLoaded(SiteLists lists);
  void Prune();
  void Save();
  SiteRequest* FindRequest(std::string_view host);

  bool loaded_ = false;
  SiteLists lists_;
  std::vector<base::OnceClosure> waiting_;
  scoped_refptr<base::SequencedTaskRunner> file_runner_;
  base::WeakPtrFactory<SiteRules> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_SITE_RULES_H_
