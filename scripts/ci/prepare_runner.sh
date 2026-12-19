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

platform="${1:?usage: prepare_runner.sh windows|macos|android|android-arm|linux}"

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

  android|android-arm|linux)
    # Android and Linux are built on Ubuntu. Chromium brings its own clang,
    # sysroot, Android SDK, NDK and JDK, so the runner's copies and other
    # unused tools go.
    sudo rm -rf /usr/local/lib/android /usr/share/dotnet /opt/ghc /usr/local/.ghcup \
      /opt/hostedtoolcache/CodeQL /usr/local/share/boost /usr/local/share/powershell \
      /usr/local/share/chromium /usr/local/lib/node_modules /opt/microsoft /opt/google \
      /usr/lib/jvm /usr/share/swift /opt/az "$AGENT_TOOLSDIRECTORY/go" \
      "$AGENT_TOOLSDIRECTORY/PyPy" "$AGENT_TOOLSDIRECTORY/Ruby" 2>/dev/null || true
    sudo docker image prune --all --force >/dev/null 2>&1 || true
    command -v zstd >/dev/null || { sudo apt-get update -q && sudo apt-get install -y -q zstd; }

    # The source and build go on the bigger disk, the checkpoint on the other.
    root_free=$(df --output=avail -B1 / | tail -1)
    mnt_free=$(df --output=avail -B1 /mnt 2>/dev/null | tail -1 || echo 0)
    if [ "${mnt_free:-0}" -gt "$root_free" ]; then
      work=/mnt/k; ckpt="$HOME/ckpt"
    else
      work="$HOME/k"; ckpt=/mnt/ckpt
    fi
    sudo mkdir -p "$work" "$ckpt"
    sudo chown "$(id -u):$(id -g)" "$work" "$ckpt"

    # Linking Chrome needs more memory than the runner has; add swap.
    if [ ! -f /mnt/khoj.swap ]; then
      sudo fallocate -l 8G /mnt/khoj.swap && sudo chmod 600 /mnt/khoj.swap &&
        sudo mkswap /mnt/khoj.swap >/dev/null && sudo swapon /mnt/khoj.swap || true
    fi
    free -h

    echo "KHOJ_TARGET=$platform" >> "$GITHUB_ENV"
    echo "KHOJ_WORK=$work" >> "$GITHUB_ENV"
    echo "KHOJ_CKPT=$ckpt" >> "$GITHUB_ENV"
    ;;

  *) echo "Unknown platform: $platform"; exit 1 ;;
esac

report_disk "after cleanup"
