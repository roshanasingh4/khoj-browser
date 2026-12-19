// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package web

import (
	"errors"
	"fmt"
	"html/template"
	"net/http"
	"sort"
	"time"

	"github.com/roshanasingh4/khoj-browser/server/internal/store"
)

// Website requests (docs/adr/0021-website-approval-requests.md) and the
// weekly summary. Any member of a group, and any admin, may decide a
// request from a browser in that group.

const (
	maxListedRequests = 50
	weekDays          = 7
)

// requestsSince is the oldest request shown on the dashboard.
func (w *Web) requestsSince() time.Time {
	return w.Now().Add(-store.SiteRequestRetention)
}

// decideRequest approves (for today or always) or denies a pending request.
func (w *Web) decideRequest(rw http.ResponseWriter, r *http.Request, st *reqState) {
	id := r.PathValue("rid")
	if len(id) != 36 {
		w.notFound(rw, r)
		return
	}
	sr, err := w.st.SiteRequest(r.Context(), id)
	if errors.Is(err, store.ErrNotFound) {
		w.notFound(rw, r)
		return
	}
	if err != nil {
		w.internal(rw, r, "site request", err)
		return
	}
	d, err := w.st.Device(r.Context(), sr.DeviceID)
	if err != nil {
		w.notFound(rw, r)
		return
	}
	if _, ok := w.groupIfAllowed(rw, r, st, d.GroupID); !ok {
		return
	}
	var status, scope, flash string
	switch r.PostFormValue("decision") {
	case "today":
		status, scope, flash = store.RequestApproved, store.ScopeToday, "request_approved"
	case "always":
		status, scope, flash = store.RequestApproved, store.ScopeAlways, "request_approved"
	case "deny":
		status, flash = store.RequestDenied, "request_denied"
	default:
		w.errorPage(rw, r, http.StatusBadRequest, "err.decision")
		return
	}
	back := fmt.Sprintf("/devices/%s", d.ID)
	if r.PostFormValue("back") == "group" {
		back = fmt.Sprintf("/groups/%d", d.GroupID)
	}
	err = w.st.DecideSiteRequest(r.Context(), sr.ID, status, scope, st.user.Email, w.Now())
	if errors.Is(err, store.ErrNotFound) {
		// Someone else decided first; show the current state.
		http.Redirect(rw, r, back+"?ok=request_already#requests", http.StatusSeeOther)
		return
	}
	if err != nil {
		w.internal(rw, r, "decide site request", err)
		return
	}
	// The audit log is kept longer than requests, so it names the student
	// and the decision but not the website.
	detail := d.Nickname + ": " + status
	if scope != "" {
		detail += " (" + scope + ")"
	}
	w.audit(r, "request.decide", detail)
	http.Redirect(rw, r, back+"?ok="+flash+"#requests", http.StatusSeeOther)
}

// --- weekly summary ---

type weekChange struct {
	Minutes int  // this week minus the week before
	Percent int  // rounded; only meaningful when HasPrev
	HasPrev bool // the week before had learning time
}

type weeklyStudent struct {
	Device     store.Device
	Total      int
	Previous   int
	Change     weekChange
	ActiveDays int
	Subjects   []subjectRow
	Chart      template.HTML
	Requests   []store.SiteRequest
}

type weeklyData struct {
	Group              store.Group
	From, To           string
	PrevFrom, PrevTo   string
	Students           []weeklyStudent
	GroupTotal         int
	GroupPrevious      int
	GroupChange        weekChange
	RequestsConsidered bool
}

func changeOf(now, prev int) weekChange {
	c := weekChange{Minutes: now - prev, HasPrev: prev > 0}
	if prev > 0 {
		diff := (now - prev) * 100
		if diff >= 0 {
			c.Percent = (diff + prev/2) / prev
		} else {
			c.Percent = -((-diff + prev/2) / prev)
		}
	}
	return c
}

// weekRanges returns this week (the last 7 days, today included) and the 7
// days before it, as inclusive YYYY-MM-DD ranges.
func (w *Web) weekRanges() (from, to, prevFrom, prevTo string) {
	today := w.Now().Local()
	f := today.AddDate(0, 0, -(weekDays - 1))
	return f.Format(time.DateOnly), today.Format(time.DateOnly),
		f.AddDate(0, 0, -weekDays).Format(time.DateOnly), f.AddDate(0, 0, -1).Format(time.DateOnly)
}

func sumMinutes(ts []store.SubjectTotal) int {
	n := 0
	for _, t := range ts {
		n += t.Minutes
	}
	return n
}

func (w *Web) weeklyPage(rw http.ResponseWriter, r *http.Request, st *reqState) {
	g, ok := w.loadGroup(rw, r, st)
	if !ok {
		return
	}
	ctx := r.Context()
	d := weeklyData{Group: g}
	d.From, d.To, d.PrevFrom, d.PrevTo = w.weekRanges()
	devs, err := w.st.ListDevices(ctx, g.ID)
	if err != nil {
		w.internal(rw, r, "devices", err)
		return
	}
	weekStart, _ := time.ParseInLocation(time.DateOnly, d.From, time.Local)
	for _, dv := range devs {
		sc := store.Scope{DeviceID: dv.ID}
		cur, err := w.st.SubjectTotals(ctx, sc, d.From, d.To)
		if err != nil {
			w.internal(rw, r, "weekly totals", err)
			return
		}
		prev, err := w.st.SubjectTotals(ctx, sc, d.PrevFrom, d.PrevTo)
		if err != nil {
			w.internal(rw, r, "weekly totals", err)
			return
		}
		daily, err := w.st.DailyTotals(ctx, sc, d.From, d.To)
		if err != nil {
			w.internal(rw, r, "weekly days", err)
			return
		}
		reqs, err := w.st.ListSiteRequests(ctx, sc, weekStart, false, maxListedRequests)
		if err != nil {
			w.internal(rw, r, "weekly requests", err)
			return
		}
		s := weeklyStudent{Device: dv, Total: sumMinutes(cur), Previous: sumMinutes(prev), Requests: reqs}
		s.Change = changeOf(s.Total, s.Previous)
		for _, day := range daily {
			if day.Total > 0 {
				s.ActiveDays++
			}
		}
		sort.Slice(cur, func(i, j int) bool {
			if cur[i].Minutes != cur[j].Minutes {
				return cur[i].Minutes > cur[j].Minutes
			}
			return cur[i].Subject < cur[j].Subject
		})
		bars := make([]bar, 0, len(cur))
		for _, t := range cur {
			pct := 0
			if s.Total > 0 {
				pct = (t.Minutes*100 + s.Total/2) / s.Total
			}
			s.Subjects = append(s.Subjects, subjectRow{Subject: t.Subject, Minutes: t.Minutes, Percent: pct})
			name := subjectName(t.Subject, st.lang)
			bars = append(bars, bar{Label: name, Value: t.Minutes, Note: name + ": " + formatMinutes(st.lang, t.Minutes)})
		}
		if len(bars) > 0 {
			s.Chart = hbarChart(T(st.lang, "weekly.chart", dv.Nickname), bars, func(m int) string { return formatMinutes(st.lang, m) })
		}
		d.GroupTotal += s.Total
		d.GroupPrevious += s.Previous
		d.Students = append(d.Students, s)
	}
	d.GroupChange = changeOf(d.GroupTotal, d.GroupPrevious)
	w.render(rw, r, http.StatusOK, "weekly", &Page{Title: "weekly.title", Nav: "groups", Data: d})
}
