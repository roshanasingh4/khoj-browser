// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_TRACKERS_H_
#define CHROME_BROWSER_KHOJ_KHOJ_TRACKERS_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/navigation_throttle.h"

class GURL;

namespace content {
class BrowserContext;
class NavigationThrottleRegistry;
}  // namespace content

namespace net {
class IsolationInfo;
}

namespace network {
class URLLoaderFactoryBuilder;
}

namespace url {
class Origin;
}

// Tracker and ad network blocking (docs/adr/0030-tracker-blocking.md).
//
// When a page loads something from a domain on Khoj's tracker list
// (browser/khoj/trackers/trackers.txt, embedded as kTrackerDomains) and that
// domain is not the page's own site, the request is never sent:
//  - subresources (scripts, images, beacons, fetches) of documents and
//    workers, through a URLLoaderFactory proxy installed by
//    ChromeContentBrowserClient::WillCreateURLLoaderFactory
//    (patches/khoj/0025); they fail with ERR_BLOCKED_BY_CLIENT;
//  - frames (ad iframes), through TrackerThrottle; the frame collapses.
// Pages themselves always open: the top-level navigation is never checked,
// and nothing from the page's own site is blocked. Safe Browsing,
// certificate checks and the family DNS are not touched.
//
// On by default for every profile. A guardian, with the PIN, can turn it off
// for the device or allow sites where it breaks something; while a PIN is
// set and blocking is on, third-party cookies are locked off as well
// (managed/trackers.json, BlockThirdPartyCookies). On Windows a school can
// turn it on or off for the device with the registry value
// HKLM\SOFTWARE\Policies\Khoj\TrackerBlocking (DWORD 1 or 0), which wins.
// Exam mode and class sessions leave it on.
//
// Only a count of blocked requests for today is kept, in
// <user data dir>/Khoj Guardian/trackers.json with the guardian's settings.
// Nothing is sent anywhere.
namespace khoj {

// At most this many sites where the guardian allows trackers.
inline constexpr size_t kMaxTrackerAllowedSites = 100;

// True if `host` or one of its parent domains is on the tracker list. A
// trailing dot is ignored; case-insensitive.
bool IsTrackerHost(std::string_view host);

// The number of domains on the list.
size_t TrackerListSize();

// The decision for one request, without the guardian's or school's
// settings: true if `url` is http(s), on the tracker list and not the same
// site (registrable domain, or host) as `top_frame`, and `top_frame` is an
// http(s) page.
bool IsThirdPartyTracker(const GURL& url, const url::Origin& top_frame);

// Where the current setting comes from.
enum class TrackerSource {
  kDefault,      // On, as Khoj's default.
  kGuardianOff,  // Turned off by the guardian.
  kSchool,       // Turned on by the school's policy; the guardian cannot
                 // turn it off.
  kSchoolOff,    // Turned off by the school's policy.
};

// "default", "guardianOff", "school" or "schoolOff".
std::string_view TrackerSourceName(TrackerSource source);

// The settings, as stored and as the school sets them.
struct TrackerConfig {
  TrackerConfig();
  TrackerConfig(const TrackerConfig&);
  TrackerConfig& operator=(const TrackerConfig&);
  ~TrackerConfig();

  bool guardian_pin = false;
  // The guardian's own choice, kept even while a school's policy wins.
  bool guardian_enabled = true;
  // Normalized hosts (NormalizeSiteHost), sorted and unique.
  std::vector<std::string> allowed_sites;
  // From the school's policy, if any.
  bool school_set = false;
  bool school_enabled = true;
};

// One per browser process, created on first use (GetTrackerBlocker()) and
// never destroyed. UI thread.
class TrackerBlocker {
 public:
  TrackerBlocker();
  TrackerBlocker(const TrackerBlocker&) = delete;
  TrackerBlocker& operator=(const TrackerBlocker&) = delete;
  ~TrackerBlocker();

  // Reads the settings and today's count. Until they are read, blocking is
  // on with no allowed sites.
  void Start();
  // Reads the guardian's PIN state and the school's policy again, and
  // brings managed/trackers.json up to date. Called after the guardian
  // changes anything.
  void Reload();
  // Saves today's count now. Called at shutdown.
  void Flush();

  bool enabled() const;
  TrackerSource source() const;
  const TrackerConfig& config() const { return config_; }
  int blocked_today();

  // True if the request should not be sent (IsThirdPartyTracker, while
  // blocking is on and `top_frame` is not an allowed site).
  bool ShouldBlock(const GURL& url, const url::Origin& top_frame) const;
  // Adds one to today's count.
  void RecordBlocked();

  // The guardian's changes; only while a PIN is set (checked by the
  // caller). Each saves the settings and returns false if the change was
  // refused (a school's policy, a full list or an invalid site).
  bool SetGuardianEnabled(bool enabled);
  bool AllowSite(const std::string& host);
  void RemoveAllowedSite(const std::string& host);
  // Forgets the guardian's settings, when the PIN is removed.
  void ClearGuardianSettings();

  // For the pages: {"enabled", "source", "blockedToday", "listSize"} and,
  // with `include_sites`, "allowedSites" and "maxSites".
  base::DictValue GetStatus(bool include_sites);

  // What Start() reads from the file sequence (khoj_trackers.cc).
  struct Stored;

 private:
  void OnLoaded(std::unique_ptr<Stored> stored);
  void OnConfigRead(TrackerConfig config);
  // Starts a new day's count if the date changed.
  void RollDay();
  void Save();

  scoped_refptr<base::SequencedTaskRunner> file_runner_;
  TrackerConfig config_;
  bool loaded_ = false;
  std::string date_;
  int blocked_ = 0;
  bool dirty_ = false;
  base::RepeatingTimer save_timer_;
  base::WeakPtrFactory<TrackerBlocker> weak_factory_{this};
};

// Never null. UI thread.
TrackerBlocker* GetTrackerBlocker();

// Called from ChromeContentBrowserClient::WillCreateURLLoaderFactory
// (patches/khoj/0025) for every factory a renderer gets. Adds the blocking
// proxy to subresource factories of documents and workers whose top frame
// is an http(s) page.
void MaybeProxyURLLoaderFactoryForTrackers(
    content::BrowserContext* browser_context,
    content::ContentBrowserClient::URLLoaderFactoryType type,
    const url::Origin& request_initiator,
    const net::IsolationInfo& isolation_info,
    network::URLLoaderFactoryBuilder& factory_builder);

// Blocks frames (iframes and fenced frames) from tracker domains of
// another site. Added by SafetyThrottle::MaybeCreateAndAdd for navigations
// that are not in an outermost main frame.
class TrackerThrottle : public content::NavigationThrottle {
 public:
  static void MaybeCreateAndAdd(content::NavigationThrottleRegistry& registry);

  explicit TrackerThrottle(content::NavigationThrottleRegistry& registry);
  TrackerThrottle(const TrackerThrottle&) = delete;
  TrackerThrottle& operator=(const TrackerThrottle&) = delete;
  ~TrackerThrottle() override;

  // content::NavigationThrottle:
  ThrottleCheckResult WillStartRequest() override;
  ThrottleCheckResult WillRedirectRequest() override;
  const char* GetNameForLogging() override;

 private:
  ThrottleCheckResult Check();
};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_TRACKERS_H_
