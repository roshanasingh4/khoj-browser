-- Copyright (c) 2026 The Khoj Authors. All rights reserved.
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.
--
-- Class sessions and school time (docs/adr/0026-classroom-sessions.md).
-- Both are set by teachers for a group and hold nothing about students.
-- Site lists are site patterns ("example.com" or "*.example.com"), one per
-- line. Ended sessions are deleted 30 days after they end.

CREATE TABLE class_sessions (
  id             TEXT PRIMARY KEY,
  group_id       INTEGER NOT NULL REFERENCES groups(id) ON DELETE CASCADE,
  title          TEXT NOT NULL,
  sites          TEXT NOT NULL,
  learning_sites INTEGER NOT NULL CHECK (learning_sites IN (0, 1)),
  starts_at      INTEGER NOT NULL,
  ends_at        INTEGER NOT NULL,
  created_by     TEXT NOT NULL,
  ended_by       TEXT NOT NULL,
  CHECK (ends_at >= starts_at)
) STRICT;
CREATE INDEX class_sessions_group ON class_sessions(group_id, ends_at);
CREATE INDEX class_sessions_ends ON class_sessions(ends_at);

-- One weekly schedule per group. Periods are wall-clock minutes after
-- midnight in the schedule's zone.
CREATE TABLE school_times (
  group_id   INTEGER PRIMARY KEY REFERENCES groups(id) ON DELETE CASCADE,
  zone       TEXT NOT NULL,
  sites      TEXT NOT NULL,
  updated_by TEXT NOT NULL,
  updated_at INTEGER NOT NULL
) STRICT;

CREATE TABLE school_periods (
  group_id     INTEGER NOT NULL REFERENCES school_times(group_id) ON DELETE CASCADE,
  day          INTEGER NOT NULL CHECK (day BETWEEN 1 AND 7),
  start_minute INTEGER NOT NULL CHECK (start_minute BETWEEN 0 AND 1439),
  end_minute   INTEGER NOT NULL CHECK (end_minute BETWEEN 1 AND 1440),
  CHECK (end_minute > start_minute),
  PRIMARY KEY (group_id, day, start_minute)
) STRICT, WITHOUT ROWID;
