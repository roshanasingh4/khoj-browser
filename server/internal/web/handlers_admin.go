// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package web

import (
	"errors"
	"fmt"
	"net/http"
	"strconv"
	"time"

	"github.com/roshanasingh4/khoj-browser/server/internal/auth"
	"github.com/roshanasingh4/khoj-browser/server/internal/store"
)

// Setting bounds.
const (
	MinRetentionDays = 30
	MaxRetentionDays = 3650
	MinReportHours   = 1
	MaxReportHours   = 24
)

// --- users and invites ---

type usersData struct {
	Users     []store.User
	Invites   []store.Invite
	Groups    []store.Group
	NewLink   string
	NewRole   store.Role
	NewGroup  string
	NewExpiry time.Time
}

func (w *Web) usersPage(rw http.ResponseWriter, r *http.Request, st *reqState) {
	w.renderUsers(rw, r, usersData{}, http.StatusOK, "")
}

func (w *Web) renderUsers(rw http.ResponseWriter, r *http.Request, d usersData, status int, errKey string) {
	ctx := r.Context()
	var err error
	if d.Users, err = w.st.ListUsers(ctx); err != nil {
		w.internal(rw, r, "users", err)
		return
	}
	if d.Invites, err = w.st.ListInvites(ctx, w.Now()); err != nil {
		w.internal(rw, r, "invites", err)
		return
	}
	if d.Groups, err = w.st.ListGroups(ctx, 0); err != nil {
		w.internal(rw, r, "groups", err)
		return
	}
	w.render(rw, r, status, "users", &Page{Title: "users.title", Nav: "users", Error: errKey, Data: d})
}

func (w *Web) inviteCreate(rw http.ResponseWriter, r *http.Request, st *reqState) {
	role := store.Role(r.PostFormValue("role"))
	if !role.Valid() {
		w.renderUsers(rw, r, usersData{}, http.StatusBadRequest, "err.role")
		return
	}
	var groupID int64
	groupName := ""
	if v := r.PostFormValue("group"); v != "" && v != "0" {
		id, err := strconv.ParseInt(v, 10, 64)
		if err != nil {
			w.renderUsers(rw, r, usersData{}, http.StatusBadRequest, "err.group")
			return
		}
		g, err := w.st.Group(r.Context(), id)
		if err != nil {
			w.renderUsers(rw, r, usersData{}, http.StatusBadRequest, "err.group")
			return
		}
		groupID, groupName = g.ID, g.Name
	}
	tok := auth.NewToken()
	now := w.Now()
	exp := now.Add(InviteTTL)
	if _, err := w.st.CreateInvite(r.Context(), auth.HashToken(tok), role, groupID, st.user.Email, now, exp); err != nil {
		w.internal(rw, r, "create invite", err)
		return
	}
	w.audit(r, "invite.create", fmt.Sprintf("%s %s", role, groupName))
	w.renderUsers(rw, r, usersData{NewLink: w.baseURL(r) + "/invite/" + tok, NewRole: role, NewGroup: groupName, NewExpiry: exp}, http.StatusOK, "")
}

func (w *Web) inviteRevoke(rw http.ResponseWriter, r *http.Request, st *reqState) {
	id, ok := pathID(r, "iid")
	if !ok {
		w.notFound(rw, r)
		return
	}
	if err := w.st.DeleteInvite(r.Context(), id); err != nil && !errors.Is(err, store.ErrNotFound) {
		w.internal(rw, r, "revoke invite", err)
		return
	}
	w.audit(r, "invite.revoke", strconv.FormatInt(id, 10))
	redirect(rw, r, "/users", "invite_revoked")
}

// targetUser loads the account named in the path, refusing the signed-in
// admin's own account so nobody can lock themselves out.
func (w *Web) targetUser(rw http.ResponseWriter, r *http.Request, st *reqState) (store.User, bool) {
	uid, ok := pathID(r, "uid")
	if !ok {
		w.notFound(rw, r)
		return store.User{}, false
	}
	if uid == st.user.ID {
		w.renderUsers(rw, r, usersData{}, http.StatusBadRequest, "err.self")
		return store.User{}, false
	}
	u, err := w.st.UserByID(r.Context(), uid)
	if err != nil {
		w.notFound(rw, r)
		return u, false
	}
	return u, true
}

func (w *Web) userRole(rw http.ResponseWriter, r *http.Request, st *reqState) {
	u, ok := w.targetUser(rw, r, st)
	if !ok {
		return
	}
	role := store.Role(r.PostFormValue("role"))
	if !role.Valid() {
		w.renderUsers(rw, r, usersData{}, http.StatusBadRequest, "err.role")
		return
	}
	if err := w.st.SetRole(r.Context(), u.ID, role); err != nil {
		w.internal(rw, r, "set role", err)
		return
	}
	// A role change takes effect at once: end the account's sessions.
	if err := w.st.DeleteUserSessions(r.Context(), u.ID, nil); err != nil {
		w.internal(rw, r, "end sessions", err)
		return
	}
	w.audit(r, "user.role", fmt.Sprintf("%s: %s → %s", u.Email, u.Role, role))
	redirect(rw, r, "/users", "saved")
}

func (w *Web) userDelete(rw http.ResponseWriter, r *http.Request, st *reqState) {
	u, ok := w.targetUser(rw, r, st)
	if !ok {
		return
	}
	if err := w.st.DeleteUser(r.Context(), u.ID); err != nil {
		w.internal(rw, r, "delete user", err)
		return
	}
	w.audit(r, "user.delete", u.Email)
	redirect(rw, r, "/users", "user_deleted")
}

// --- settings ---

type settingsData struct {
	Settings store.Settings
	Bounds   [4]int
}

func (w *Web) settingsPage(rw http.ResponseWriter, r *http.Request, st *reqState) {
	s, err := w.st.Settings(r.Context())
	if err != nil {
		w.internal(rw, r, "settings", err)
		return
	}
	w.renderSettings(rw, r, s, http.StatusOK, "")
}

func (w *Web) renderSettings(rw http.ResponseWriter, r *http.Request, s store.Settings, status int, errKey string) {
	w.render(rw, r, status, "settings", &Page{Title: "settings.title", Nav: "settings", Error: errKey,
		Data: settingsData{Settings: s, Bounds: [4]int{MinRetentionDays, MaxRetentionDays, MinReportHours, MaxReportHours}}})
}

func (w *Web) settingsSubmit(rw http.ResponseWriter, r *http.Request, st *reqState) {
	ret, err1 := strconv.Atoi(r.PostFormValue("retention_days"))
	hrs, err2 := strconv.Atoi(r.PostFormValue("report_interval_hours"))
	s := store.Settings{ServerName: r.PostFormValue("server_name"), RetentionDays: ret, ReportIntervalHours: hrs}
	name, ok := cleanName(s.ServerName, 80)
	switch {
	case !ok:
		w.renderSettings(rw, r, s, http.StatusBadRequest, "err.name")
		return
	case err1 != nil || ret < MinRetentionDays || ret > MaxRetentionDays:
		w.renderSettings(rw, r, s, http.StatusBadRequest, "err.retention")
		return
	case err2 != nil || hrs < MinReportHours || hrs > MaxReportHours:
		w.renderSettings(rw, r, s, http.StatusBadRequest, "err.interval")
		return
	}
	s.ServerName = name
	if err := w.st.SaveSettings(r.Context(), s); err != nil {
		w.internal(rw, r, "save settings", err)
		return
	}
	w.audit(r, "settings.update", fmt.Sprintf("name=%q retention=%d interval=%d", s.ServerName, s.RetentionDays, s.ReportIntervalHours))
	redirect(rw, r, "/settings", "saved")
}

// --- audit log ---

const auditPageSize = 100

type auditData struct {
	Entries    []store.AuditEntry
	NextBefore int64
}

func (w *Web) auditPage(rw http.ResponseWriter, r *http.Request, st *reqState) {
	before, _ := strconv.ParseInt(r.URL.Query().Get("before"), 10, 64)
	es, err := w.st.ListAudit(r.Context(), before, auditPageSize+1)
	if err != nil {
		w.internal(rw, r, "audit", err)
		return
	}
	d := auditData{Entries: es}
	if len(es) > auditPageSize {
		d.Entries = es[:auditPageSize]
		d.NextBefore = d.Entries[auditPageSize-1].ID
	}
	w.render(rw, r, http.StatusOK, "audit", &Page{Title: "audit.title", Nav: "audit", Data: d})
}

// --- own account ---

func (w *Web) accountPage(rw http.ResponseWriter, r *http.Request, st *reqState) {
	w.render(rw, r, http.StatusOK, "account", &Page{Title: "account.title", Nav: "account"})
}

func (w *Web) accountPassword(rw http.ResponseWriter, r *http.Request, st *reqState) {
	fail := func(status int, key string) {
		w.render(rw, r, status, "account", &Page{Title: "account.title", Nav: "account", Error: key})
	}
	if w.loginUser.Blocked(st.user.Email) {
		fail(http.StatusTooManyRequests, "err.toomany")
		return
	}
	if !auth.VerifyPassword(st.user.PasswordHash, r.PostFormValue("current")) {
		w.loginUser.Add(st.user.Email)
		fail(http.StatusBadRequest, "err.pwcurrent")
		return
	}
	if k := passwordError(r.PostFormValue("password"), r.PostFormValue("confirm")); k != "" {
		fail(http.StatusBadRequest, k)
		return
	}
	h, err := auth.HashPassword(r.PostFormValue("password"))
	if err != nil {
		w.internal(rw, r, "hash", err)
		return
	}
	if err := w.st.SetPassword(r.Context(), st.user.ID, h); err != nil {
		w.internal(rw, r, "set password", err)
		return
	}
	if err := w.st.DeleteUserSessions(r.Context(), st.user.ID, st.tokenHash); err != nil {
		w.internal(rw, r, "end sessions", err)
		return
	}
	w.audit(r, "account.password", "")
	redirect(rw, r, "/account", "password_changed")
}

func (w *Web) accountSignoutAll(rw http.ResponseWriter, r *http.Request, st *reqState) {
	if err := w.st.DeleteUserSessions(r.Context(), st.user.ID, nil); err != nil {
		w.internal(rw, r, "end sessions", err)
		return
	}
	w.setCookie(rw, r, "khoj_session", "", -1)
	w.audit(r, "account.signout_all", "")
	redirect(rw, r, "/login", "signed_out_all")
}
