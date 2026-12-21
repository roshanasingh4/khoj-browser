// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package web

import (
	"encoding/csv"
	"errors"
	"fmt"
	"html/template"
	"net/http"
	"sort"
	"strconv"
	"strings"
	"time"

	"github.com/roshanasingh4/khoj-browser/server/internal/auth"
	"github.com/roshanasingh4/khoj-browser/server/internal/store"
)

const (
	maxGroupName = 80
	maxNickname  = 64
)

// dateRange is the reporting window shown on group and device pages.
type dateRange struct {
	Days     int
	From, To string
}

func (w *Web) rangeFor(r *http.Request) dateRange {
	days := 7
	if r.URL.Query().Get("range") == "30" {
		days = 30
	}
	today := w.Now().Local()
	return dateRange{
		Days: days,
		From: today.AddDate(0, 0, -(days - 1)).Format(time.DateOnly),
		To:   today.Format(time.DateOnly),
	}
}

// dates returns every date in the range, oldest first.
func (d dateRange) dates() []string {
	t, _ := time.Parse(time.DateOnly, d.From)
	out := make([]string, 0, d.Days)
	for i := 0; i < d.Days; i++ {
		out = append(out, t.AddDate(0, 0, i).Format(time.DateOnly))
	}
	return out
}

func pathID(r *http.Request, name string) (int64, bool) {
	id, err := strconv.ParseInt(r.PathValue(name), 10, 64)
	return id, err == nil && id > 0
}

// loadGroup returns the group named in the path if the user may see it.
func (w *Web) loadGroup(rw http.ResponseWriter, r *http.Request, st *reqState) (store.Group, bool) {
	id, ok := pathID(r, "id")
	if !ok {
		w.notFound(rw, r)
		return store.Group{}, false
	}
	return w.groupIfAllowed(rw, r, st, id)
}

func (w *Web) groupIfAllowed(rw http.ResponseWriter, r *http.Request, st *reqState, id int64) (store.Group, bool) {
	g, err := w.st.Group(r.Context(), id)
	if errors.Is(err, store.ErrNotFound) {
		w.notFound(rw, r)
		return g, false
	}
	if err != nil {
		w.internal(rw, r, "group", err)
		return g, false
	}
	if st.user.Role != store.RoleAdmin {
		ok, err := w.st.IsMember(r.Context(), id, st.user.ID)
		if err != nil {
			w.internal(rw, r, "membership", err)
			return g, false
		}
		if !ok {
			// Same answer as a missing group, so viewers cannot probe ids.
			w.notFound(rw, r)
			return g, false
		}
	}
	return g, true
}

// --- groups list ---

type groupsData struct {
	Groups []store.Group
	Name   string
}

func (w *Web) groupsPage(rw http.ResponseWriter, r *http.Request, st *reqState) {
	w.renderGroups(rw, r, st, http.StatusOK, "", "")
}

func (w *Web) renderGroups(rw http.ResponseWriter, r *http.Request, st *reqState, status int, errKey, name string) {
	uid := st.user.ID
	if st.user.Role == store.RoleAdmin {
		uid = 0
	}
	gs, err := w.st.ListGroups(r.Context(), uid)
	if err != nil {
		w.internal(rw, r, "list groups", err)
		return
	}
	w.render(rw, r, status, "groups", &Page{Title: "groups.title", Nav: "groups", Error: errKey, Data: groupsData{Groups: gs, Name: name}})
}

func (w *Web) groupCreate(rw http.ResponseWriter, r *http.Request, st *reqState) {
	name, ok := cleanName(r.PostFormValue("name"), maxGroupName)
	if !ok {
		w.renderGroups(rw, r, st, http.StatusBadRequest, "err.name", r.PostFormValue("name"))
		return
	}
	id, err := w.st.CreateGroup(r.Context(), name, w.Now())
	if err != nil {
		w.internal(rw, r, "create group", err)
		return
	}
	w.audit(r, "group.create", name)
	redirect(rw, r, fmt.Sprintf("/groups/%d/pairing", id), "group_created")
}

// --- group overview ---

type deviceRow struct {
	store.Device
	Minutes int
}

type subjectRow struct {
	Subject string
	Minutes int
	Percent int
}

type dayRow struct {
	Date     string
	Total    int
	Blocked  int
	Subjects []subjectRow
}

type summary struct {
	Range        dateRange
	TotalMinutes int
	Blocked      int
	ActiveDays   int
	TopSubject   string
	Subjects     []subjectRow
	Days         []dayRow // newest first, only days with data
	SubjectChart template.HTML
	DailyChart   template.HTML
}

type groupData struct {
	Group      store.Group
	Requests   []store.SiteRequest // pending only
	Back       string
	Devices    []deviceRow
	Summary    summary
	Members    []store.User
	Candidates []store.User
	BaseURL    string
	Class      *store.ClassSession // running now, if any
}

// buildSummary loads totals for a scope and draws its charts.
func (w *Web) buildSummary(r *http.Request, lang string, sc store.Scope, rg dateRange, idPrefix string) (summary, error) {
	s := summary{Range: rg}
	totals, err := w.st.SubjectTotals(r.Context(), sc, rg.From, rg.To)
	if err != nil {
		return s, err
	}
	daily, err := w.st.DailyTotals(r.Context(), sc, rg.From, rg.To)
	if err != nil {
		return s, err
	}
	sort.Slice(totals, func(i, j int) bool {
		if totals[i].Minutes != totals[j].Minutes {
			return totals[i].Minutes > totals[j].Minutes
		}
		return totals[i].Subject < totals[j].Subject
	})
	for _, t := range totals {
		s.TotalMinutes += t.Minutes
	}
	bars := make([]bar, 0, len(totals))
	for _, t := range totals {
		pct := 0
		if s.TotalMinutes > 0 {
			pct = (t.Minutes*100 + s.TotalMinutes/2) / s.TotalMinutes
		}
		s.Subjects = append(s.Subjects, subjectRow{Subject: t.Subject, Minutes: t.Minutes, Percent: pct})
		name := subjectName(t.Subject, lang)
		bars = append(bars, bar{Label: name, Value: t.Minutes, Note: name + ": " + formatMinutes(lang, t.Minutes)})
	}
	if len(s.Subjects) > 0 {
		s.TopSubject = s.Subjects[0].Subject
	}
	byDate := map[string]store.DailyTotal{}
	for _, d := range daily {
		byDate[d.Date] = d
		s.Blocked += d.Blocked
		if d.Total > 0 {
			s.ActiveDays++
		}
		row := dayRow{Date: d.Date, Total: d.Total, Blocked: d.Blocked}
		for subj, m := range d.Minutes {
			row.Subjects = append(row.Subjects, subjectRow{Subject: subj, Minutes: m})
		}
		sort.Slice(row.Subjects, func(i, j int) bool { return row.Subjects[i].Minutes > row.Subjects[j].Minutes })
		s.Days = append(s.Days, row)
	}
	fmtMin := func(m int) string { return formatMinutes(lang, m) }
	if len(bars) > 0 {
		s.SubjectChart = hbarChart(T(lang, "chart.subjects.title", rg.Days), bars, fmtMin)
	}
	cols := make([]bar, 0, rg.Days)
	for _, date := range rg.dates() {
		m := byDate[date].Total
		label := formatShortDate(lang, date)
		cols = append(cols, bar{Label: label, Value: m, Note: label + ": " + formatMinutes(lang, m)})
	}
	every := 1
	if rg.Days > 7 {
		every = 5
	}
	tick := func(m int) string {
		if m == 0 {
			return "0"
		}
		if m%60 == 0 {
			return T(lang, "fmt.h", m/60)
		}
		return T(lang, "fmt.m", m)
	}
	s.DailyChart = columnChart(idPrefix+"-daily", T(lang, "chart.daily.title", rg.Days), T(lang, "chart.daily.desc"), cols, tick, every)
	return s, nil
}

func (w *Web) groupPage(rw http.ResponseWriter, r *http.Request, st *reqState) {
	g, ok := w.loadGroup(rw, r, st)
	if !ok {
		return
	}
	w.renderGroup(rw, r, st, g, http.StatusOK, "")
}

func (w *Web) renderGroup(rw http.ResponseWriter, r *http.Request, st *reqState, g store.Group, status int, errKey string) {
	ctx := r.Context()
	rg := w.rangeFor(r)
	devs, err := w.st.ListDevices(ctx, g.ID)
	if err != nil {
		w.internal(rw, r, "devices", err)
		return
	}
	mins, err := w.st.DeviceMinutes(ctx, g.ID, rg.From, rg.To)
	if err != nil {
		w.internal(rw, r, "device minutes", err)
		return
	}
	d := groupData{Group: g, BaseURL: w.baseURL(r), Back: "group"}
	for _, dv := range devs {
		d.Devices = append(d.Devices, deviceRow{Device: dv, Minutes: mins[dv.ID]})
	}
	if d.Summary, err = w.buildSummary(r, st.lang, store.Scope{GroupID: g.ID}, rg, "g"); err != nil {
		w.internal(rw, r, "summary", err)
		return
	}
	if d.Requests, err = w.st.ListSiteRequests(ctx, store.Scope{GroupID: g.ID}, w.requestsSince(), true, maxListedRequests); err != nil {
		w.internal(rw, r, "requests", err)
		return
	}
	if cs, err := w.st.CurrentClassSession(ctx, g.ID, w.Now()); err == nil {
		d.Class = &cs
	}
	if st.user.Role == store.RoleAdmin {
		if d.Members, err = w.st.ListMembers(ctx, g.ID); err != nil {
			w.internal(rw, r, "members", err)
			return
		}
		in := map[int64]bool{}
		for _, m := range d.Members {
			in[m.ID] = true
		}
		all, err := w.st.ListUsers(ctx)
		if err != nil {
			w.internal(rw, r, "users", err)
			return
		}
		for _, u := range all {
			if !in[u.ID] && u.Role == store.RoleViewer {
				d.Candidates = append(d.Candidates, u)
			}
		}
	}
	w.render(rw, r, status, "group", &Page{Title: "", Nav: "groups", Error: errKey, Data: d})
}

func (w *Web) groupRename(rw http.ResponseWriter, r *http.Request, st *reqState) {
	g, ok := w.loadGroup(rw, r, st)
	if !ok {
		return
	}
	name, ok := cleanName(r.PostFormValue("name"), maxGroupName)
	if !ok {
		w.renderGroup(rw, r, st, g, http.StatusBadRequest, "err.name")
		return
	}
	if err := w.st.RenameGroup(r.Context(), g.ID, name); err != nil {
		w.internal(rw, r, "rename group", err)
		return
	}
	w.audit(r, "group.rename", fmt.Sprintf("%s → %s", g.Name, name))
	redirect(rw, r, fmt.Sprintf("/groups/%d", g.ID), "saved")
}

func (w *Web) groupDelete(rw http.ResponseWriter, r *http.Request, st *reqState) {
	g, ok := w.loadGroup(rw, r, st)
	if !ok {
		return
	}
	if r.PostFormValue("confirm") != "yes" {
		w.renderGroup(rw, r, st, g, http.StatusBadRequest, "err.confirm")
		return
	}
	if err := w.st.DeleteGroup(r.Context(), g.ID); err != nil {
		w.internal(rw, r, "delete group", err)
		return
	}
	w.audit(r, "group.delete", fmt.Sprintf("%s (%d)", g.Name, g.DeviceCount))
	redirect(rw, r, "/groups", "group_deleted")
}

func (w *Web) memberAdd(rw http.ResponseWriter, r *http.Request, st *reqState) {
	g, ok := w.loadGroup(rw, r, st)
	if !ok {
		return
	}
	uid, err := strconv.ParseInt(r.PostFormValue("user"), 10, 64)
	if err != nil {
		w.renderGroup(rw, r, st, g, http.StatusBadRequest, "err.user")
		return
	}
	u, err := w.st.UserByID(r.Context(), uid)
	if err != nil {
		w.renderGroup(rw, r, st, g, http.StatusBadRequest, "err.user")
		return
	}
	if err := w.st.AddMember(r.Context(), g.ID, u.ID); err != nil {
		w.internal(rw, r, "add member", err)
		return
	}
	w.audit(r, "member.add", fmt.Sprintf("%s → %s", u.Email, g.Name))
	redirect(rw, r, fmt.Sprintf("/groups/%d#members", g.ID), "saved")
}

func (w *Web) memberRemove(rw http.ResponseWriter, r *http.Request, st *reqState) {
	g, ok := w.loadGroup(rw, r, st)
	if !ok {
		return
	}
	uid, ok := pathID(r, "uid")
	if !ok {
		w.notFound(rw, r)
		return
	}
	u, err := w.st.UserByID(r.Context(), uid)
	if err != nil {
		w.notFound(rw, r)
		return
	}
	if err := w.st.RemoveMember(r.Context(), g.ID, uid); err != nil && !errors.Is(err, store.ErrNotFound) {
		w.internal(rw, r, "remove member", err)
		return
	}
	w.audit(r, "member.remove", fmt.Sprintf("%s ← %s", u.Email, g.Name))
	redirect(rw, r, fmt.Sprintf("/groups/%d#members", g.ID), "saved")
}

// csvSafe stops spreadsheet programs from treating a cell as a formula.
func csvSafe(s string) string {
	if s != "" && strings.ContainsRune("=+-@\t\r", rune(s[0])) {
		return "'" + s
	}
	return s
}

func (w *Web) groupExport(rw http.ResponseWriter, r *http.Request, st *reqState) {
	g, ok := w.loadGroup(rw, r, st)
	if !ok {
		return
	}
	rows, err := w.st.ExportRows(r.Context(), g.ID)
	if err != nil {
		w.internal(rw, r, "export", err)
		return
	}
	w.audit(r, "group.export", g.Name)
	rw.Header().Set("Content-Type", "text/csv; charset=utf-8")
	rw.Header().Set("Cache-Control", "no-store")
	rw.Header().Set("Content-Disposition", fmt.Sprintf(`attachment; filename="khoj-group-%d-%s.csv"`, g.ID, w.Now().Local().Format(time.DateOnly)))
	cw := csv.NewWriter(rw)
	_ = cw.Write([]string{"date", "device_nickname", "subject", "minutes", "blocked_count"})
	for _, x := range rows {
		_ = cw.Write([]string{x.Date, csvSafe(x.Nickname), x.Subject, strconv.Itoa(x.Minutes), strconv.Itoa(x.Blocked)})
	}
	cw.Flush()
	if err := cw.Error(); err != nil {
		w.log.Error("export write", "err", err)
	}
}

// --- pairing codes ---

type pairingData struct {
	Group    store.Group
	Codes    []store.PairingCode
	NewCode  string
	NewNick  string
	Expires  time.Time
	Nickname string
	BaseURL  string
}

func (w *Web) pairingPage(rw http.ResponseWriter, r *http.Request, st *reqState) {
	g, ok := w.loadGroup(rw, r, st)
	if !ok {
		return
	}
	w.renderPairing(rw, r, g, pairingData{}, http.StatusOK, "")
}

func (w *Web) renderPairing(rw http.ResponseWriter, r *http.Request, g store.Group, d pairingData, status int, errKey string) {
	codes, err := w.st.ListPairingCodes(r.Context(), g.ID, w.Now())
	if err != nil {
		w.internal(rw, r, "codes", err)
		return
	}
	d.Group, d.Codes, d.BaseURL = g, codes, w.baseURL(r)
	w.render(rw, r, status, "pairing", &Page{Nav: "groups", Error: errKey, Data: d})
}

func (w *Web) pairingCreate(rw http.ResponseWriter, r *http.Request, st *reqState) {
	g, ok := w.loadGroup(rw, r, st)
	if !ok {
		return
	}
	nick, ok := cleanName(r.PostFormValue("nickname"), maxNickname)
	if !ok {
		w.renderPairing(rw, r, g, pairingData{Nickname: r.PostFormValue("nickname")}, http.StatusBadRequest, "err.nickname")
		return
	}
	now := w.Now()
	exp := now.Add(PairingCodeTTL)
	var display string
	for attempt := 0; ; attempt++ {
		var norm string
		display, norm = auth.NewPairingCode()
		_, err := w.st.CreatePairingCode(r.Context(), auth.HashToken(norm), g.ID, nick, st.user.Email, now, exp)
		if err == nil {
			break
		}
		if !errors.Is(err, store.ErrDuplicate) || attempt == 4 {
			w.internal(rw, r, "create code", err)
			return
		}
	}
	w.audit(r, "code.create", fmt.Sprintf("%s (%s)", nick, g.Name))
	w.renderPairing(rw, r, g, pairingData{NewCode: display, NewNick: nick, Expires: exp}, http.StatusOK, "")
}

func (w *Web) pairingRevoke(rw http.ResponseWriter, r *http.Request, st *reqState) {
	g, ok := w.loadGroup(rw, r, st)
	if !ok {
		return
	}
	cid, ok := pathID(r, "cid")
	if !ok {
		w.notFound(rw, r)
		return
	}
	if err := w.st.DeletePairingCode(r.Context(), g.ID, cid); err != nil && !errors.Is(err, store.ErrNotFound) {
		w.internal(rw, r, "revoke code", err)
		return
	}
	w.audit(r, "code.revoke", g.Name)
	redirect(rw, r, fmt.Sprintf("/groups/%d/pairing", g.ID), "code_revoked")
}

// --- devices ---

type deviceData struct {
	Device   store.Device
	Group    store.Group
	Summary  summary
	Requests []store.SiteRequest
	Back     string
}

func (w *Web) loadDevice(rw http.ResponseWriter, r *http.Request, st *reqState) (store.Device, store.Group, bool) {
	id := r.PathValue("id")
	if len(id) != 36 {
		w.notFound(rw, r)
		return store.Device{}, store.Group{}, false
	}
	d, err := w.st.Device(r.Context(), id)
	if errors.Is(err, store.ErrNotFound) {
		w.notFound(rw, r)
		return d, store.Group{}, false
	}
	if err != nil {
		w.internal(rw, r, "device", err)
		return d, store.Group{}, false
	}
	g, ok := w.groupIfAllowed(rw, r, st, d.GroupID)
	return d, g, ok
}

func (w *Web) devicePage(rw http.ResponseWriter, r *http.Request, st *reqState) {
	d, g, ok := w.loadDevice(rw, r, st)
	if !ok {
		return
	}
	w.renderDevice(rw, r, st, d, g, http.StatusOK, "")
}

func (w *Web) renderDevice(rw http.ResponseWriter, r *http.Request, st *reqState, d store.Device, g store.Group, status int, errKey string) {
	sum, err := w.buildSummary(r, st.lang, store.Scope{DeviceID: d.ID}, w.rangeFor(r), "d")
	if err != nil {
		w.internal(rw, r, "summary", err)
		return
	}
	reqs, err := w.st.ListSiteRequests(r.Context(), store.Scope{DeviceID: d.ID}, w.requestsSince(), false, maxListedRequests)
	if err != nil {
		w.internal(rw, r, "requests", err)
		return
	}
	w.render(rw, r, status, "device", &Page{Nav: "groups", Error: errKey, Data: deviceData{Device: d, Group: g, Summary: sum, Requests: reqs, Back: "device"}})
}

func (w *Web) deviceRename(rw http.ResponseWriter, r *http.Request, st *reqState) {
	d, g, ok := w.loadDevice(rw, r, st)
	if !ok {
		return
	}
	nick, ok := cleanName(r.PostFormValue("nickname"), maxNickname)
	if !ok {
		w.renderDevice(rw, r, st, d, g, http.StatusBadRequest, "err.nickname")
		return
	}
	if err := w.st.RenameDevice(r.Context(), d.ID, nick); err != nil {
		w.internal(rw, r, "rename device", err)
		return
	}
	w.audit(r, "device.rename", fmt.Sprintf("%s → %s", d.Nickname, nick))
	redirect(rw, r, "/devices/"+d.ID, "saved")
}

func (w *Web) deviceRemove(rw http.ResponseWriter, r *http.Request, st *reqState) {
	d, g, ok := w.loadDevice(rw, r, st)
	if !ok {
		return
	}
	if r.PostFormValue("confirm") != "yes" {
		w.renderDevice(rw, r, st, d, g, http.StatusBadRequest, "err.confirm")
		return
	}
	if err := w.st.DeleteDevice(r.Context(), d.ID); err != nil && !errors.Is(err, store.ErrNotFound) {
		w.internal(rw, r, "remove device", err)
		return
	}
	w.audit(r, "device.remove", fmt.Sprintf("%s (%s)", d.Nickname, g.Name))
	redirect(rw, r, fmt.Sprintf("/groups/%d", g.ID), "device_removed")
}
