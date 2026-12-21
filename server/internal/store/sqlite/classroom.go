// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package sqlite

import (
	"context"
	"strings"
	"time"

	"github.com/roshanasingh4/khoj-browser/server/internal/store"
)

// Class sessions and school time (docs/adr/0026-classroom-sessions.md).

func joinSites(sites []string) string { return strings.Join(sites, "\n") }

func splitSites(s string) []string {
	if s == "" {
		return nil
	}
	return strings.Split(s, "\n")
}

const classSessionCols = `id, group_id, title, sites, learning_sites, starts_at, ends_at, created_by, ended_by`

func scanClassSession(r scanner) (store.ClassSession, error) {
	var c store.ClassSession
	var sites string
	var learning int
	var starts, ends int64
	if err := r.Scan(&c.ID, &c.GroupID, &c.Title, &sites, &learning, &starts, &ends, &c.CreatedBy, &c.EndedBy); err != nil {
		return c, notFound(err)
	}
	c.Sites = splitSites(sites)
	c.LearningSites = learning == 1
	c.StartsAt, c.EndsAt = fromUnix(starts), fromUnix(ends)
	return c, nil
}

// StartClassSession stores a session and ends the group's running one.
func (s *DB) StartClassSession(ctx context.Context, c store.ClassSession) error {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return err
	}
	defer tx.Rollback()
	start := unix(c.StartsAt)
	if _, err := tx.ExecContext(ctx, `UPDATE class_sessions SET ends_at = MAX(starts_at, ?), ended_by = ?
		WHERE group_id = ? AND ends_at > ?`, start, c.CreatedBy, c.GroupID, start); err != nil {
		return err
	}
	learning := 0
	if c.LearningSites {
		learning = 1
	}
	if _, err := tx.ExecContext(ctx, `INSERT INTO class_sessions(`+classSessionCols+`) VALUES (?, ?, ?, ?, ?, ?, ?, ?, '')`,
		c.ID, c.GroupID, c.Title, joinSites(c.Sites), learning, start, unix(c.EndsAt), c.CreatedBy); err != nil {
		if strings.Contains(err.Error(), "FOREIGN KEY") {
			return store.ErrNotFound
		}
		return err
	}
	return tx.Commit()
}

// EndClassSession ends a running session now.
func (s *DB) EndClassSession(ctx context.Context, groupID int64, id, by string, now time.Time) error {
	t := unix(now)
	return affected(s.db.ExecContext(ctx, `UPDATE class_sessions SET ends_at = MAX(starts_at, ?), ended_by = ?
		WHERE id = ? AND group_id = ? AND ends_at > ?`, t, by, id, groupID, t))
}

// CurrentClassSession returns the session running at now.
func (s *DB) CurrentClassSession(ctx context.Context, groupID int64, now time.Time) (store.ClassSession, error) {
	t := unix(now)
	return scanClassSession(s.db.QueryRowContext(ctx, `SELECT `+classSessionCols+` FROM class_sessions
		WHERE group_id = ? AND starts_at <= ? AND ends_at > ? ORDER BY starts_at DESC LIMIT 1`, groupID, t, t))
}

// ListClassSessions lists the group's recent sessions, newest first.
func (s *DB) ListClassSessions(ctx context.Context, groupID int64, since time.Time, limit int) ([]store.ClassSession, error) {
	rows, err := s.db.QueryContext(ctx, `SELECT `+classSessionCols+` FROM class_sessions
		WHERE group_id = ? AND ends_at >= ? ORDER BY starts_at DESC, id LIMIT ?`, groupID, unix(since), limit)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var out []store.ClassSession
	for rows.Next() {
		c, err := scanClassSession(rows)
		if err != nil {
			return nil, err
		}
		out = append(out, c)
	}
	return out, rows.Err()
}

// SchoolTime returns the group's weekly school time.
func (s *DB) SchoolTime(ctx context.Context, groupID int64) (store.SchoolTime, error) {
	st := store.SchoolTime{GroupID: groupID}
	var sites string
	var updated int64
	err := s.db.QueryRowContext(ctx, `SELECT zone, sites, updated_by, updated_at FROM school_times WHERE group_id = ?`,
		groupID).Scan(&st.Zone, &sites, &st.UpdatedBy, &updated)
	if err != nil {
		return st, notFound(err)
	}
	st.Sites = splitSites(sites)
	st.UpdatedAt = fromUnix(updated)
	rows, err := s.db.QueryContext(ctx, `SELECT day, start_minute, end_minute FROM school_periods
		WHERE group_id = ? ORDER BY day, start_minute`, groupID)
	if err != nil {
		return st, err
	}
	defer rows.Close()
	for rows.Next() {
		var p store.SchoolPeriod
		if err := rows.Scan(&p.Day, &p.Start, &p.End); err != nil {
			return st, err
		}
		st.Periods = append(st.Periods, p)
	}
	return st, rows.Err()
}

// SaveSchoolTime replaces the group's school time, or removes it when it
// has no periods.
func (s *DB) SaveSchoolTime(ctx context.Context, st store.SchoolTime) error {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return err
	}
	defer tx.Rollback()
	if _, err := tx.ExecContext(ctx, `DELETE FROM school_times WHERE group_id = ?`, st.GroupID); err != nil {
		return err
	}
	if len(st.Periods) > 0 {
		if _, err := tx.ExecContext(ctx, `INSERT INTO school_times(group_id, zone, sites, updated_by, updated_at)
			VALUES (?, ?, ?, ?, ?)`, st.GroupID, st.Zone, joinSites(st.Sites), st.UpdatedBy, unix(st.UpdatedAt)); err != nil {
			if strings.Contains(err.Error(), "FOREIGN KEY") {
				return store.ErrNotFound
			}
			return err
		}
		for _, p := range st.Periods {
			if _, err := tx.ExecContext(ctx, `INSERT INTO school_periods(group_id, day, start_minute, end_minute)
				VALUES (?, ?, ?, ?)`, st.GroupID, p.Day, p.Start, p.End); err != nil {
				if isUnique(err) {
					return store.ErrDuplicate
				}
				return err
			}
		}
	}
	return tx.Commit()
}
