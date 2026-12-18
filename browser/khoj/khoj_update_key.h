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

inline constexpr std::array<UpdatePublicKey, 1> kUpdatePublicKeys = {{
    // Key 1, created 2026-12-18 (docs/releasing.md).
    {{0x45, 0xea, 0x85, 0x9f, 0x2c, 0x8b, 0x00, 0x94,
      0xc6, 0xe0, 0x26, 0xea, 0x8f, 0x2b, 0xda, 0x32,
      0x19, 0x7d, 0xf8, 0x17, 0xb2, 0xe9, 0xba, 0x93,
      0xe7, 0xca, 0xa7, 0x69, 0xd2, 0xbb, 0x0a, 0x76}},
}};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_UPDATE_KEY_H_
