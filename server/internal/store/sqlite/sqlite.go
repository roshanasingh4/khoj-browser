// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Package sqlite implements store.Store on SQLite, using the pure-Go
// modernc.org/sqlite driver so the server builds without cgo.
package sqlite

import (
	"context"
	"database/sql"
	"embed"
	"errors"
	"fmt"
	"io/fs"
	"os"
	"sort"
	"strconv"
	"strings"
	"time"

	sqlitedrv "modernc.org/sqlite"
	sqlite3 "modernc.org/sqlite/lib"

	"github.com/roshanasingh4/khoj-browser/server/internal/store"
)

//go:embed migrations/*.sql
var migrationFS embed.FS

// DB is a SQLite-backed store.Store.
type DB struct {
	db *sql.DB
}

var _ store.Store = (*DB)(nil)

// Open opens (creating if needed) the database at path and applies any
// pending migrations.
func Open(ctx context.Context, path string) (*DB, error) {
	if strings.ContainsAny(path, "?#") {
		return nil, fmt.Errorf("database path %q must not contain '?' or '#'", path)
	}
	dsn := path + "?_pragma=foreign_keys(1)&_pragma=journal_mode(WAL)" +
		"&_pragma=busy_timeout(10000)&_pragma=synchronous(NORMAL)&_txlock=immediate"
	db, err := sql.Open("sqlite", dsn)
	if err != nil {
		return nil, err
	}
	db.SetMaxOpenConns(8)
	db.SetConnMaxIdleTime(5 * time.Minute)
	if err := db.PingContext(ctx); err != nil {
		db.Close()
		return nil, err
	}
	if path != ":memory:" {
		// The database holds account hashes and children's learning data;
		// keep it readable by the server's user only.
		_ = os.Chmod(path, 0o600)
	}
	s := &DB{db: db}
	if err := s.migrate(ctx); err != nil {
		db.Close()
		return nil, fmt.Errorf("migrate: %w", err)
	}
	return s, nil
}

func (s *DB) migrate(ctx context.Context) error {
	if _, err := s.db.ExecContext(ctx, `CREATE TABLE IF NOT EXISTS schema_migrations (
		version INTEGER PRIMARY KEY, applied_at INTEGER NOT NULL) STRICT`); err != nil {
		return err
	}
	entries, err := fs.ReadDir(migrationFS, "migrations")
	if err != nil {
		return err
	}
	sort.Slice(entries, func(i, j int) bool { return entries[i].Name() < entries[j].Name() })
	var current int
	if err := s.db.QueryRowContext(ctx, `SELECT COALESCE(MAX(version), 0) FROM schema_migrations`).Scan(&current); err != nil {
		return err
	}
	known := 0
	for _, e := range entries {
		num, _, ok := strings.Cut(e.Name(), "_")
		v, err := strconv.Atoi(num)
		if !ok || err != nil {
			return fmt.Errorf("bad migration name %q", e.Name())
		}
		known = v
		if v <= current {
			continue
		}
		body, err := migrationFS.ReadFile("migrations/" + e.Name())
		if err != nil {
			return err
		}
		tx, err := s.db.BeginTx(ctx, nil)
		if err != nil {
			return err
		}
		if _, err := tx.ExecContext(ctx, string(body)); err != nil {
			tx.Rollback()
			return fmt.Errorf("%s: %w", e.Name(), err)
		}
		if _, err := tx.ExecContext(ctx, `INSERT INTO schema_migrations(version, applied_at) VALUES (?, ?)`, v, time.Now().Unix()); err != nil {
			tx.Rollback()
			return err
		}
		if err := tx.Commit(); err != nil {
			return err
		}
	}
	if current > known {
		return fmt.Errorf("database schema version %d is newer than this server (%d); upgrade khoj-server", current, known)
	}
	return nil
}

// Close closes the database.
func (s *DB) Close() error { return s.db.Close() }

// Ping checks the database is reachable.
func (s *DB) Ping(ctx context.Context) error {
	var one int
	return s.db.QueryRowContext(ctx, `SELECT 1`).Scan(&one)
}

// Backup writes a consistent, compacted copy of the database to path.
func (s *DB) Backup(ctx context.Context, path string) error {
	if _, err := os.Stat(path); err == nil {
		return fmt.Errorf("%s already exists", path)
	}
	_, err := s.db.ExecContext(ctx, `VACUUM INTO ?`, path)
	return err
}

func unix(t time.Time) int64 { return t.Unix() }

func fromUnix(v int64) time.Time { return time.Unix(v, 0).UTC() }

func isUnique(err error) bool {
	var se *sqlitedrv.Error
	if errors.As(err, &se) {
		return se.Code() == sqlite3.SQLITE_CONSTRAINT_UNIQUE || se.Code() == sqlite3.SQLITE_CONSTRAINT_PRIMARYKEY
	}
	return false
}

func notFound(err error) error {
	if errors.Is(err, sql.ErrNoRows) {
		return store.ErrNotFound
	}
	return err
}

func affected(res sql.Result, err error) error {
	if err != nil {
		return err
	}
	n, err := res.RowsAffected()
	if err != nil {
		return err
	}
	if n == 0 {
		return store.ErrNotFound
	}
	return nil
}

// --- settings ---

// Settings returns the current settings, with defaults for unset keys.
func (s *DB) Settings(ctx context.Context) (store.Settings, error) {
	out := store.DefaultSettings
	rows, err := s.db.QueryContext(ctx, `SELECT key, value FROM settings`)
	if err != nil {
		return out, err
	}
	defer rows.Close()
	for rows.Next() {
		var k, v string
		if err := rows.Scan(&k, &v); err != nil {
			return out, err
		}
		switch k {
		case "server_name":
			out.ServerName = v
		case "retention_days":
			if n, err := strconv.Atoi(v); err == nil {
				out.RetentionDays = n
			}
		case "report_interval_hours":
			if n, err := strconv.Atoi(v); err == nil {
				out.ReportIntervalHours = n
			}
		}
	}
	return out, rows.Err()
}

// SaveSettings stores all settings.
func (s *DB) SaveSettings(ctx context.Context, st store.Settings) error {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return err
	}
	defer tx.Rollback()
	for k, v := range map[string]string{
		"server_name":           st.ServerName,
		"retention_days":        strconv.Itoa(st.RetentionDays),
		"report_interval_hours": strconv.Itoa(st.ReportIntervalHours),
	} {
		if _, err := tx.ExecContext(ctx, `INSERT INTO settings(key, value) VALUES (?, ?)
			ON CONFLICT(key) DO UPDATE SET value = excluded.value`, k, v); err != nil {
			return err
		}
	}
	return tx.Commit()
}

// --- users ---

const userCols = `id, email, password_hash, role, created_at`

type scanner interface{ Scan(...any) error }

func scanUser(r scanner) (store.User, error) {
	var u store.User
	var role string
	var created int64
	if err := r.Scan(&u.ID, &u.Email, &u.PasswordHash, &role, &created); err != nil {
		return u, notFound(err)
	}
	u.Role = store.Role(role)
	u.CreatedAt = fromUnix(created)
	return u, nil
}

// CountAdmins returns the number of admin accounts.
func (s *DB) CountAdmins(ctx context.Context) (int, error) {
	var n int
	err := s.db.QueryRowContext(ctx, `SELECT COUNT(*) FROM users WHERE role = 'admin'`).Scan(&n)
	return n, err
}

// CreateUser creates an account.
func (s *DB) CreateUser(ctx context.Context, email, hash string, role store.Role, now time.Time) (int64, error) {
	res, err := s.db.ExecContext(ctx, `INSERT INTO users(email, password_hash, role, created_at) VALUES (?, ?, ?, ?)`,
		email, hash, string(role), unix(now))
	if err != nil {
		if isUnique(err) {
			return 0, store.ErrDuplicate
		}
		return 0, err
	}
	return res.LastInsertId()
}

// UserByID looks up an account.
func (s *DB) UserByID(ctx context.Context, id int64) (store.User, error) {
	return scanUser(s.db.QueryRowContext(ctx, `SELECT `+userCols+` FROM users WHERE id = ?`, id))
}

// UserByEmail looks up an account, ignoring case.
func (s *DB) UserByEmail(ctx context.Context, email string) (store.User, error) {
	return scanUser(s.db.QueryRowContext(ctx, `SELECT `+userCols+` FROM users WHERE email = ?`, email))
}

// ListUsers lists every account.
func (s *DB) ListUsers(ctx context.Context) ([]store.User, error) {
	return s.queryUsers(ctx, `SELECT `+userCols+` FROM users ORDER BY role, email`)
}

func (s *DB) queryUsers(ctx context.Context, q string, args ...any) ([]store.User, error) {
	rows, err := s.db.QueryContext(ctx, q, args...)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var out []store.User
	for rows.Next() {
		u, err := scanUser(rows)
		if err != nil {
			return nil, err
		}
		out = append(out, u)
	}
	return out, rows.Err()
}

// SetPassword replaces an account's password hash.
func (s *DB) SetPassword(ctx context.Context, id int64, hash string) error {
	return affected(s.db.ExecContext(ctx, `UPDATE users SET password_hash = ? WHERE id = ?`, hash, id))
}

// SetRole changes an account's role.
func (s *DB) SetRole(ctx context.Context, id int64, role store.Role) error {
	return affected(s.db.ExecContext(ctx, `UPDATE users SET role = ? WHERE id = ?`, string(role), id))
}

// DeleteUser removes an account, its sessions and group memberships.
func (s *DB) DeleteUser(ctx context.Context, id int64) error {
	return affected(s.db.ExecContext(ctx, `DELETE FROM users WHERE id = ?`, id))
}

// --- sessions ---

// CreateSession stores a new session.
func (s *DB) CreateSession(ctx context.Context, h []byte, userID int64, csrf string, now time.Time) error {
	_, err := s.db.ExecContext(ctx, `INSERT INTO sessions(token_hash, user_id, csrf_token, created_at, last_seen_at)
		VALUES (?, ?, ?, ?, ?)`, h, userID, csrf, unix(now), unix(now))
	return err
}

// SessionByHash returns a session and its account.
func (s *DB) SessionByHash(ctx context.Context, h []byte) (store.Session, store.User, error) {
	var se store.Session
	var created, seen int64
	row := s.db.QueryRowContext(ctx, `SELECT s.user_id, s.csrf_token, s.created_at, s.last_seen_at,
		u.id, u.email, u.password_hash, u.role, u.created_at
		FROM sessions s JOIN users u ON u.id = s.user_id WHERE s.token_hash = ?`, h)
	var u store.User
	var role string
	var ucreated int64
	if err := row.Scan(&se.UserID, &se.CSRF, &created, &seen, &u.ID, &u.Email, &u.PasswordHash, &role, &ucreated); err != nil {
		return se, u, notFound(err)
	}
	se.CreatedAt, se.LastSeenAt = fromUnix(created), fromUnix(seen)
	u.Role, u.CreatedAt = store.Role(role), fromUnix(ucreated)
	return se, u, nil
}

// TouchSession records activity on a session.
func (s *DB) TouchSession(ctx context.Context, h []byte, now time.Time) error {
	_, err := s.db.ExecContext(ctx, `UPDATE sessions SET last_seen_at = ? WHERE token_hash = ?`, unix(now), h)
	return err
}

// DeleteSession ends a session.
func (s *DB) DeleteSession(ctx context.Context, h []byte) error {
	_, err := s.db.ExecContext(ctx, `DELETE FROM sessions WHERE token_hash = ?`, h)
	return err
}

// DeleteUserSessions ends every session of an account except keep.
func (s *DB) DeleteUserSessions(ctx context.Context, userID int64, keep []byte) error {
	if keep == nil {
		keep = []byte{}
	}
	_, err := s.db.ExecContext(ctx, `DELETE FROM sessions WHERE user_id = ? AND token_hash != ?`, userID, keep)
	return err
}

// --- groups ---

// CreateGroup creates a group.
func (s *DB) CreateGroup(ctx context.Context, name string, now time.Time) (int64, error) {
	res, err := s.db.ExecContext(ctx, `INSERT INTO groups(name, created_at) VALUES (?, ?)`, name, unix(now))
	if err != nil {
		return 0, err
	}
	return res.LastInsertId()
}

const groupSelect = `SELECT g.id, g.name, g.created_at,
	(SELECT COUNT(*) FROM devices d WHERE d.group_id = g.id),
	(SELECT COUNT(*) FROM group_members m WHERE m.group_id = g.id)
	FROM groups g`

func scanGroup(r scanner) (store.Group, error) {
	var g store.Group
	var created int64
	if err := r.Scan(&g.ID, &g.Name, &created, &g.DeviceCount, &g.MemberCount); err != nil {
		return g, notFound(err)
	}
	g.CreatedAt = fromUnix(created)
	return g, nil
}

// Group returns one group.
func (s *DB) Group(ctx context.Context, id int64) (store.Group, error) {
	return scanGroup(s.db.QueryRowContext(ctx, groupSelect+` WHERE g.id = ?`, id))
}

// ListGroups lists all groups (userID 0) or one account's groups.
func (s *DB) ListGroups(ctx context.Context, userID int64) ([]store.Group, error) {
	q, args := groupSelect, []any{}
	if userID != 0 {
		q += ` WHERE g.id IN (SELECT group_id FROM group_members WHERE user_id = ?)`
		args = append(args, userID)
	}
	rows, err := s.db.QueryContext(ctx, q+` ORDER BY g.name COLLATE NOCASE, g.id`, args...)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var out []store.Group
	for rows.Next() {
		g, err := scanGroup(rows)
		if err != nil {
			return nil, err
		}
		out = append(out, g)
	}
	return out, rows.Err()
}

// RenameGroup renames a group.
func (s *DB) RenameGroup(ctx context.Context, id int64, name string) error {
	return affected(s.db.ExecContext(ctx, `UPDATE groups SET name = ? WHERE id = ?`, name, id))
}

// DeleteGroup deletes a group with its devices, data, codes and memberships.
func (s *DB) DeleteGroup(ctx context.Context, id int64) error {
	return affected(s.db.ExecContext(ctx, `DELETE FROM groups WHERE id = ?`, id))
}

// IsMember reports whether userID belongs to groupID.
func (s *DB) IsMember(ctx context.Context, groupID, userID int64) (bool, error) {
	var one int
	err := s.db.QueryRowContext(ctx, `SELECT 1 FROM group_members WHERE group_id = ? AND user_id = ?`, groupID, userID).Scan(&one)
	if errors.Is(err, sql.ErrNoRows) {
		return false, nil
	}
	return err == nil, err
}

// AddMember adds an account to a group. Adding twice is not an error.
func (s *DB) AddMember(ctx context.Context, groupID, userID int64) error {
	_, err := s.db.ExecContext(ctx, `INSERT INTO group_members(group_id, user_id) VALUES (?, ?) ON CONFLICT DO NOTHING`, groupID, userID)
	return err
}

// RemoveMember removes an account from a group.
func (s *DB) RemoveMember(ctx context.Context, groupID, userID int64) error {
	return affected(s.db.ExecContext(ctx, `DELETE FROM group_members WHERE group_id = ? AND user_id = ?`, groupID, userID))
}

// ListMembers lists a group's accounts.
func (s *DB) ListMembers(ctx context.Context, groupID int64) ([]store.User, error) {
	return s.queryUsers(ctx, `SELECT u.id, u.email, u.password_hash, u.role, u.created_at FROM users u
		JOIN group_members m ON m.user_id = u.id WHERE m.group_id = ? ORDER BY u.email`, groupID)
}

// --- invites ---

// CreateInvite stores a new invite.
func (s *DB) CreateInvite(ctx context.Context, h []byte, role store.Role, groupID int64, by string, now, exp time.Time) (int64, error) {
	var g any
	if groupID != 0 {
		g = groupID
	}
	res, err := s.db.ExecContext(ctx, `INSERT INTO invites(token_hash, role, group_id, created_by, created_at, expires_at)
		VALUES (?, ?, ?, ?, ?, ?)`, h, string(role), g, by, unix(now), unix(exp))
	if err != nil {
		return 0, err
	}
	return res.LastInsertId()
}

const inviteSelect = `SELECT i.id, i.role, COALESCE(i.group_id, 0), COALESCE(g.name, ''), i.created_by, i.created_at, i.expires_at
	FROM invites i LEFT JOIN groups g ON g.id = i.group_id`

func scanInvite(r scanner) (store.Invite, error) {
	var in store.Invite
	var role string
	var created, exp int64
	if err := r.Scan(&in.ID, &role, &in.GroupID, &in.GroupName, &in.CreatedBy, &created, &exp); err != nil {
		return in, notFound(err)
	}
	in.Role, in.CreatedAt, in.ExpiresAt = store.Role(role), fromUnix(created), fromUnix(exp)
	return in, nil
}

// InviteByHash returns a usable invite.
func (s *DB) InviteByHash(ctx context.Context, h []byte, now time.Time) (store.Invite, error) {
	return scanInvite(s.db.QueryRowContext(ctx, inviteSelect+` WHERE i.token_hash = ? AND i.used_at IS NULL AND i.expires_at > ?`, h, unix(now)))
}

// AcceptInvite consumes an invite and creates the account.
func (s *DB) AcceptInvite(ctx context.Context, h []byte, email, hash string, now time.Time) (store.User, error) {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return store.User{}, err
	}
	defer tx.Rollback()
	var role string
	var groupID sql.NullInt64
	err = tx.QueryRowContext(ctx, `UPDATE invites SET used_at = ? WHERE token_hash = ? AND used_at IS NULL AND expires_at > ?
		RETURNING role, group_id`, unix(now), h, unix(now)).Scan(&role, &groupID)
	if err != nil {
		return store.User{}, notFound(err)
	}
	res, err := tx.ExecContext(ctx, `INSERT INTO users(email, password_hash, role, created_at) VALUES (?, ?, ?, ?)`,
		email, hash, role, unix(now))
	if err != nil {
		if isUnique(err) {
			return store.User{}, store.ErrDuplicate
		}
		return store.User{}, err
	}
	id, err := res.LastInsertId()
	if err != nil {
		return store.User{}, err
	}
	if groupID.Valid {
		if _, err := tx.ExecContext(ctx, `INSERT INTO group_members(group_id, user_id) VALUES (?, ?)`, groupID.Int64, id); err != nil {
			return store.User{}, err
		}
	}
	if err := tx.Commit(); err != nil {
		return store.User{}, err
	}
	return store.User{ID: id, Email: email, PasswordHash: hash, Role: store.Role(role), CreatedAt: fromUnix(unix(now))}, nil
}

// ListInvites lists pending invites.
func (s *DB) ListInvites(ctx context.Context, now time.Time) ([]store.Invite, error) {
	rows, err := s.db.QueryContext(ctx, inviteSelect+` WHERE i.used_at IS NULL AND i.expires_at > ? ORDER BY i.created_at DESC`, unix(now))
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var out []store.Invite
	for rows.Next() {
		in, err := scanInvite(rows)
		if err != nil {
			return nil, err
		}
		out = append(out, in)
	}
	return out, rows.Err()
}

// DeleteInvite revokes an invite.
func (s *DB) DeleteInvite(ctx context.Context, id int64) error {
	return affected(s.db.ExecContext(ctx, `DELETE FROM invites WHERE id = ? AND used_at IS NULL`, id))
}

// --- pairing codes and devices ---

// CreatePairingCode stores a pairing code hash.
func (s *DB) CreatePairingCode(ctx context.Context, h []byte, groupID int64, nickname, by string, now, exp time.Time) (int64, error) {
	res, err := s.db.ExecContext(ctx, `INSERT INTO pairing_codes(code_hash, group_id, nickname, created_by, created_at, expires_at)
		VALUES (?, ?, ?, ?, ?, ?)`, h, groupID, nickname, by, unix(now), unix(exp))
	if err != nil {
		if isUnique(err) {
			return 0, store.ErrDuplicate
		}
		return 0, err
	}
	return res.LastInsertId()
}

// ListPairingCodes lists a group's usable codes.
func (s *DB) ListPairingCodes(ctx context.Context, groupID int64, now time.Time) ([]store.PairingCode, error) {
	rows, err := s.db.QueryContext(ctx, `SELECT id, group_id, nickname, created_by, created_at, expires_at FROM pairing_codes
		WHERE group_id = ? AND used_at IS NULL AND expires_at > ? ORDER BY created_at DESC`, groupID, unix(now))
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var out []store.PairingCode
	for rows.Next() {
		var c store.PairingCode
		var created, exp int64
		if err := rows.Scan(&c.ID, &c.GroupID, &c.Nickname, &c.CreatedBy, &created, &exp); err != nil {
			return nil, err
		}
		c.CreatedAt, c.ExpiresAt = fromUnix(created), fromUnix(exp)
		out = append(out, c)
	}
	return out, rows.Err()
}

// DeletePairingCode revokes an unused code.
func (s *DB) DeletePairingCode(ctx context.Context, groupID, id int64) error {
	return affected(s.db.ExecContext(ctx, `DELETE FROM pairing_codes WHERE id = ? AND group_id = ? AND used_at IS NULL`, id, groupID))
}

// Enroll consumes a pairing code and creates a device.
func (s *DB) Enroll(ctx context.Context, codeHash, tokenHash []byte, d store.Device, now time.Time) (store.Device, error) {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return d, err
	}
	defer tx.Rollback()
	err = tx.QueryRowContext(ctx, `UPDATE pairing_codes SET used_at = ? WHERE code_hash = ? AND used_at IS NULL AND expires_at > ?
		RETURNING group_id, nickname`, unix(now), codeHash, unix(now)).Scan(&d.GroupID, &d.Nickname)
	if err != nil {
		return d, notFound(err)
	}
	d.CreatedAt = fromUnix(unix(now))
	if _, err := tx.ExecContext(ctx, `INSERT INTO devices(id, group_id, token_hash, nickname, device_name, platform, khoj_version, created_at)
		VALUES (?, ?, ?, ?, ?, ?, ?, ?)`, d.ID, d.GroupID, tokenHash, d.Nickname, d.DeviceName, d.Platform, d.KhojVersion, unix(now)); err != nil {
		return d, err
	}
	return d, tx.Commit()
}

const deviceSelect = `SELECT id, group_id, nickname, device_name, platform, khoj_version, created_at, COALESCE(last_report_at, 0) FROM devices`

func scanDevice(r scanner) (store.Device, error) {
	var d store.Device
	var created, last int64
	if err := r.Scan(&d.ID, &d.GroupID, &d.Nickname, &d.DeviceName, &d.Platform, &d.KhojVersion, &created, &last); err != nil {
		return d, notFound(err)
	}
	d.CreatedAt = fromUnix(created)
	if last != 0 {
		d.LastReportAt = fromUnix(last)
	}
	return d, nil
}

// DeviceByTokenHash looks a device up by its token hash.
func (s *DB) DeviceByTokenHash(ctx context.Context, h []byte) (store.Device, error) {
	return scanDevice(s.db.QueryRowContext(ctx, deviceSelect+` WHERE token_hash = ?`, h))
}

// Device looks a device up by id.
func (s *DB) Device(ctx context.Context, id string) (store.Device, error) {
	return scanDevice(s.db.QueryRowContext(ctx, deviceSelect+` WHERE id = ?`, id))
}

// ListDevices lists a group's devices.
func (s *DB) ListDevices(ctx context.Context, groupID int64) ([]store.Device, error) {
	rows, err := s.db.QueryContext(ctx, deviceSelect+` WHERE group_id = ? ORDER BY nickname COLLATE NOCASE, id`, groupID)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var out []store.Device
	for rows.Next() {
		d, err := scanDevice(rows)
		if err != nil {
			return nil, err
		}
		out = append(out, d)
	}
	return out, rows.Err()
}

// RenameDevice changes a device's nickname.
func (s *DB) RenameDevice(ctx context.Context, id, nickname string) error {
	return affected(s.db.ExecContext(ctx, `UPDATE devices SET nickname = ? WHERE id = ?`, nickname, id))
}

// DeleteDevice removes a device and, by cascade, all its data.
func (s *DB) DeleteDevice(ctx context.Context, id string) error {
	return affected(s.db.ExecContext(ctx, `DELETE FROM devices WHERE id = ?`, id))
}

// ReplaceDays stores reported days, replacing earlier reports for the same dates.
func (s *DB) ReplaceDays(ctx context.Context, deviceID string, days []store.Day, now time.Time) error {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return err
	}
	defer tx.Rollback()
	if err := affected(tx.ExecContext(ctx, `UPDATE devices SET last_report_at = ? WHERE id = ?`, unix(now), deviceID)); err != nil {
		return err
	}
	for _, d := range days {
		if _, err := tx.ExecContext(ctx, `DELETE FROM days WHERE device_id = ? AND date = ?`, deviceID, d.Date); err != nil {
			return err
		}
		if _, err := tx.ExecContext(ctx, `INSERT INTO days(device_id, date, blocked_count) VALUES (?, ?, ?)`, deviceID, d.Date, d.Blocked); err != nil {
			return err
		}
		for subj, min := range d.Minutes {
			if min == 0 {
				continue
			}
			if _, err := tx.ExecContext(ctx, `INSERT INTO day_minutes(device_id, date, subject, minutes) VALUES (?, ?, ?, ?)`,
				deviceID, d.Date, subj, min); err != nil {
				return err
			}
		}
	}
	return tx.Commit()
}

func scopeWhere(sc store.Scope, alias string) (string, any) {
	if sc.DeviceID != "" {
		return alias + `.device_id = ?`, sc.DeviceID
	}
	return alias + `.device_id IN (SELECT id FROM devices WHERE group_id = ?)`, sc.GroupID
}

// SubjectTotals sums minutes per subject between from and to inclusive.
func (s *DB) SubjectTotals(ctx context.Context, sc store.Scope, from, to string) ([]store.SubjectTotal, error) {
	w, arg := scopeWhere(sc, "m")
	rows, err := s.db.QueryContext(ctx, `SELECT m.subject, SUM(m.minutes) FROM day_minutes m
		WHERE `+w+` AND m.date BETWEEN ? AND ? GROUP BY m.subject`, arg, from, to)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var out []store.SubjectTotal
	for rows.Next() {
		var t store.SubjectTotal
		if err := rows.Scan(&t.Subject, &t.Minutes); err != nil {
			return nil, err
		}
		out = append(out, t)
	}
	return out, rows.Err()
}

// DailyTotals returns per-day totals between from and to inclusive, newest first.
func (s *DB) DailyTotals(ctx context.Context, sc store.Scope, from, to string) ([]store.DailyTotal, error) {
	byDate := map[string]*store.DailyTotal{}
	w, arg := scopeWhere(sc, "d")
	rows, err := s.db.QueryContext(ctx, `SELECT d.date, SUM(d.blocked_count) FROM days d
		WHERE `+w+` AND d.date BETWEEN ? AND ? GROUP BY d.date`, arg, from, to)
	if err != nil {
		return nil, err
	}
	for rows.Next() {
		var dt store.DailyTotal
		if err := rows.Scan(&dt.Date, &dt.Blocked); err != nil {
			rows.Close()
			return nil, err
		}
		dt.Minutes = map[string]int{}
		byDate[dt.Date] = &dt
	}
	rows.Close()
	if err := rows.Err(); err != nil {
		return nil, err
	}
	w, arg = scopeWhere(sc, "m")
	rows, err = s.db.QueryContext(ctx, `SELECT m.date, m.subject, SUM(m.minutes) FROM day_minutes m
		WHERE `+w+` AND m.date BETWEEN ? AND ? GROUP BY m.date, m.subject`, arg, from, to)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	for rows.Next() {
		var date, subj string
		var min int
		if err := rows.Scan(&date, &subj, &min); err != nil {
			return nil, err
		}
		if dt := byDate[date]; dt != nil {
			dt.Minutes[subj] += min
			dt.Total += min
		}
	}
	if err := rows.Err(); err != nil {
		return nil, err
	}
	out := make([]store.DailyTotal, 0, len(byDate))
	for _, dt := range byDate {
		out = append(out, *dt)
	}
	sort.Slice(out, func(i, j int) bool { return out[i].Date > out[j].Date })
	return out, nil
}

// DeviceMinutes sums minutes per device in a group.
func (s *DB) DeviceMinutes(ctx context.Context, groupID int64, from, to string) (map[string]int, error) {
	rows, err := s.db.QueryContext(ctx, `SELECT m.device_id, SUM(m.minutes) FROM day_minutes m
		JOIN devices d ON d.id = m.device_id WHERE d.group_id = ? AND m.date BETWEEN ? AND ? GROUP BY m.device_id`, groupID, from, to)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	out := map[string]int{}
	for rows.Next() {
		var id string
		var min int
		if err := rows.Scan(&id, &min); err != nil {
			return nil, err
		}
		out[id] = min
	}
	return out, rows.Err()
}

// ExportRows returns a group's data for CSV export.
func (s *DB) ExportRows(ctx context.Context, groupID int64) ([]store.ExportRow, error) {
	rows, err := s.db.QueryContext(ctx, `SELECT d.date, v.nickname, COALESCE(m.subject, ''), COALESCE(m.minutes, 0), d.blocked_count
		FROM days d JOIN devices v ON v.id = d.device_id
		LEFT JOIN day_minutes m ON m.device_id = d.device_id AND m.date = d.date
		WHERE v.group_id = ? ORDER BY d.date, v.nickname COLLATE NOCASE, v.id, m.subject`, groupID)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var out []store.ExportRow
	for rows.Next() {
		var r store.ExportRow
		if err := rows.Scan(&r.Date, &r.Nickname, &r.Subject, &r.Minutes, &r.Blocked); err != nil {
			return nil, err
		}
		out = append(out, r)
	}
	return out, rows.Err()
}

// --- audit and retention ---

// AddAudit appends an audit log entry.
func (s *DB) AddAudit(ctx context.Context, e store.AuditEntry) error {
	_, err := s.db.ExecContext(ctx, `INSERT INTO audit_log(at, actor, action, detail) VALUES (?, ?, ?, ?)`,
		unix(e.At), e.Actor, e.Action, e.Detail)
	return err
}

// ListAudit lists audit entries, newest first.
func (s *DB) ListAudit(ctx context.Context, beforeID int64, limit int) ([]store.AuditEntry, error) {
	if beforeID <= 0 {
		beforeID = 1<<63 - 1
	}
	rows, err := s.db.QueryContext(ctx, `SELECT id, at, actor, action, detail FROM audit_log WHERE id < ? ORDER BY id DESC LIMIT ?`, beforeID, limit)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var out []store.AuditEntry
	for rows.Next() {
		var e store.AuditEntry
		var at int64
		if err := rows.Scan(&e.ID, &at, &e.Actor, &e.Action, &e.Detail); err != nil {
			return nil, err
		}
		e.At = fromUnix(at)
		out = append(out, e)
	}
	return out, rows.Err()
}

// --- website requests ---

const siteRequestSelect = `SELECT r.id, r.device_id, d.nickname, r.host, r.note, r.created_at, r.status, r.scope,
	r.decided_by, COALESCE(r.decided_at, 0) FROM site_requests r JOIN devices d ON d.id = r.device_id`

func scanSiteRequest(r scanner) (store.SiteRequest, error) {
	var q store.SiteRequest
	var created, decided int64
	if err := r.Scan(&q.ID, &q.DeviceID, &q.Nickname, &q.Host, &q.Note, &created, &q.Status, &q.Scope, &q.DecidedBy, &decided); err != nil {
		return q, notFound(err)
	}
	q.CreatedAt = fromUnix(created)
	if decided != 0 {
		q.DecidedAt = fromUnix(decided)
	}
	return q, nil
}

func (s *DB) querySiteRequests(ctx context.Context, q string, args ...any) ([]store.SiteRequest, error) {
	rows, err := s.db.QueryContext(ctx, q, args...)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var out []store.SiteRequest
	for rows.Next() {
		r, err := scanSiteRequest(rows)
		if err != nil {
			return nil, err
		}
		out = append(out, r)
	}
	return out, rows.Err()
}

// CreateSiteRequest stores a pending request, or refreshes the device's
// pending request for the same host.
func (s *DB) CreateSiteRequest(ctx context.Context, r store.SiteRequest, maxPending int) (store.SiteRequest, error) {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return r, err
	}
	defer tx.Rollback()
	var existing string
	err = tx.QueryRowContext(ctx, `SELECT id FROM site_requests WHERE device_id = ? AND host = ? AND status = 'pending'`,
		r.DeviceID, r.Host).Scan(&existing)
	switch {
	case err == nil:
		if _, err := tx.ExecContext(ctx, `UPDATE site_requests SET note = ?, created_at = ? WHERE id = ?`,
			r.Note, unix(r.CreatedAt), existing); err != nil {
			return r, err
		}
		r.ID = existing
	case errors.Is(err, sql.ErrNoRows):
		var pending int
		if err := tx.QueryRowContext(ctx, `SELECT COUNT(*) FROM site_requests WHERE device_id = ? AND status = 'pending'`,
			r.DeviceID).Scan(&pending); err != nil {
			return r, err
		}
		if pending >= maxPending {
			return r, store.ErrLimit
		}
		if _, err := tx.ExecContext(ctx, `INSERT INTO site_requests(id, device_id, host, note, created_at, status, scope, decided_by)
			VALUES (?, ?, ?, ?, ?, 'pending', '', '')`, r.ID, r.DeviceID, r.Host, r.Note, unix(r.CreatedAt)); err != nil {
			if strings.Contains(err.Error(), "FOREIGN KEY") {
				return r, store.ErrNotFound
			}
			return r, err
		}
	default:
		return r, err
	}
	r.Status, r.Scope = store.RequestPending, ""
	r.CreatedAt = fromUnix(unix(r.CreatedAt))
	return r, tx.Commit()
}

// SiteRequest looks a request up by id.
func (s *DB) SiteRequest(ctx context.Context, id string) (store.SiteRequest, error) {
	return scanSiteRequest(s.db.QueryRowContext(ctx, siteRequestSelect+` WHERE r.id = ?`, id))
}

// DeviceSiteRequests returns the device's requests among ids.
func (s *DB) DeviceSiteRequests(ctx context.Context, deviceID string, ids []string) ([]store.SiteRequest, error) {
	if len(ids) == 0 {
		return nil, nil
	}
	args := []any{deviceID}
	for _, id := range ids {
		args = append(args, id)
	}
	marks := strings.TrimSuffix(strings.Repeat("?,", len(ids)), ",")
	return s.querySiteRequests(ctx, siteRequestSelect+` WHERE r.device_id = ? AND r.id IN (`+marks+`)`, args...)
}

// ListSiteRequests lists requests in a group or for a device.
func (s *DB) ListSiteRequests(ctx context.Context, sc store.Scope, since time.Time, onlyPending bool, limit int) ([]store.SiteRequest, error) {
	w, arg := scopeWhere(sc, "r")
	q := siteRequestSelect + ` WHERE ` + w + ` AND r.created_at >= ?`
	if onlyPending {
		q += ` AND r.status = 'pending'`
	}
	q += ` ORDER BY r.status = 'pending' DESC, r.created_at DESC, r.id LIMIT ?`
	return s.querySiteRequests(ctx, q, arg, unix(since), limit)
}

// DecideSiteRequest records a decision on a pending request.
func (s *DB) DecideSiteRequest(ctx context.Context, id, status, scope, by string, now time.Time) error {
	if status != store.RequestApproved && status != store.RequestDenied {
		return fmt.Errorf("bad status %q", status)
	}
	if status == store.RequestApproved && scope != store.ScopeToday && scope != store.ScopeAlways {
		return fmt.Errorf("bad scope %q", scope)
	}
	if status == store.RequestDenied {
		scope = ""
	}
	return affected(s.db.ExecContext(ctx, `UPDATE site_requests SET status = ?, scope = ?, decided_by = ?, decided_at = ?
		WHERE id = ? AND status = 'pending'`, status, scope, by, unix(now), id))
}

// Purge deletes expired and out-of-retention data.
func (s *DB) Purge(ctx context.Context, now time.Time, retentionDays int, idle, maxAge time.Duration) (store.PurgeStats, error) {
	var st store.PurgeStats
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return st, err
	}
	defer tx.Rollback()
	cutoffDate := now.UTC().AddDate(0, 0, -retentionDays).Format(time.DateOnly)
	cutoffTime := now.AddDate(0, 0, -retentionDays)
	steps := []struct {
		n    *int64
		q    string
		args []any
	}{
		{&st.Days, `DELETE FROM days WHERE date < ?`, []any{cutoffDate}},
		{&st.Sessions, `DELETE FROM sessions WHERE last_seen_at < ? OR created_at < ?`, []any{unix(now.Add(-idle)), unix(now.Add(-maxAge))}},
		{&st.Codes, `DELETE FROM pairing_codes WHERE used_at IS NOT NULL OR expires_at <= ?`, []any{unix(now)}},
		{&st.Invites, `DELETE FROM invites WHERE used_at IS NOT NULL OR expires_at <= ?`, []any{unix(now)}},
		{&st.Audit, `DELETE FROM audit_log WHERE at < ?`, []any{unix(cutoffTime)}},
		{&st.Requests, `DELETE FROM site_requests WHERE created_at < ?`, []any{unix(now.Add(-store.SiteRequestRetention))}},
		{&st.Classes, `DELETE FROM class_sessions WHERE ends_at < ?`, []any{unix(now.Add(-store.ClassSessionRetention))}},
	}
	for _, step := range steps {
		res, err := tx.ExecContext(ctx, step.q, step.args...)
		if err != nil {
			return st, err
		}
		if *step.n, err = res.RowsAffected(); err != nil {
			return st, err
		}
	}
	return st, tx.Commit()
}
