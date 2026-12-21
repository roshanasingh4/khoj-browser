// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package web

import (
	"errors"
	"fmt"
	"net/http"
	"strconv"
	"strings"
	"time"

	"github.com/roshanasingh4/khoj-browser/server/internal/auth"
	"github.com/roshanasingh4/khoj-browser/server/internal/classroom"
	"github.com/roshanasingh4/khoj-browser/server/internal/store"
)

// Class sessions and school time (docs/adr/0026-classroom-sessions.md).
// Anyone who can see a group (admins, and the teachers and guardians added
// to it) can start and end its sessions and set its school time, as they
// can answer its website requests.

const (
	recentSessions    = 10
	periodsPerDay     = 2
	defaultLessonMins = 40
)

// lessonLengths are the lengths offered on the start form.
var lessonLengths = []int{10, 15, 20, 30, 35, 40, 45, 60, 80, 90, 120, 180, 240}

// periodRow is one day of the school time form.
type periodRow struct {
	Day    int
	Ranges [periodsPerDay][2]string // "HH:MM" start and end, or ""
}

type classroomData struct {
	Group    store.Group
	Zone     string
	Current  *store.ClassSession
	Recent   []store.ClassSession
	Lengths  []int
	Form     lessonForm
	School   store.SchoolTime
	HasSched bool
	Rows     []periodRow
	Sites    string // the school time form's site list
	InSchool bool
	SchoolTo time.Time
	loc      *time.Location
}

// lessonForm is what the start form shows (again, after an error).
type lessonForm struct {
	Title    string
	Sites    string
	Learning bool
	Minutes  int
	Until    string
}

// Clock formats t as "HH:MM" in the group's zone.
func (d classroomData) Clock(t time.Time) string {
	t = t.In(d.loc)
	return fmt.Sprintf("%02d:%02d", t.Hour(), t.Minute())
}

// When formats t as a date and "HH:MM" in the group's zone.
func (d classroomData) When(lang string, t time.Time) string {
	t = t.In(d.loc)
	return fmt.Sprintf("%s, %02d:%02d", formatDate(lang, t.Format(time.DateOnly)), t.Hour(), t.Minute())
}

// SiteList joins site patterns for display.
func (d classroomData) SiteList(sites []string) string { return strings.Join(sites, ", ") }

// groupZone is the zone a group's times are shown and entered in: its
// school time's zone, else the server's.
func groupZone(st store.SchoolTime, has bool) string {
	if has && st.Zone != "" {
		return st.Zone
	}
	return classroom.ServerZone()
}

func (w *Web) classroomPage(rw http.ResponseWriter, r *http.Request, st *reqState) {
	g, ok := w.loadGroup(rw, r, st)
	if !ok {
		return
	}
	w.renderClassroom(rw, r, g, http.StatusOK, "", lessonForm{Learning: true, Minutes: defaultLessonMins}, nil)
}

// renderClassroom shows the page. schoolForm, if set, replaces the stored
// school time in the form (after an error).
func (w *Web) renderClassroom(rw http.ResponseWriter, r *http.Request, g store.Group, status int, errKey string, form lessonForm, schoolForm *classroomData) {
	ctx := r.Context()
	now := w.Now()
	d := classroomData{Group: g, Lengths: lessonLengths, Form: form}
	sched, err := w.st.SchoolTime(ctx, g.ID)
	switch {
	case err == nil:
		d.School, d.HasSched = sched, true
	case !errors.Is(err, store.ErrNotFound):
		w.internal(rw, r, "school time", err)
		return
	}
	d.Zone = groupZone(d.School, d.HasSched)
	if d.loc, err = classroom.LoadZone(d.Zone); err != nil {
		d.loc = time.UTC
	}
	if cur, err := w.st.CurrentClassSession(ctx, g.ID, now); err == nil {
		d.Current = &cur
	} else if !errors.Is(err, store.ErrNotFound) {
		w.internal(rw, r, "class session", err)
		return
	}
	recent, err := w.st.ListClassSessions(ctx, g.ID, now.Add(-store.ClassSessionRetention), recentSessions+1)
	if err != nil {
		w.internal(rw, r, "class sessions", err)
		return
	}
	for _, s := range recent {
		if d.Current != nil && s.ID == d.Current.ID {
			continue
		}
		if len(d.Recent) < recentSessions {
			d.Recent = append(d.Recent, s)
		}
	}
	if d.HasSched {
		d.SchoolTo, d.InSchool = classroom.InSchoolTime(d.School, now)
	}
	if schoolForm != nil {
		d.Rows, d.Sites, d.Zone = schoolForm.Rows, schoolForm.Sites, schoolForm.Zone
	} else {
		d.Rows = periodRows(d.School.Periods)
		d.Sites = strings.Join(d.School.Sites, "\n")
	}
	w.render(rw, r, status, "classroom", &Page{Title: "class.title", Nav: "groups", Error: errKey, Data: d})
}

// periodRows lays stored periods out as the form's seven days.
func periodRows(ps []store.SchoolPeriod) []periodRow {
	rows := make([]periodRow, 7)
	used := make([]int, 7)
	for i := range rows {
		rows[i].Day = i + 1
	}
	for _, p := range ps {
		i := p.Day - 1
		if i < 0 || i > 6 || used[i] >= periodsPerDay {
			continue
		}
		rows[i].Ranges[used[i]] = [2]string{classroom.FormatClock(p.Start), classroom.FormatClock(p.End)}
		used[i]++
	}
	return rows
}

func (w *Web) classStart(rw http.ResponseWriter, r *http.Request, st *reqState) {
	g, ok := w.loadGroup(rw, r, st)
	if !ok {
		return
	}
	form := lessonForm{
		Title:    r.PostFormValue("title"),
		Sites:    r.PostFormValue("sites"),
		Learning: r.PostFormValue("learning") == "yes",
		Until:    strings.TrimSpace(r.PostFormValue("until")),
	}
	form.Minutes, _ = strconv.Atoi(r.PostFormValue("minutes"))
	fail := func(key string) { w.renderClassroom(rw, r, g, http.StatusBadRequest, key, form, nil) }

	title, err := classroom.CleanTitle(form.Title)
	if err != nil {
		fail("err.class.title")
		return
	}
	sites, err := classroom.ParseSites(form.Sites)
	if err != nil {
		fail("err.class.sites")
		return
	}
	if len(sites) == 0 && !form.Learning {
		fail("err.class.nosites")
		return
	}
	now := w.Now().Truncate(time.Second)
	var ends time.Time
	if form.Until != "" {
		m, ok := classroom.ParseClock(form.Until)
		sched, err := w.st.SchoolTime(r.Context(), g.ID)
		loc, lerr := classroom.LoadZone(groupZone(sched, err == nil))
		if !ok || lerr != nil {
			fail("err.class.until")
			return
		}
		t := now.In(loc)
		ends = time.Date(t.Year(), t.Month(), t.Day(), m/60, m%60, 0, 0, loc)
	} else {
		ends = now.Add(time.Duration(form.Minutes) * time.Minute)
	}
	if mins := ends.Sub(now); mins < classroom.MinMinutes*time.Minute || mins > classroom.MaxMinutes*time.Minute {
		fail("err.class.length")
		return
	}
	cs := store.ClassSession{
		ID: auth.NewUUID(), GroupID: g.ID, Title: title, Sites: sites, LearningSites: form.Learning,
		StartsAt: now, EndsAt: ends, CreatedBy: st.user.Email,
	}
	if err := w.st.StartClassSession(r.Context(), cs); err != nil {
		w.internal(rw, r, "start class session", err)
		return
	}
	w.audit(r, "class.start", fmt.Sprintf("%s: %s (%d min)", g.Name, title, int(ends.Sub(now).Minutes())))
	redirect(rw, r, fmt.Sprintf("/groups/%d/classroom", g.ID), "class_started")
}

func (w *Web) classEnd(rw http.ResponseWriter, r *http.Request, st *reqState) {
	g, ok := w.loadGroup(rw, r, st)
	if !ok {
		return
	}
	id := r.PostFormValue("session")
	err := w.st.EndClassSession(r.Context(), g.ID, id, st.user.Email, w.Now())
	if errors.Is(err, store.ErrNotFound) {
		// It ended already, or someone else ended it.
		redirect(rw, r, fmt.Sprintf("/groups/%d/classroom", g.ID), "class_already")
		return
	}
	if err != nil {
		w.internal(rw, r, "end class session", err)
		return
	}
	w.audit(r, "class.end", g.Name)
	redirect(rw, r, fmt.Sprintf("/groups/%d/classroom", g.ID), "class_ended")
}

func (w *Web) schoolTimeSave(rw http.ResponseWriter, r *http.Request, st *reqState) {
	g, ok := w.loadGroup(rw, r, st)
	if !ok {
		return
	}
	form := classroomData{Zone: strings.TrimSpace(r.PostFormValue("zone")), Sites: r.PostFormValue("sites")}
	var periods []store.SchoolPeriod
	bad := false
	for day := 1; day <= 7; day++ {
		row := periodRow{Day: day}
		for n := 0; n < periodsPerDay; n++ {
			from := strings.TrimSpace(r.PostFormValue(fmt.Sprintf("d%ds%d", day, n)))
			to := strings.TrimSpace(r.PostFormValue(fmt.Sprintf("d%de%d", day, n)))
			row.Ranges[n] = [2]string{from, to}
			if from == "" && to == "" {
				continue
			}
			s, ok1 := classroom.ParseClock(from)
			e, ok2 := classroom.ParseClock(to)
			if to == "00:00" {
				e, ok2 = classroom.MinutesPerDay, true
			}
			if !ok1 || !ok2 {
				bad = true
				continue
			}
			periods = append(periods, store.SchoolPeriod{Day: day, Start: s, End: e})
		}
		form.Rows = append(form.Rows, row)
	}
	fail := func(key string) {
		w.renderClassroom(rw, r, g, http.StatusBadRequest, key, lessonForm{Learning: true, Minutes: defaultLessonMins}, &form)
	}
	clear := r.PostFormValue("clear") == "yes"
	if clear {
		periods = nil
	} else {
		if bad {
			fail("err.school.period")
			return
		}
		var err error
		if periods, err = classroom.CheckPeriods(periods); err != nil {
			if errors.Is(err, classroom.ErrOverlap) {
				fail("err.school.overlap")
			} else {
				fail("err.school.period")
			}
			return
		}
		if len(periods) == 0 {
			fail("err.school.none")
			return
		}
	}
	if _, err := classroom.LoadZone(form.Zone); err != nil && !clear {
		fail("err.school.zone")
		return
	}
	sites, err := classroom.ParseSites(form.Sites)
	if err != nil && !clear {
		fail("err.class.sites")
		return
	}
	if err := w.st.SaveSchoolTime(r.Context(), store.SchoolTime{
		GroupID: g.ID, Zone: form.Zone, Sites: sites, Periods: periods,
		UpdatedBy: st.user.Email, UpdatedAt: w.Now(),
	}); err != nil {
		w.internal(rw, r, "save school time", err)
		return
	}
	flash := "school_saved"
	if clear {
		flash = "school_cleared"
		w.audit(r, "schooltime.clear", g.Name)
	} else {
		w.audit(r, "schooltime.save", fmt.Sprintf("%s: %d ranges", g.Name, len(periods)))
	}
	http.Redirect(rw, r, fmt.Sprintf("/groups/%d/classroom?ok=%s#school", g.ID, flash), http.StatusSeeOther)
}
