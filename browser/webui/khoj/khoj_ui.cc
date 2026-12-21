// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/khoj/khoj_ui.h"

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/memory/ref_counted_memory.h"
#include "base/strings/string_util.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/khoj/khoj_data_saver.h"
#include "chrome/browser/khoj/khoj_exam.h"
#include "chrome/browser/khoj/khoj_prefs.h"
#include "chrome/browser/khoj/khoj_reading.h"
#include "chrome/browser/khoj/khoj_strings.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/khoj/khoj_safety_throttle.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_students.h"
#include "chrome/browser/khoj/khoj_update.h"
#include "chrome/browser/ui/webui/khoj/khoj_blocked_handler.h"
#include "chrome/browser/ui/webui/khoj/khoj_data_handler.h"
#include "chrome/browser/ui/webui/khoj/khoj_exam_handler.h"
#include "chrome/browser/ui/webui/khoj/khoj_guardian_handler.h"
#include "chrome/browser/ui/webui/khoj/khoj_learning_handler.h"
#include "chrome/browser/ui/webui/khoj/khoj_reading_handler.h"
#include "chrome/browser/ui/webui/khoj/khoj_report_handler.h"
#include "chrome/browser/ui/webui/khoj/khoj_students_handler.h"
#include "chrome/browser/ui/webui/khoj/khoj_update_handler.h"
#include "chrome/browser/ui/webui/khoj/khoj_welcome_handler.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/search_engines/ui_thread_search_terms_data.h"
#include "chrome/browser/ui/webui/favicon_source.h"
#include "chrome/common/pref_names.h"
#include "components/favicon_base/favicon_url_parser.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "ui/webui/webui_util.h"
#include "url/gurl.h"

namespace khoj {

namespace {

using Files = std::map<std::string, std::string, std::less<>>;

// chrome://khoj-photos serves the new tab page's background photos.
constexpr char kPhotosHost[] = "khoj-photos";
constexpr char kPhotosUrl[] = "chrome://khoj-photos/";

constexpr char kFallbackSearchUrl[] =
    "https://www.google.com/search?q={searchTerms}";

// Returns the default search engine's results URL with a {searchTerms}
// placeholder, which the new-tab page fills in.
std::string SearchUrlTemplate(Profile* profile) {
  TemplateURLService* service =
      TemplateURLServiceFactory::GetForProfile(profile);
  const TemplateURL* engine =
      service ? service->GetDefaultSearchProvider() : nullptr;
  if (!engine) {
    return kFallbackSearchUrl;
  }
  constexpr char kMarker[] = "KHOJSEARCHTERMSMARKER";
  std::string url = engine->url_ref().ReplaceSearchTerms(
      TemplateURLRef::SearchTermsArgs(u"KHOJSEARCHTERMSMARKER"),
      UIThreadSearchTermsData());
  if (url.find(kMarker) == std::string::npos) {
    return kFallbackSearchUrl;
  }
  base::ReplaceFirstSubstringAfterOffset(&url, 0, kMarker, "{searchTerms}");
  return url;
}

void SetUpSource(Profile* profile,
                 const std::string& host,
                 base::span<const Resource> resources,
                 base::span<const LocalizedText> texts,
                 const std::map<std::string, std::string>& extra_strings) {
  content::WebUIDataSource* source =
      content::WebUIDataSource::CreateAndAdd(profile, host);
  webui::SetJSModuleDefaults(source);
  webui::EnableTrustedTypesCSP(source);
  source->UseStringsJs();
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ImgSrc,
      "img-src 'self' chrome://favicon2 chrome://khoj-photos data:;");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::StyleSrc,
      "style-src 'self' chrome://resources;");

  std::map<std::string, std::string> strings = LocalizedStrings(texts);
#if BUILDFLAG(IS_ANDROID)
  // A string named "<key>Android" replaces "<key>" on Android ("this device"
  // instead of "this computer", phone-specific advice).
  constexpr std::string_view kAndroidSuffix = "Android";
  for (const auto& [key, value] : LocalizedStrings(texts)) {
    if (key.size() > kAndroidSuffix.size() && key.ends_with(kAndroidSuffix)) {
      strings[key.substr(0, key.size() - kAndroidSuffix.size())] = value;
    }
  }
  // Lets pages leave out what a platform lacks (extensions on Android).
  strings["platform"] = "android";
#else
  strings["platform"] = "desktop";
#endif
  // The student's text spacing and focus ring on Khoj's own pages too
  // (khoj_reading.h, khoj_settings.js).
  strings["readingClasses"] = ReadingPageClasses(GetReading()->current());
  for (const auto& [key, value] : extra_strings) {
    strings[key] = value;
  }
  for (const auto& [key, value] : strings) {
    source->AddString(key, value);
  }

  Files files;
  for (const Resource& resource : resources) {
    std::string content(resource.content);
    if (base::EndsWith(resource.path, ".html")) {
      content = ExpandHtml(content, strings);
      files[""] = content;  // The page itself is served at the root path.
    }
    files[std::string(resource.path)] = std::move(content);
  }

  source->SetRequestFilter(
      base::BindRepeating(
          [](const Files& files, const std::string& path) {
            return files.contains(path.substr(0, path.find('?')));
          },
          files),
      base::BindRepeating(
          [](const Files& files, const std::string& path,
             content::WebUIDataSource::GotDataCallback callback) {
            auto it = files.find(path.substr(0, path.find('?')));
            std::move(callback).Run(
                base::MakeRefCounted<base::RefCountedString>(it->second));
          },
          files));
}

// Serves the new tab page's background photos, which are compiled into the
// browser (kNewTabPhotos), as WebP. A WebUIDataSource serves every file whose
// type it does not know as text/html, so the photos have their own source.
class PhotoSource : public content::URLDataSource {
 public:
  PhotoSource() = default;
  PhotoSource(const PhotoSource&) = delete;
  PhotoSource& operator=(const PhotoSource&) = delete;
  ~PhotoSource() override = default;

  // content::URLDataSource:
  std::string GetSource() override { return kPhotosHost; }

  void StartDataRequest(const GURL& url,
                        const content::WebContents::Getter& wc_getter,
                        GotDataCallback callback) override {
    const std::string path = content::URLDataSource::URLToRequestPath(url);
    const std::string_view name =
        std::string_view(path).substr(0, path.find('?'));
    for (const Resource& photo : kNewTabPhotos) {
      if (photo.path == name) {
        std::move(callback).Run(
            base::MakeRefCounted<base::RefCountedStaticMemory>(
                base::as_byte_span(photo.content)));
        return;
      }
    }
    std::move(callback).Run(nullptr);
  }

  std::string GetMimeType(const GURL& url) override { return "image/webp"; }
};

// Live state of Khoj's protections for khoj://privacy: for each, an id
// ("on"/"off", used for styling) and the localized label.
std::map<std::string, std::string> ProtectionStates(Profile* profile) {
  const std::map<std::string, std::string> strings =
      LocalizedStrings(kPrivacyStrings);
  std::map<std::string, std::string> states;
  auto add = [&](const std::string& name, bool on) {
    states[name + "StateId"] = on ? "on" : "off";
    states[name + "State"] = strings.at(on ? "stateOn" : "stateOff");
  };

  const PrefService* prefs = profile->GetPrefs();
  add("safeSearch",
      prefs->GetBoolean(policy::policy_prefs::kForceGoogleSafeSearch));
  add("youtube",
      prefs->GetInteger(policy::policy_prefs::kForceYouTubeRestrict) > 0);

  // The family filter is on when secure DNS uses Cloudflare for Families.
  const PrefService* local_state = g_browser_process->local_state();
  const std::string mode = local_state->GetString(prefs::kDnsOverHttpsMode);
  const std::string templates =
      local_state->GetString(prefs::kDnsOverHttpsTemplates);
  add("familyDns", (mode == "secure" || mode == "automatic") &&
                       templates.find("family.cloudflare-dns.com") !=
                           std::string::npos);
  return states;
}

// The newer version for the new tab page's update notice, or empty.
std::string AvailableUpdateVersion() {
  UpdateChecker* checker = GetUpdateChecker();
  if (!checker || !checker->available()) {
    return std::string();
  }
  const UpdateChecker::Status status = checker->status();
  if (status != UpdateChecker::Status::kAvailable &&
      status != UpdateChecker::Status::kDownloaded &&
      status != UpdateChecker::Status::kDownloadFailed &&
      status != UpdateChecker::Status::kInstallFailed &&
      status != UpdateChecker::Status::kRestartRequired) {
    return std::string();
  }
  return checker->available()->version;
}

}  // namespace

KhojUI::KhojUI(content::WebUI* web_ui, const std::string& host)
    : KhojUI(web_ui, host, GURL()) {}

KhojUI::KhojUI(content::WebUI* web_ui,
               const std::string& host,
               const GURL& url)
    : content::WebUIController(web_ui) {
  Profile* profile = Profile::FromWebUI(web_ui);
  // The language chosen on khoj://welcome, if any.
  LoadPageLanguage();
  if (host == kBlockedHost) {
    SetUpSource(profile, host, kBlockedResources, kBlockedStrings, {});
    web_ui->AddMessageHandler(std::make_unique<BlockedHandler>(url));
  } else if (host == kNewTabHost) {
    SetUpSource(profile, host, kNewTabResources, kNewTabStrings,
                {{"searchUrl", SearchUrlTemplate(profile)},
                 {"defaultShortcuts", std::string(kDefaultShortcutsJson)},
                 {"ncertClasses", std::string(kNcertClassesJson)},
                 {"faviconBase", "chrome://favicon2/"},
                 {"updateVersion", AvailableUpdateVersion()},
                 {"photos", std::string(kNewTabPhotosJson)},
                 {"photoBase", kPhotosUrl}});
    if (!kNewTabPhotos.empty()) {
      content::URLDataSource::Add(profile, std::make_unique<PhotoSource>());
    }
    content::URLDataSource::Add(
        profile, std::make_unique<FaviconSource>(
                     profile, chrome::FaviconUrlFormat::kFavicon2));
    // Today's learning time and the guardian status, both read on the
    // device. Read only: the page cannot change any setting.
    web_ui->AddMessageHandler(std::make_unique<LearningHandler>(
        profile->GetPath(), LearningHandler::Page::kNewTab));
    web_ui->AddMessageHandler(
        std::make_unique<GuardianHandler>(GuardianHandler::Page::kNewTab));
    // The student using Khoj, for the "Switch student" chip. Read only.
    web_ui->AddMessageHandler(
        std::make_unique<StudentsHandler>(StudentsHandler::Page::kReadOnly));
    // "Data saver on" and the data budget notice. Read only.
    web_ui->AddMessageHandler(
        std::make_unique<DataHandler>(DataHandler::Page::kNewTab));
  } else if (host == kWelcomeHost) {
    SetUpSource(profile, host, kWelcomeResources, kWelcomeStrings, {});
    web_ui->AddMessageHandler(std::make_unique<WelcomeHandler>());
  } else if (host == kLearningHost) {
    SetUpSource(profile, host, kLearningResources, kLearningStrings, {});
    web_ui->AddMessageHandler(std::make_unique<LearningHandler>(
        profile->GetPath(), LearningHandler::Page::kLearning));
    web_ui->AddMessageHandler(
        std::make_unique<StudentsHandler>(StudentsHandler::Page::kReadOnly));
  } else if (host == kStudentsHost) {
    SetUpSource(profile, host, kStudentsResources, kStudentsStrings, {});
    web_ui->AddMessageHandler(
        std::make_unique<StudentsHandler>(StudentsHandler::Page::kStudents));
  } else if (host == kReadingHost) {
    SetUpSource(profile, host, kReadingResources, kReadingStrings, {});
    web_ui->AddMessageHandler(std::make_unique<ReadingHandler>());
  } else if (host == kUpdateHost) {
    SetUpSource(profile, host, kUpdateResources, kUpdateStrings,
                {{"currentVersion", std::string(kKhojVersion)},
                 {"chromiumVersion", std::string(kChromiumVersion)}});
    web_ui->AddMessageHandler(std::make_unique<UpdateHandler>(profile));
  } else if (host == kGuardianHost) {
    SetUpSource(profile, host, kGuardianResources, kGuardianStrings,
                {{"autoInstallSupported",
                  AutoInstallSupportedOnPlatform() ? "true" : "false"}});
    web_ui->AddMessageHandler(
        std::make_unique<GuardianHandler>(GuardianHandler::Page::kGuardian));
    web_ui->AddMessageHandler(
        std::make_unique<StudentsHandler>(StudentsHandler::Page::kReadOnly));
  } else if (host == kReportHost) {
    SetUpSource(profile, host, kReportResources, kReportStrings, {});
    web_ui->AddMessageHandler(std::make_unique<ReportHandler>(profile));
  } else if (host == kExamHost) {
    SetUpSource(profile, host, kExamResources, kExamStrings, {});
    web_ui->AddMessageHandler(std::make_unique<ExamHandler>());
  } else if (host == kDataHost) {
    SetUpSource(profile, host, kDataResources, kDataStrings, {});
    web_ui->AddMessageHandler(
        std::make_unique<DataHandler>(DataHandler::Page::kData));
  } else {
    SetUpSource(profile, host, kPrivacyResources, kPrivacyStrings,
                ProtectionStates(profile));
    // Read only: who manages this browser and the linked dashboard.
    web_ui->AddMessageHandler(
        std::make_unique<GuardianHandler>(GuardianHandler::Page::kPrivacy));
  }
}

KhojUI::~KhojUI() = default;

WEB_UI_CONTROLLER_TYPE_IMPL(KhojUI)

KhojNewTabUIConfig::KhojNewTabUIConfig()
    : WebUIConfig(content::kChromeUIScheme, kNewTabHost) {}

bool KhojNewTabUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  // Incognito and guest windows keep Chromium's own new tab page.
  return !Profile::FromBrowserContext(browser_context)->IsOffTheRecord();
}

std::unique_ptr<content::WebUIController>
KhojNewTabUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                          const GURL& url) {
  return std::make_unique<KhojUI>(web_ui, kNewTabHost);
}

KhojPrivacyUIConfig::KhojPrivacyUIConfig()
    : WebUIConfig(content::kChromeUIScheme, kPrivacyHost) {}

std::unique_ptr<content::WebUIController>
KhojPrivacyUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                           const GURL& url) {
  return std::make_unique<KhojUI>(web_ui, kPrivacyHost);
}

KhojGuardianUIConfig::KhojGuardianUIConfig()
    : WebUIConfig(content::kChromeUIScheme, kGuardianHost) {}

std::unique_ptr<content::WebUIController>
KhojGuardianUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                            const GURL& url) {
  return std::make_unique<KhojUI>(web_ui, kGuardianHost);
}

KhojLearningUIConfig::KhojLearningUIConfig()
    : WebUIConfig(content::kChromeUIScheme, kLearningHost) {}

bool KhojLearningUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  // Incognito and Guest windows record no learning time.
  return !Profile::FromBrowserContext(browser_context)->IsOffTheRecord();
}

std::unique_ptr<content::WebUIController>
KhojLearningUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                            const GURL& url) {
  return std::make_unique<KhojUI>(web_ui, kLearningHost);
}

KhojBlockedUIConfig::KhojBlockedUIConfig()
    : WebUIConfig(content::kChromeUIScheme, kBlockedHost) {}

std::unique_ptr<content::WebUIController>
KhojBlockedUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                           const GURL& url) {
  return std::make_unique<KhojUI>(web_ui, kBlockedHost, url);
}

KhojUpdateUIConfig::KhojUpdateUIConfig()
    : WebUIConfig(content::kChromeUIScheme, kUpdateHost) {}

std::unique_ptr<content::WebUIController>
KhojUpdateUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                          const GURL& url) {
  return std::make_unique<KhojUI>(web_ui, kUpdateHost);
}

KhojWelcomeUIConfig::KhojWelcomeUIConfig()
    : WebUIConfig(content::kChromeUIScheme, kWelcomeHost) {}

bool KhojWelcomeUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  // The language choice is browser-wide; Incognito and Guest cannot set it.
  return !Profile::FromBrowserContext(browser_context)->IsOffTheRecord();
}

std::unique_ptr<content::WebUIController>
KhojWelcomeUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                           const GURL& url) {
  return std::make_unique<KhojUI>(web_ui, kWelcomeHost);
}

KhojReportUIConfig::KhojReportUIConfig()
    : WebUIConfig(content::kChromeUIScheme, kReportHost) {}

std::unique_ptr<content::WebUIController>
KhojReportUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                          const GURL& url) {
  return std::make_unique<KhojUI>(web_ui, kReportHost);
}

KhojExamUIConfig::KhojExamUIConfig()
    : WebUIConfig(content::kChromeUIScheme, kExamHost) {}

bool KhojExamUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  // Exam mode covers the whole browser; it is started and ended from normal
  // windows only (private windows are off while an exam runs).
  return !Profile::FromBrowserContext(browser_context)->IsOffTheRecord();
}

std::unique_ptr<content::WebUIController>
KhojExamUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                        const GURL& url) {
  return std::make_unique<KhojUI>(web_ui, kExamHost);
}

KhojStudentsUIConfig::KhojStudentsUIConfig()
    : WebUIConfig(content::kChromeUIScheme, kStudentsHost) {}

bool KhojStudentsUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  // Picking a student is for the browser itself, not for Incognito or
  // Guest windows.
  return !Profile::FromBrowserContext(browser_context)->IsOffTheRecord();
}

std::unique_ptr<content::WebUIController>
KhojStudentsUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                            const GURL& url) {
  return std::make_unique<KhojUI>(web_ui, kStudentsHost);
}

KhojReadingUIConfig::KhojReadingUIConfig()
    : WebUIConfig(content::kChromeUIScheme, kReadingHost) {}

bool KhojReadingUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  // The settings belong to the student using Khoj; Incognito and Guest
  // windows follow them but cannot change them.
  return !Profile::FromBrowserContext(browser_context)->IsOffTheRecord();
}

std::unique_ptr<content::WebUIController>
KhojReadingUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                           const GURL& url) {
  return std::make_unique<KhojUI>(web_ui, kReadingHost);
}

KhojDataUIConfig::KhojDataUIConfig()
    : WebUIConfig(content::kChromeUIScheme, kDataHost) {}

bool KhojDataUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  // The data meter is the device's; Incognito and Guest windows do not show
  // which sites used data.
  return !Profile::FromBrowserContext(browser_context)->IsOffTheRecord();
}

std::unique_ptr<content::WebUIController>
KhojDataUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                        const GURL& url) {
  return std::make_unique<KhojUI>(web_ui, kDataHost);
}

}  // namespace khoj
