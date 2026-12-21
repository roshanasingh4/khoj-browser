// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_TOOLBAR_H_
#define CHROME_BROWSER_KHOJ_KHOJ_TOOLBAR_H_

#include <memory>

#include "ui/actions/actions.h"
#include "ui/gfx/vector_icon_types.h"

class BrowserWindowInterface;

namespace views {
class View;
}

// The Khoj button in the desktop toolbar (not on Android). It is a pinned
// toolbar action, added to each window's actions by
// chrome/browser/ui/browser_actions.cc (patches/khoj/0009) and pinned by
// default (khoj_prefs.cc). Clicking it opens a small menu with Learning time,
// Guardian settings and Privacy, and "Switch student" on a device shared by
// students (khoj_students.h).
namespace khoj {

// Khoj's compass logo as a single-colour toolbar icon.
extern const gfx::VectorIcon kKhojLogoIcon;

// The Khoj button's action: `id` is kActionKhojMenu, `callback` shows the
// menu (see ShowToolbarMenu).
std::unique_ptr<actions::ActionItem> CreateToolbarAction(
    actions::ActionId id,
    actions::ActionItem::InvokeActionCallback callback);

// Opens the Khoj menu below `anchor` (the Khoj button, or the toolbar's
// overflow button when the Khoj button does not fit). If there is no
// anchor, opens khoj://learning instead.
void ShowToolbarMenu(BrowserWindowInterface* browser, views::View* anchor);

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_TOOLBAR_H_
