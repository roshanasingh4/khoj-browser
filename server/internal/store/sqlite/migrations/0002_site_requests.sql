-- Copyright (c) 2026 The Khoj Authors. All rights reserved.
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.
--
-- Website approval requests (docs/adr/0018-website-approval-requests.md).
-- A request holds only the blocked site's host name, the time it arrived
-- and an optional short note from the student. Requests are deleted 30 days
-- after they arrive.

CREATE TABLE site_requests (
  id         TEXT PRIMARY KEY,
  device_id  TEXT NOT NULL REFERENCES devices(id) ON DELETE CASCADE,
  host       TEXT NOT NULL,
  note       TEXT NOT NULL,
  created_at INTEGER NOT NULL,
  status     TEXT NOT NULL CHECK (status IN ('pending', 'approved', 'denied')),
  scope      TEXT NOT NULL CHECK (scope IN ('', 'today', 'always')),
  decided_by TEXT NOT NULL,
  decided_at INTEGER
) STRICT;
CREATE INDEX site_requests_device ON site_requests(device_id, created_at);
CREATE INDEX site_requests_created ON site_requests(created_at);
