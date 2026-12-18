-- Copyright (c) 2026 The Khoj Authors. All rights reserved.
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.
--
-- Initial schema. Times are Unix seconds (UTC). Dates are 'YYYY-MM-DD' in
-- the reporting browser's local time zone. Secrets (session, device and
-- invite tokens, pairing codes) are stored only as SHA-256 hashes.

CREATE TABLE settings (
  key   TEXT PRIMARY KEY,
  value TEXT NOT NULL
) STRICT;

CREATE TABLE users (
  id            INTEGER PRIMARY KEY,
  email         TEXT NOT NULL UNIQUE COLLATE NOCASE,
  password_hash TEXT NOT NULL,
  role          TEXT NOT NULL CHECK (role IN ('admin', 'viewer')),
  created_at    INTEGER NOT NULL
) STRICT;

CREATE TABLE sessions (
  token_hash   BLOB PRIMARY KEY,
  user_id      INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
  csrf_token   TEXT NOT NULL,
  created_at   INTEGER NOT NULL,
  last_seen_at INTEGER NOT NULL
) STRICT;
CREATE INDEX sessions_user ON sessions(user_id);

CREATE TABLE groups (
  id         INTEGER PRIMARY KEY,
  name       TEXT NOT NULL,
  created_at INTEGER NOT NULL
) STRICT;

CREATE TABLE group_members (
  group_id INTEGER NOT NULL REFERENCES groups(id) ON DELETE CASCADE,
  user_id  INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
  PRIMARY KEY (group_id, user_id)
) STRICT;
CREATE INDEX group_members_user ON group_members(user_id);

CREATE TABLE invites (
  id         INTEGER PRIMARY KEY,
  token_hash BLOB NOT NULL UNIQUE,
  role       TEXT NOT NULL CHECK (role IN ('admin', 'viewer')),
  group_id   INTEGER REFERENCES groups(id) ON DELETE CASCADE,
  created_by TEXT NOT NULL,
  created_at INTEGER NOT NULL,
  expires_at INTEGER NOT NULL,
  used_at    INTEGER
) STRICT;

CREATE TABLE pairing_codes (
  id         INTEGER PRIMARY KEY,
  code_hash  BLOB NOT NULL UNIQUE,
  group_id   INTEGER NOT NULL REFERENCES groups(id) ON DELETE CASCADE,
  nickname   TEXT NOT NULL,
  created_by TEXT NOT NULL,
  created_at INTEGER NOT NULL,
  expires_at INTEGER NOT NULL,
  used_at    INTEGER
) STRICT;
CREATE INDEX pairing_codes_group ON pairing_codes(group_id);

CREATE TABLE devices (
  id             TEXT PRIMARY KEY,
  group_id       INTEGER NOT NULL REFERENCES groups(id) ON DELETE CASCADE,
  token_hash     BLOB NOT NULL UNIQUE,
  nickname       TEXT NOT NULL,
  device_name    TEXT NOT NULL,
  platform       TEXT NOT NULL,
  khoj_version   TEXT NOT NULL,
  created_at     INTEGER NOT NULL,
  last_report_at INTEGER
) STRICT;
CREATE INDEX devices_group ON devices(group_id);

-- One row per device and day, holding the blocked-page count.
CREATE TABLE days (
  device_id     TEXT NOT NULL REFERENCES devices(id) ON DELETE CASCADE,
  date          TEXT NOT NULL,
  blocked_count INTEGER NOT NULL,
  PRIMARY KEY (device_id, date)
) STRICT, WITHOUT ROWID;
CREATE INDEX days_date ON days(date);

-- Learning minutes per device, day and subject.
CREATE TABLE day_minutes (
  device_id TEXT NOT NULL,
  date      TEXT NOT NULL,
  subject   TEXT NOT NULL,
  minutes   INTEGER NOT NULL,
  PRIMARY KEY (device_id, date, subject),
  FOREIGN KEY (device_id, date) REFERENCES days(device_id, date) ON DELETE CASCADE
) STRICT, WITHOUT ROWID;

CREATE TABLE audit_log (
  id     INTEGER PRIMARY KEY,
  at     INTEGER NOT NULL,
  actor  TEXT NOT NULL,
  action TEXT NOT NULL,
  detail TEXT NOT NULL
) STRICT;
CREATE INDEX audit_log_at ON audit_log(at);
