// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_trackers.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/self_deleting.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "chrome/browser/khoj/khoj_site_rules.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/isolation_info.h"
#include "net/base/net_errors.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/self_deleting_url_loader_factory.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/url_loader_factory_builder.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/win/registry.h"
#endif

namespace khoj {

namespace {

constexpr int kFormatVersion = 1;
constexpr size_t kMaxFileBytes = 16 * 1024;
constexpr base::TimeDelta kSaveInterval = base::Minutes(1);

constexpr base::FilePath::CharType kStateFile[] =
    FILE_PATH_LITERAL("trackers.json");
constexpr base::FilePath::CharType kPolicyDir[] = FILE_PATH_LITERAL("managed");
// Next to the guardian's own policies (khoj_guardian.cc). Sorts before
// zz-exam.json, which does not set the same policy.
constexpr base::FilePath::CharType kPolicyFile[] =
    FILE_PATH_LITERAL("trackers.json");
// Chromium's policy for third-party cookies (prefs::kCookieControlsMode,
// components/content_settings/core/browser/cookie_settings_policy_handler.cc).
constexpr char kCookiePolicy[] = "BlockThirdPartyCookies";

#if BUILDFLAG(IS_WIN)
// The school's policy, as the time limit's (khoj_time_limit.cc).
constexpr wchar_t kPolicyKey[] = L"SOFTWARE\\Policies\\Khoj";
constexpr wchar_t kSchoolValue[] = L"TrackerBlocking";
#endif

bool IsHttpOrigin(const url::Origin& origin) {
  return !origin.opaque() && (origin.scheme() == url::kHttpScheme ||
                              origin.scheme() == url::kHttpsScheme);
}

bool EffectiveEnabled(const TrackerConfig& config) {
  if (config.school_set) {
    return config.school_enabled;
  }
  // Like the guardian's other settings, "off" applies only while a PIN is
  // set.
  return !config.guardian_pin || config.guardian_enabled;
}

// File and registry functions: run on the file sequence only.

base::FilePath StatePath() {
  const base::FilePath dir = GuardianDir();
  return dir.empty() ? dir : dir.Append(kStateFile);
}

base::FilePath PolicyPath() {
  const base::FilePath dir = GuardianDir();
  return dir.empty() ? dir : dir.Append(kPolicyDir).Append(kPolicyFile);
}

bool WriteJsonFile(const base::FilePath& path, const base::DictValue& dict) {
  std::optional<std::string> json = base::WriteJson(dict);
  return !path.empty() && json && base::CreateDirectory(path.DirName()) &&
         base::ImportantFileWriter::WriteFileAtomically(path, *json);
}

// The PIN and the school's policy; the guardian's choices come from the
// state file.
void ReadPolicyState(TrackerConfig& config) {
  config.guardian_pin = LoadGuardianState(GuardianDir()).has_pin;
#if BUILDFLAG(IS_WIN)
  base::win::RegKey policy(HKEY_LOCAL_MACHINE, kPolicyKey, KEY_QUERY_VALUE);
  DWORD value = 0;
  if (policy.Valid() &&
      policy.ReadValueDW(kSchoolValue, &value) == ERROR_SUCCESS) {
    config.school_set = true;
    config.school_enabled = value != 0;
  }
#endif
}

// While a PIN is set and blocking is on, third-party cookies are locked off
// too. Rewritten only when it changes: Chromium's folder loader watches the
// folder and reloads the policies.
void SyncCookiePolicy(const TrackerConfig& config) {
  const base::FilePath path = PolicyPath();
  if (path.empty()) {
    return;
  }
  if (!config.guardian_pin || !EffectiveEnabled(config)) {
    if (base::PathExists(path)) {
      base::DeleteFile(path);
    }
    return;
  }
  base::DictValue policies;
  policies.Set(kCookiePolicy, true);
  std::optional<std::string> json = base::WriteJson(policies);
  std::string current;
  if (json && base::ReadFileToStringWithMaxSize(path, &current, 4096) &&
      current == *json) {
    return;
  }
  WriteJsonFile(path, policies);
}

std::vector<std::string> CleanSites(const base::ListValue* list) {
  std::vector<std::string> sites;
  if (!list) {
    return sites;
  }
  for (const base::Value& value : *list) {
    if (!value.is_string()) {
      continue;
    }
    std::string host = NormalizeSiteHost(value.GetString());
    if (!host.empty() && sites.size() < kMaxTrackerAllowedSites) {
      sites.push_back(std::move(host));
    }
  }
  std::ranges::sort(sites);
  auto duplicates = std::ranges::unique(sites);
  sites.erase(duplicates.begin(), duplicates.end());
  return sites;
}

TrackerConfig ReadConfigOnly(bool guardian_enabled) {
  TrackerConfig config;
  config.guardian_enabled = guardian_enabled;
  ReadPolicyState(config);
  SyncCookiePolicy(config);
  return config;
}

// The URLLoaderFactory proxy. Lives on the UI thread, as Chromium's own
// proxies installed from WillCreateURLLoaderFactory do; it only looks at
// each request's URL and either passes the request on untouched or fails
// it, so it adds no hop to the responses.
class TrackerProxyFactory : public network::SelfDeletingURLLoaderFactory {
 public:
  TrackerProxyFactory(
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
      mojo::PendingRemote<network::mojom::URLLoaderFactory> target,
      url::Origin top_frame,
      base::SelfDeletingPassKey pass_key)
      : network::SelfDeletingURLLoaderFactory(std::move(receiver), pass_key),
        top_frame_(std::move(top_frame)) {
    target_.Bind(std::move(target));
    target_.set_disconnect_handler(base::BindOnce(
        &TrackerProxyFactory::OnTargetFactoryError, base::Unretained(this)));
  }
  TrackerProxyFactory(const TrackerProxyFactory&) = delete;
  TrackerProxyFactory& operator=(const TrackerProxyFactory&) = delete;

  // network::mojom::URLLoaderFactory:
  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override {
    TrackerBlocker* blocker = GetTrackerBlocker();
    if (blocker->ShouldBlock(request.url, top_frame_)) {
      blocker->RecordBlocked();
      mojo::Remote<network::mojom::URLLoaderClient>(std::move(client))
          ->OnComplete(
              network::URLLoaderCompletionStatus(net::ERR_BLOCKED_BY_CLIENT));
      return;
    }
    target_->CreateLoaderAndStart(std::move(loader), request_id, options,
                                  request, std::move(client),
                                  traffic_annotation);
  }

 private:
  ~TrackerProxyFactory() override = default;

  void OnTargetFactoryError() { DisconnectReceiversAndDestroy(); }

  const url::Origin top_frame_;
  mojo::Remote<network::mojom::URLLoaderFactory> target_;
};

}  // namespace

// The settings and today's count.
struct TrackerBlocker::Stored {
  TrackerConfig config;
  std::string date;
  int blocked = 0;
};

bool IsTrackerHost(std::string_view host) {
  std::string lower = base::ToLowerASCII(host);
  std::string_view rest(lower);
  if (rest.ends_with('.')) {
    rest.remove_suffix(1);
  }
  while (!rest.empty()) {
    if (std::ranges::binary_search(kTrackerDomains, rest)) {
      return true;
    }
    const size_t dot = rest.find('.');
    if (dot == std::string_view::npos) {
      break;
    }
    rest.remove_prefix(dot + 1);
  }
  return false;
}

size_t TrackerListSize() {
  return std::size(kTrackerDomains);
}

bool IsThirdPartyTracker(const GURL& url, const url::Origin& top_frame) {
  if (!url.SchemeIsHTTPOrHTTPS() || !IsHttpOrigin(top_frame)) {
    return false;
  }
  // Never the page's own site, such as a site's own analytics subdomain.
  if (net::registry_controlled_domains::SameDomainOrHost(
          url, top_frame,
          net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES)) {
    return false;
  }
  return IsTrackerHost(url.host());
}

std::string_view TrackerSourceName(TrackerSource source) {
  switch (source) {
    case TrackerSource::kDefault:
      return "default";
    case TrackerSource::kGuardianOff:
      return "guardianOff";
    case TrackerSource::kSchool:
      return "school";
    case TrackerSource::kSchoolOff:
      return "schoolOff";
  }
  return "default";
}

TrackerConfig::TrackerConfig() = default;
TrackerConfig::TrackerConfig(const TrackerConfig&) = default;
TrackerConfig& TrackerConfig::operator=(const TrackerConfig&) = default;
TrackerConfig::~TrackerConfig() = default;

namespace {

std::unique_ptr<TrackerBlocker::Stored> ReadStored() {
  auto stored = std::make_unique<TrackerBlocker::Stored>();
  ReadPolicyState(stored->config);
  const base::FilePath path = StatePath();
  std::string json;
  if (!path.empty() &&
      base::ReadFileToStringWithMaxSize(path, &json, kMaxFileBytes)) {
    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
    if (dict && dict->FindInt("version") == kFormatVersion) {
      stored->config.guardian_enabled =
          dict->FindBool("enabled").value_or(true);
      stored->config.allowed_sites =
          CleanSites(dict->FindList("allowedSites"));
      if (const std::string* date = dict->FindString("date")) {
        stored->date = *date;
      }
      stored->blocked =
          std::clamp(dict->FindInt("blocked").value_or(0), 0, 100000000);
    }
  }
  SyncCookiePolicy(stored->config);
  return stored;
}

void WriteStored(TrackerConfig config, std::string date, int blocked) {
  base::DictValue dict;
  dict.Set("version", kFormatVersion);
  dict.Set("enabled", config.guardian_enabled);
  base::ListValue sites;
  for (const std::string& site : config.allowed_sites) {
    sites.Append(site);
  }
  dict.Set("allowedSites", std::move(sites));
  dict.Set("date", date);
  dict.Set("blocked", blocked);
  WriteJsonFile(StatePath(), dict);
  SyncCookiePolicy(config);
}

}  // namespace

TrackerBlocker::TrackerBlocker()
    : file_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})),
      date_(LocalDateString(base::Time::Now())) {}

TrackerBlocker::~TrackerBlocker() = default;

void TrackerBlocker::Start() {
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&ReadStored),
      base::BindOnce(&TrackerBlocker::OnLoaded, weak_factory_.GetWeakPtr()));
  save_timer_.Start(FROM_HERE, kSaveInterval,
                    base::BindRepeating(&TrackerBlocker::Flush,
                                        base::Unretained(this)));
}

void TrackerBlocker::OnLoaded(std::unique_ptr<Stored> stored) {
  config_ = stored->config;
  loaded_ = true;
  RollDay();
  if (stored->date == date_) {
    // Requests blocked before the file was read are added on top.
    blocked_ += stored->blocked;
  }
}

void TrackerBlocker::Reload() {
  // Before the file is read, Start()'s read does all of this.
  if (!loaded_) {
    return;
  }
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&ReadConfigOnly, config_.guardian_enabled),
      base::BindOnce(&TrackerBlocker::OnConfigRead,
                     weak_factory_.GetWeakPtr()));
}

void TrackerBlocker::OnConfigRead(TrackerConfig config) {
  // The guardian's choices are kept in memory; only the PIN and the
  // school's policy are read again.
  config_.guardian_pin = config.guardian_pin;
  config_.school_set = config.school_set;
  config_.school_enabled = config.school_enabled;
}

void TrackerBlocker::Flush() {
  RollDay();
  if (!loaded_ || !dirty_) {
    return;
  }
  Save();
}

void TrackerBlocker::Save() {
  dirty_ = false;
  file_runner_->PostTask(FROM_HERE, base::BindOnce(&WriteStored, config_,
                                                   date_, blocked_));
}

void TrackerBlocker::RollDay() {
  std::string today = LocalDateString(base::Time::Now());
  if (today != date_) {
    date_ = std::move(today);
    blocked_ = 0;
    dirty_ = true;
  }
}

bool TrackerBlocker::enabled() const {
  return EffectiveEnabled(config_);
}

TrackerSource TrackerBlocker::source() const {
  if (config_.school_set) {
    return config_.school_enabled ? TrackerSource::kSchool
                                  : TrackerSource::kSchoolOff;
  }
  return enabled() ? TrackerSource::kDefault : TrackerSource::kGuardianOff;
}

int TrackerBlocker::blocked_today() {
  RollDay();
  return blocked_;
}

bool TrackerBlocker::ShouldBlock(const GURL& url,
                                 const url::Origin& top_frame) const {
  if (!enabled() || !IsThirdPartyTracker(url, top_frame)) {
    return false;
  }
  // The guardian's allowed sites apply only while a PIN is set.
  if (config_.guardian_pin) {
    for (const std::string& site : config_.allowed_sites) {
      if (HostMatches(top_frame.host(), site)) {
        return false;
      }
    }
  }
  return true;
}

void TrackerBlocker::RecordBlocked() {
  RollDay();
  if (blocked_ < 100000000) {
    ++blocked_;
  }
  dirty_ = true;
}

bool TrackerBlocker::SetGuardianEnabled(bool enabled) {
  if (!loaded_ || config_.school_set) {
    return false;
  }
  config_.guardian_enabled = enabled;
  Save();
  return true;
}

bool TrackerBlocker::AllowSite(const std::string& host) {
  const std::string site = NormalizeSiteHost(host);
  if (!loaded_ || site.empty()) {
    return false;
  }
  std::vector<std::string>& sites = config_.allowed_sites;
  if (std::ranges::binary_search(sites, site)) {
    return true;
  }
  if (sites.size() >= kMaxTrackerAllowedSites) {
    return false;
  }
  sites.insert(std::ranges::lower_bound(sites, site), site);
  Save();
  return true;
}

void TrackerBlocker::RemoveAllowedSite(const std::string& host) {
  const std::string site = NormalizeSiteHost(host);
  if (!loaded_ || site.empty()) {
    return;
  }
  std::erase(config_.allowed_sites, site);
  Save();
}

void TrackerBlocker::ClearGuardianSettings() {
  config_.guardian_enabled = true;
  config_.allowed_sites.clear();
  if (loaded_) {
    Save();
  }
}

base::DictValue TrackerBlocker::GetStatus(bool include_sites) {
  base::DictValue status;
  status.Set("enabled", enabled());
  status.Set("source", TrackerSourceName(source()));
  status.Set("guardianPin", config_.guardian_pin);
  status.Set("blockedToday", blocked_today());
  status.Set("listSize", static_cast<int>(TrackerListSize()));
  if (include_sites) {
    base::ListValue sites;
    for (const std::string& site : config_.allowed_sites) {
      sites.Append(site);
    }
    status.Set("allowedSites", std::move(sites));
    status.Set("maxSites", static_cast<int>(kMaxTrackerAllowedSites));
  }
  return status;
}

TrackerBlocker* GetTrackerBlocker() {
  // Created on first use, which can come before StartServices(): pages of
  // tabs restored at start-up load too. Never destroyed; StopServices()
  // saves its count.
  static base::NoDestructor<TrackerBlocker> blocker;
  static bool started = false;
  if (!started) {
    started = true;
    blocker->Start();
  }
  return blocker.get();
}

void MaybeProxyURLLoaderFactoryForTrackers(
    content::BrowserContext* browser_context,
    content::ContentBrowserClient::URLLoaderFactoryType type,
    const url::Origin& request_initiator,
    const net::IsolationInfo& isolation_info,
    network::URLLoaderFactoryBuilder& factory_builder) {
  using Type = content::ContentBrowserClient::URLLoaderFactoryType;
  // Subresources only: navigations (pages and frames) are left to
  // TrackerThrottle, and downloads, prefetches and DevTools are not touched.
  if (type != Type::kDocumentSubResource &&
      type != Type::kWorkerSubResource &&
      type != Type::kServiceWorkerSubResource) {
    return;
  }
  const url::Origin top_frame =
      isolation_info.top_frame_origin().value_or(request_initiator);
  // Khoj's and Chromium's own pages, extensions and opaque pages get no
  // proxy at all.
  if (!IsHttpOrigin(top_frame)) {
    return;
  }
  auto [receiver, remote] = factory_builder.Append();
  base::MakeSelfDeleting<TrackerProxyFactory>(std::move(receiver),
                                              std::move(remote), top_frame);
}

// static
void TrackerThrottle::MaybeCreateAndAdd(
    content::NavigationThrottleRegistry& registry) {
  // Pages themselves always open.
  if (registry.GetNavigationHandle().IsInOutermostMainFrame()) {
    return;
  }
  registry.AddThrottle(std::make_unique<TrackerThrottle>(registry));
}

TrackerThrottle::TrackerThrottle(content::NavigationThrottleRegistry& registry)
    : content::NavigationThrottle(registry) {}

TrackerThrottle::~TrackerThrottle() = default;

content::NavigationThrottle::ThrottleCheckResult
TrackerThrottle::WillStartRequest() {
  return Check();
}

content::NavigationThrottle::ThrottleCheckResult
TrackerThrottle::WillRedirectRequest() {
  return Check();
}

const char* TrackerThrottle::GetNameForLogging() {
  return "KhojTrackerThrottle";
}

content::NavigationThrottle::ThrottleCheckResult TrackerThrottle::Check() {
  content::RenderFrameHost* parent =
      navigation_handle()->GetParentFrameOrOuterDocument();
  if (!parent) {
    return PROCEED;
  }
  const url::Origin& top_frame =
      parent->GetOutermostMainFrame()->GetLastCommittedOrigin();
  TrackerBlocker* blocker = GetTrackerBlocker();
  if (!blocker->ShouldBlock(navigation_handle()->GetURL(), top_frame)) {
    return PROCEED;
  }
  blocker->RecordBlocked();
  // Hides the frame, as Chromium's ad filter does for ad frames.
  return BLOCK_REQUEST_AND_COLLAPSE;
}

}  // namespace khoj
