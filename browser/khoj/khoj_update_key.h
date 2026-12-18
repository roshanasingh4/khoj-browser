// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_UPDATE_KEY_H_
#define CHROME_BROWSER_KHOJ_KHOJ_UPDATE_KEY_H_

#include <array>
#include <cstdint>

// Ed25519 public keys that may sign update.json (docs/update-protocol.md).
// A manifest is accepted if any of them verifies its signature, so a new key
// can be added one release before the old one is removed
// (docs/releasing.md, "Rotating the key").
//
// Add a key as one row of 32 bytes, as printed by
// scripts/release/gen_update_key.py. With no keys, Khoj does not check for
// updates and khoj://update says so.
namespace khoj {

using UpdatePublicKey = std::array<uint8_t, 32>;

inline constexpr std::array<UpdatePublicKey, 0> kUpdatePublicKeys = {{
    // No key yet.
}};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_UPDATE_KEY_H_
