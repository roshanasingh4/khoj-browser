// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Package store defines the storage interface of the dashboard server.
// SQLite (package store/sqlite) is the only implementation today; the
// interface keeps the rest of the server independent of it so another
// database can be added later.
package store

import (
	"context"
	"errors"
	"time"
)

// Errors returned by Store implementations.
var (
	ErrNotFound  = errors.New("not found")
	ErrDuplicate = errors.New("already exists")
	ErrLimit     = errors.New("limit reached")
)

// Role is a dashboard account role.
type Role string

// Roles.
const (
	RoleAdmin  Role = "admin"
	RoleViewer Role = "viewer"
)

// Valid reports whether r is a known role.
func (r Role) Valid() bool { return r == RoleAdmin || r == RoleViewer }

// Settings are the server-wide settings an admin can change.
type Settings struct {
	ServerName          string
	RetentionDays       int
	ReportIntervalHours int
}

// DefaultSettings are used until an admin changes them.
var DefaultSettings = Settings{ServerName: "Khoj dashboard", RetentionDays: 400, ReportIntervalHours: 6}

// User is a dashboard account (an admin, or a parent or teacher viewer).
type User struct {
	ID           int64
	Email        string
	PasswordHash string
	Role         Role
	CreatedAt    time.Time
}

// Session is a signed-in browser session.
type Session struct {
	UserID     int64
	CSRF       string
	CreatedAt  time.Time
	LastSeenAt time.Time
}

// Group is a class or a family.
type Group struct {
	ID          int64
	Name        string
	CreatedAt   time.Time
	DeviceCount int
	MemberCount int
}

// Device is a linked Khoj browser. Nickname is chosen by the admin when the
// pairing code is made; DeviceName is suggested by the browser.
type Device struct {
	ID           string
	GroupID      int64
	Nickname     string
	DeviceName   string
	Platform     string
	KhojVersion  string
	CreatedAt    time.Time
	LastReportAt time.Time // zero if the device has never reported
}

// PairingCode is an unused, unexpired pairing code. The code itself is not
// stored, only its hash.
type PairingCode struct {
	ID        int64
	GroupID   int64
	Nickname  string
	CreatedBy string
	CreatedAt time.Time
	ExpiresAt time.Time
}

// Invite is a pending invitation to create a dashboard account.
type Invite struct {
	ID        int64
	Role      Role
	GroupID   int64 // 0 if the invite adds the account to no group
	GroupName string
	CreatedBy string
	CreatedAt time.Time
	ExpiresAt time.Time
}

// Day is one day of totals reported by a device.
type Day struct {
	Date    string         // YYYY-MM-DD
	Minutes map[string]int // subject id -> minutes
	Blocked int
}

// SubjectTotal is the sum of minutes for one subject.
type SubjectTotal struct {
	Subject string
	Minutes int
}

// DailyTotal is one day's totals for a device or group.
type DailyTotal struct {
	Date    string
	Minutes map[string]int
	Total   int
	Blocked int
}

// ExportRow is one line of a group CSV export.
type ExportRow struct {
	Date     string
	Nickname string
	Subject  string // empty for a day with no learning minutes
	Minutes  int
	Blocked  int
}

// AuditEntry records an action taken on the dashboard.
type AuditEntry struct {
	ID     int64
	At     time.Time
	Actor  string // email of the account, or "" for a device or the system
	Action string
	Detail string
}

// Scope selects the data a report query covers: one device, or every device
// in a group.
type Scope struct {
	GroupID  int64
	DeviceID string
}

// Website request statuses.
const (
	RequestPending  = "pending"
	RequestApproved = "approved"
	RequestDenied   = "denied"
)

// Approval scopes of an approved request.
const (
	ScopeToday  = "today"
	ScopeAlways = "always"
)

// SiteRequestRetention is how long website requests are kept.
const SiteRequestRetention = 30 * 24 * time.Hour

// SiteRequest is a student's request to allow a website that a guardian's
// list blocks on their browser. It holds only the site's host name, the
// time it arrived and an optional note from the student.
type SiteRequest struct {
	ID        string
	DeviceID  string
	Nickname  string // the device's nickname, filled by list queries
	Host      string
	Note      string
	CreatedAt time.Time
	Status    string // RequestPending, RequestApproved or RequestDenied
	Scope     string // ScopeToday or ScopeAlways when approved, else ""
	DecidedBy string // email of the account that decided
	DecidedAt time.Time
}

// Class sessions and school time (docs/adr/0026-classroom-sessions.md).

// ClassSessionRetention is how long ended class sessions are kept.
const ClassSessionRetention = 30 * 24 * time.Hour

// ClassSession is a lesson a teacher started for a group: while it runs,
// the group's browsers open only its sites (and Khoj's learning sites if
// LearningSites is set).
type ClassSession struct {
	ID            string
	GroupID       int64
	Title         string
	Sites         []string // site patterns: "example.com" or "*.example.com"
	LearningSites bool
	StartsAt      time.Time
	EndsAt        time.Time // moved to the time it was ended early, if it was
	CreatedBy     string    // email of the account that started it
	EndedBy       string    // email of the account that ended it early, or ""
}

// SchoolPeriod is one weekly range of school time, in the schedule's zone.
type SchoolPeriod struct {
	Day   int // ISO weekday: 1 is Monday, 7 is Sunday
	Start int // minutes after midnight, 0 to 1439
	End   int // minutes after midnight, Start+1 to 1440
}

// SchoolTime is a group's weekly school time: during its periods, the
// group's browsers open only Khoj's learning sites and Sites.
type SchoolTime struct {
	GroupID   int64
	Zone      string // IANA time zone of the periods, such as "Asia/Kolkata"
	Sites     []string
	Periods   []SchoolPeriod
	UpdatedBy string
	UpdatedAt time.Time
}

// PurgeStats counts rows removed by Purge.
type PurgeStats struct {
	Days     int64
	Sessions int64
	Codes    int64
	Invites  int64
	Audit    int64
	Requests int64
	Classes  int64
}

// Store is the server's persistent storage.
type Store interface {
	Close() error
	Ping(ctx context.Context) error
	// Backup writes a consistent copy of the database to path, which must
	// not exist. Safe while the server is running.
	Backup(ctx context.Context, path string) error

	Settings(ctx context.Context) (Settings, error)
	SaveSettings(ctx context.Context, s Settings) error

	CountAdmins(ctx context.Context) (int, error)
	CreateUser(ctx context.Context, email, passwordHash string, role Role, now time.Time) (int64, error)
	UserByID(ctx context.Context, id int64) (User, error)
	UserByEmail(ctx context.Context, email string) (User, error)
	ListUsers(ctx context.Context) ([]User, error)
	SetPassword(ctx context.Context, userID int64, passwordHash string) error
	SetRole(ctx context.Context, userID int64, role Role) error
	DeleteUser(ctx context.Context, userID int64) error

	CreateSession(ctx context.Context, tokenHash []byte, userID int64, csrf string, now time.Time) error
	// SessionByHash returns the session and its user.
	SessionByHash(ctx context.Context, tokenHash []byte) (Session, User, error)
	TouchSession(ctx context.Context, tokenHash []byte, now time.Time) error
	DeleteSession(ctx context.Context, tokenHash []byte) error
	// DeleteUserSessions removes every session of userID except keep (which may be nil).
	DeleteUserSessions(ctx context.Context, userID int64, keep []byte) error

	CreateGroup(ctx context.Context, name string, now time.Time) (int64, error)
	Group(ctx context.Context, id int64) (Group, error)
	// ListGroups returns all groups if userID is 0, else the groups userID belongs to.
	ListGroups(ctx context.Context, userID int64) ([]Group, error)
	RenameGroup(ctx context.Context, id int64, name string) error
	DeleteGroup(ctx context.Context, id int64) error
	IsMember(ctx context.Context, groupID, userID int64) (bool, error)
	AddMember(ctx context.Context, groupID, userID int64) error
	RemoveMember(ctx context.Context, groupID, userID int64) error
	ListMembers(ctx context.Context, groupID int64) ([]User, error)

	CreateInvite(ctx context.Context, tokenHash []byte, role Role, groupID int64, createdBy string, now, expires time.Time) (int64, error)
	InviteByHash(ctx context.Context, tokenHash []byte, now time.Time) (Invite, error)
	// AcceptInvite marks the invite used and creates the account in one
	// transaction. ErrNotFound if the invite is unknown, used or expired;
	// ErrDuplicate if the email is taken.
	AcceptInvite(ctx context.Context, tokenHash []byte, email, passwordHash string, now time.Time) (User, error)
	ListInvites(ctx context.Context, now time.Time) ([]Invite, error)
	DeleteInvite(ctx context.Context, id int64) error

	CreatePairingCode(ctx context.Context, codeHash []byte, groupID int64, nickname, createdBy string, now, expires time.Time) (int64, error)
	ListPairingCodes(ctx context.Context, groupID int64, now time.Time) ([]PairingCode, error)
	// DeletePairingCode revokes an unused code in groupID.
	DeletePairingCode(ctx context.Context, groupID, id int64) error
	// Enroll consumes a valid pairing code and creates the device in one
	// transaction. ErrNotFound if the code is unknown, used or expired.
	// d.GroupID and d.Nickname are filled from the code.
	Enroll(ctx context.Context, codeHash, tokenHash []byte, d Device, now time.Time) (Device, error)

	DeviceByTokenHash(ctx context.Context, tokenHash []byte) (Device, error)
	Device(ctx context.Context, id string) (Device, error)
	ListDevices(ctx context.Context, groupID int64) ([]Device, error)
	RenameDevice(ctx context.Context, id, nickname string) error
	// DeleteDevice removes the device and all its data.
	DeleteDevice(ctx context.Context, id string) error
	// ReplaceDays stores each day, replacing what is held for that device and
	// date, and records the report time.
	ReplaceDays(ctx context.Context, deviceID string, days []Day, now time.Time) error

	SubjectTotals(ctx context.Context, s Scope, from, to string) ([]SubjectTotal, error)
	DailyTotals(ctx context.Context, s Scope, from, to string) ([]DailyTotal, error)
	// DeviceMinutes returns total minutes per device in a group.
	DeviceMinutes(ctx context.Context, groupID int64, from, to string) (map[string]int, error)
	ExportRows(ctx context.Context, groupID int64) ([]ExportRow, error)

	// CreateSiteRequest stores a pending request. If the device already has
	// a pending request for the same host, that request is returned with
	// the new note instead. ErrLimit if the device already has maxPending
	// pending requests.
	CreateSiteRequest(ctx context.Context, r SiteRequest, maxPending int) (SiteRequest, error)
	SiteRequest(ctx context.Context, id string) (SiteRequest, error)
	// DeviceSiteRequests returns the device's requests among ids.
	DeviceSiteRequests(ctx context.Context, deviceID string, ids []string) ([]SiteRequest, error)
	// ListSiteRequests returns requests in scope that arrived at or after
	// since, pending ones first and then newest first, at most limit.
	ListSiteRequests(ctx context.Context, s Scope, since time.Time, onlyPending bool, limit int) ([]SiteRequest, error)
	// DecideSiteRequest approves (with a scope) or denies a pending request.
	// ErrNotFound if the request is unknown or already decided.
	DecideSiteRequest(ctx context.Context, id, status, scope, by string, now time.Time) error

	// StartClassSession stores a new session for s.GroupID. A session of
	// the group that is still running ends at s.StartsAt.
	StartClassSession(ctx context.Context, s ClassSession) error
	// EndClassSession ends the group's running session id at now.
	// ErrNotFound if it is unknown, another group's or already over.
	EndClassSession(ctx context.Context, groupID int64, id, by string, now time.Time) error
	// CurrentClassSession returns the group's session running at now, or
	// ErrNotFound.
	CurrentClassSession(ctx context.Context, groupID int64, now time.Time) (ClassSession, error)
	// ListClassSessions returns the group's sessions that ended at or after
	// since, newest first, at most limit.
	ListClassSessions(ctx context.Context, groupID int64, since time.Time, limit int) ([]ClassSession, error)
	// SchoolTime returns the group's weekly school time, or ErrNotFound.
	SchoolTime(ctx context.Context, groupID int64) (SchoolTime, error)
	// SaveSchoolTime replaces the group's school time. With no periods it
	// removes it.
	SaveSchoolTime(ctx context.Context, st SchoolTime) error

	AddAudit(ctx context.Context, e AuditEntry) error
	// ListAudit returns up to limit entries older than beforeID (0 for newest).
	ListAudit(ctx context.Context, beforeID int64, limit int) ([]AuditEntry, error)

	// Purge deletes daily data older than retentionDays before today,
	// expired sessions, codes and invites, old audit entries, website
	// requests older than SiteRequestRetention, and class sessions that
	// ended more than ClassSessionRetention ago.
	Purge(ctx context.Context, now time.Time, retentionDays int, sessionIdle, sessionMax time.Duration) (PurgeStats, error)
}
