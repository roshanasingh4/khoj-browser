// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://report: "Report a problem". Builds a plain-text report on the
// device from what the user types and a few facts about the browser
// (ReportHandler, browser/webui/khoj/khoj_report_handler.cc). The user sees
// the exact text and chooses to copy it, save it or open it on GitHub.
// Nothing is sent from this page. See docs/adr/0019-report-a-problem.md.

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

interface ReportInfo {
  khojVersion: string;
  chromiumVersion: string;
  os: string;
  osVersion: string;
  arch: string;
  guardian: boolean;
  extensionMode: 'all'|'approved'|'none'|'unavailable';
  dashboard: boolean;
  familyDns: boolean;
  safeBrowsing: boolean;
}

const ISSUE_URL = 'https://github.com/roshanasingh4/khoj-browser/issues/new';
// GitHub refuses very long addresses; longer reports are pasted instead.
const MAX_URL_LENGTH = 7500;
const ANDROID = loadTimeData.getString('platform') === 'android';

let info: ReportInfo|null = null;

function $<T extends HTMLElement>(id: string): T {
  const el = document.getElementById(id);
  if (!el) {
    throw new Error(`Missing #${id}`);
  }
  return el as T;
}

function text(key: string): string {
  return loadTimeData.getString(key);
}

function field(id: string): string {
  return ($<HTMLInputElement|HTMLTextAreaElement>(id).value || '').trim();
}

function yesNo(value: boolean): string {
  return text(value ? 'reportYes' : 'reportNo');
}

function onOff(value: boolean): string {
  return text(value ? 'reportOn' : 'reportOff');
}

function extensions(mode: ReportInfo['extensionMode']): string {
  switch (mode) {
    case 'approved':
      return text('reportExtApproved');
    case 'none':
      return text('reportExtNone');
    case 'unavailable':
      return text('reportExtUnavailable');
    default:
      return text('reportExtAll');
  }
}

// The whole report. Only what the user typed and the facts in ReportInfo.
function buildReport(): string {
  const notGiven = text('reportNotGiven');
  const lines = [
    text('reportHeading'),
    '',
    `${text('reportSummary')}: ${field('summary') || notGiven}`,
    '',
    `${text('reportDetails')}:`,
    field('details') || notGiven,
    '',
    `${text('reportSteps')}:`,
    field('steps') || notGiven,
    '',
    text('reportAbout'),
  ];
  if (info) {
    const platform = [info.os, info.osVersion].filter(Boolean).join(' ') +
        (info.arch ? ` (${info.arch})` : '');
    const safeBrowsing = onOff(info.safeBrowsing) +
        (ANDROID ? ` ${text('reportSbAndroid')}` : '');
    lines.push(
        `${text('reportKhoj')}: ${info.khojVersion}`,
        `${text('reportChromium')}: ${info.chromiumVersion}`,
        `${text('reportPlatform')}: ${platform}`,
        `${text('reportGuardian')}: ${yesNo(info.guardian)}`,
        `${text('reportExtensions')}: ${extensions(info.extensionMode)}`,
        `${text('reportDashboard')}: ${yesNo(info.dashboard)}`,
        `${text('reportFamilyDns')}: ${onOff(info.familyDns)}`,
        `${text('reportSafeBrowsing')}: ${safeBrowsing}`);
  } else {
    lines.push(text('reportNoInfo'));
  }
  lines.push('', text('reportFooter'));
  return lines.join('\n');
}

function issueUrl(body: string): string {
  const params = new URLSearchParams();
  params.set('title', field('summary') || text('reportDefaultTitle'));
  params.set('body', body);
  return `${ISSUE_URL}?${params.toString()}`;
}

function fullUrl(): string {
  return issueUrl(buildReport());
}

function render() {
  const report = buildReport();
  $('preview').textContent = report;
  const url = issueUrl(report);
  $<HTMLAnchorElement>('github').href =
      url.length <= MAX_URL_LENGTH ? url : issueUrl(text('reportPasteHere'));
}

function showStatus(key: string, kind: 'ok'|'error' = 'ok') {
  const status = $('status');
  status.dataset['kind'] = kind;
  // Cleared first, so the same message twice ("Copied.") is read out again.
  status.textContent = '';
  window.setTimeout(() => {
    status.textContent = text(key);
  }, 100);
}

async function copyReport(): Promise<boolean> {
  try {
    await navigator.clipboard.writeText(buildReport());
    return true;
  } catch {
    return false;
  }
}

$('copy').addEventListener('click', async () => {
  const ok = await copyReport();
  showStatus(ok ? 'copied' : 'copyFailed', ok ? 'ok' : 'error');
});

$('save').addEventListener('click', () => {
  const blob = new Blob([buildReport() + '\n'], {type: 'text/plain'});
  const url = URL.createObjectURL(blob);
  const link = document.createElement('a');
  link.href = url;
  link.download = 'khoj-problem-report.txt';
  document.body.append(link);
  link.click();
  link.remove();
  setTimeout(() => URL.revokeObjectURL(url), 10000);
  showStatus('saved');
});

$('github').addEventListener('click', async () => {
  // A report too long for an address is copied, and the issue asks the
  // user to paste it.
  if (fullUrl().length > MAX_URL_LENGTH) {
    const ok = await copyReport();
    showStatus(ok ? 'tooLong' : 'copyFailed', ok ? 'ok' : 'error');
  } else {
    showStatus('githubOpened');
  }
});

for (const id of ['summary', 'details', 'steps']) {
  $(id).addEventListener('input', render);
}

render();
sendWithPromise('getReportInfo')
    .then((reply: ReportInfo) => {
      info = reply;
      render();
    })
    .catch(() => {
      showStatus('loadFailed', 'error');
    });
