#!/usr/bin/env bash
# PowerShell snippets below are single-quoted on purpose ($vars are PowerShell's).
# shellcheck disable=SC2016
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
#
# Prepares a GitHub-hosted runner for a Chromium build stage: frees disk space,
# installs required SDKs, and exports KHOJ_WORK / KHOJ_CKPT to later steps.
# Parts adapted from ungoogled-chromium-windows/-macos CI (BSD-3-Clause).
set -euo pipefail

platform="${1:?usage: prepare_runner.sh windows|macos}"

report_disk() { echo "::group::Disk ($1)"; df -h 2>/dev/null || true; echo "::endgroup::"; }
report_disk "before cleanup"

case "$platform" in
  windows)
    git config --global core.longpaths true
    git config --global core.autocrlf false
    git config --global core.filemode false

    # Chromium 159 requires Windows SDK 10.0.28000.0 (same requirement as
    # ungoogled-chromium-windows for this milestone).
    pwsh -NoProfile -Command '
      $ErrorActionPreference = "Stop"
      if (Test-Path "C:\Program Files (x86)\Windows Kits\10\Include\10.0.28000.0") { Write-Host "SDK present"; exit 0 }
      $installer = "$env:TEMP\winsdksetup.exe"
      Invoke-WebRequest -Uri "https://download.microsoft.com/download/38ab8f6d-3676-4860-ae84-3361308b9d7f/KIT_BUNDLE_WINDOWSSDK_MEDIACREATION/winsdksetup.exe" -OutFile $installer
      $sig = Get-AuthenticodeSignature $installer
      if ($sig.Status -ne "Valid" -or $sig.SignerCertificate.Subject -notmatch "Microsoft Corporation") { throw "SDK installer signature check failed" }
      $p = Start-Process -FilePath $installer -ArgumentList "/features OptionId.DesktopCPPx64 OptionId.DesktopCPPx86 OptionId.DesktopCPPArm64 OptionId.WindowsDesktopDebuggers /q /norestart /ceip off" -PassThru -Wait
      if ($p.ExitCode -ne 0) { throw "winsdksetup failed: $($p.ExitCode)" }
    '

    # Free space: Android SDK is not needed.
    rm -rf /c/Android 2>/dev/null || true

    # Work on whichever of C: / D: has more free space.
    pick=$(pwsh -NoProfile -Command '(Get-PSDrive -PSProvider FileSystem | Where-Object { $_.Name -in "C","D" } | Sort-Object Free -Descending | Select-Object -First 1).Name')
    pick=$(echo "$pick" | tr -d '\r')
    echo "KHOJ_WORK=${pick}:/k" >> "$GITHUB_ENV"
    echo "KHOJ_CKPT=${pick}:/ckpt" >> "$GITHUB_ENV"
    ;;

  macos)
    # Keep only the newest stable Xcode and make it active. Runner images also
    # ship symlinked aliases (e.g. Xcode_26.6.0.app -> Xcode_26.6.app), so pick
    # real directories only and never delete the one an alias points to.
    xcode=$(find /Applications -maxdepth 1 -type d -name "Xcode_*.app" ! -iname "*beta*" ! -iname "*release_candidate*" | sort -V | tail -1)
    [ -n "$xcode" ] || { echo "No Xcode found"; exit 1; }
    xcode=$(cd "$xcode" && pwd -P)
    echo "Using $xcode"
    find /Applications -maxdepth 1 -type d -name "Xcode_*.app" | while read -r other; do
      if [ "$(cd "$other" && pwd -P)" != "$xcode" ]; then sudo rm -rf "$other"; fi
    done
    sudo xcode-select --switch "$xcode"
    xcrun --show-sdk-version
    sudo xcrun simctl delete all 2>/dev/null || true
    sudo rm -rf "${ANDROID_HOME:-/nonexistent}" ~/Library/Developer/CoreSimulator 2>/dev/null || true
    sudo mdutil -a -i off >/dev/null 2>&1 || true
    command -v zstd >/dev/null || brew install zstd
    echo "KHOJ_WORK=$HOME/k" >> "$GITHUB_ENV"
    echo "KHOJ_CKPT=$HOME/ckpt" >> "$GITHUB_ENV"
    ;;

  *) echo "Unknown platform: $platform"; exit 1 ;;
esac

report_disk "after cleanup"
