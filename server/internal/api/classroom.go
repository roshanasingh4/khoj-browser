// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package api

import (
	"errors"
	"fmt"
	"net/http"
	"time"

	"github.com/roshanasingh4/khoj-browser/server/internal/classroom"
	"github.com/roshanasingh4/khoj-browser/server/internal/store"
)

// Class sessions and school time (docs/adr/0026-classroom-sessions.md).
// The browser asks for its group's current session and weekly school time.
// It sends only its device token; the server does not record when a
// device asked.

// FeatureClassroom is listed in Features when the server answers
// POST /api/v1/classroom.
const FeatureClassroom = "classroom"

// Classroom check limits: a browser asks about once a minute during school
// time and while a session runs.
const (
	ClassroomLimit  = 120
	ClassroomWindow = time.Hour
)

type classSessionJSON struct {
	ID            string   `json:"id"`
	Title         string   `json:"title"`
	Sites         []string `json:"sites"`
	LearningSites bool     `json:"learning_sites"`
	StartsAt      string   `json:"starts_at"`
	EndsAt        string   `json:"ends_at"`
}

type schoolPeriodJSON struct {
	Day   int    `json:"day"`
	Start string `json:"start"`
	End   string `json:"end"`
}

type schoolTimeJSON struct {
	Zone             string             `json:"zone"`
	UTCOffsetMinutes int                `json:"utc_offset_minutes"`
	Sites            []string           `json:"sites"`
	Periods          []schoolPeriodJSON `json:"periods"`
}

type classroomResponse struct {
	ServerTime string            `json:"server_time"`
	SchoolName string            `json:"school_name"`
	Session    *classSessionJSON `json:"session"`
	SchoolTime *schoolTimeJSON   `json:"school_time"`
}

func rfc3339(t time.Time) string { return t.UTC().Format(time.RFC3339) }

func nonNil(s []string) []string {
	if s == nil {
		return []string{}
	}
	return s
}

// classroom answers with the device's group's session and school time.
func (a *API) classroom(w http.ResponseWriter, r *http.Request) {
	dev, ok := a.authDevice(w, r)
	if !ok {
		return
	}
	if !a.classroomLimit.Allow(dev.ID) {
		w.Header().Set("Retry-After", fmt.Sprint(int(ClassroomWindow.Seconds())))
		writeError(w, http.StatusTooManyRequests, errRateLimited)
		return
	}
	// The body is empty or {}; nothing in it is used.
	var body map[string]any
	if r.ContentLength != 0 {
		if err := decode(w, r, &body); err != nil {
			writeError(w, http.StatusBadRequest, errBadRequest)
			return
		}
	}
	ctx := r.Context()
	now := a.Now()
	resp := classroomResponse{ServerTime: rfc3339(now)}
	if settings, err := a.Store.Settings(ctx); err == nil {
		resp.SchoolName = settings.ServerName
	}
	cs, err := a.Store.CurrentClassSession(ctx, dev.GroupID, now)
	switch {
	case err == nil:
		resp.Session = &classSessionJSON{
			ID: cs.ID, Title: cs.Title, Sites: nonNil(cs.Sites), LearningSites: cs.LearningSites,
			StartsAt: rfc3339(cs.StartsAt), EndsAt: rfc3339(cs.EndsAt),
		}
	case !errors.Is(err, store.ErrNotFound):
		a.internal(w, "class session", err)
		return
	}
	st, err := a.Store.SchoolTime(ctx, dev.GroupID)
	switch {
	case err == nil && len(st.Periods) > 0:
		out := &schoolTimeJSON{
			Zone: st.Zone, UTCOffsetMinutes: classroom.UTCOffsetMinutes(st.Zone, now),
			Sites: nonNil(st.Sites), Periods: make([]schoolPeriodJSON, 0, len(st.Periods)),
		}
		for _, p := range st.Periods {
			out.Periods = append(out.Periods, schoolPeriodJSON{
				Day: p.Day, Start: classroom.FormatClock(p.Start), End: classroom.FormatClock(p.End),
			})
		}
		resp.SchoolTime = out
	case err != nil && !errors.Is(err, store.ErrNotFound):
		a.internal(w, "school time", err)
		return
	}
	writeJSON(w, http.StatusOK, resp)
}
