// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Package ratelimit is a small in-memory sliding-window rate limiter. State
// is kept only in memory and only for the length of the window, so client
// addresses used as keys are never written to disk.
package ratelimit

import (
	"sync"
	"time"
)

// Limiter allows at most Limit events per Window for each key.
type Limiter struct {
	limit  int
	window time.Duration
	now    func() time.Time

	mu       sync.Mutex
	events   map[string][]time.Time
	lastSwep time.Time
}

// New returns a limiter allowing limit events per window per key.
func New(limit int, window time.Duration) *Limiter {
	return &Limiter{limit: limit, window: window, now: time.Now, events: make(map[string][]time.Time)}
}

// SetClock replaces the clock; for tests.
func (l *Limiter) SetClock(now func() time.Time) { l.now = now }

// Allow records an event for key and reports whether it is within the limit.
// Events that are refused are not recorded, so a client that keeps retrying
// regains access once its earlier events leave the window.
func (l *Limiter) Allow(key string) bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	now := l.now()
	l.sweep(now)
	ev := l.prune(key, now)
	if len(ev) >= l.limit {
		l.events[key] = ev
		return false
	}
	l.events[key] = append(ev, now)
	return true
}

// Blocked reports whether key has reached the limit, without recording.
func (l *Limiter) Blocked(key string) bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	return len(l.prune(key, l.now())) >= l.limit
}

// Add records an event for key without checking the limit.
func (l *Limiter) Add(key string) {
	l.mu.Lock()
	defer l.mu.Unlock()
	now := l.now()
	l.sweep(now)
	l.events[key] = append(l.prune(key, now), now)
}

// Reset forgets key, for example after a successful login.
func (l *Limiter) Reset(key string) {
	l.mu.Lock()
	defer l.mu.Unlock()
	delete(l.events, key)
}

func (l *Limiter) prune(key string, now time.Time) []time.Time {
	ev := l.events[key]
	cut := now.Add(-l.window)
	i := 0
	for i < len(ev) && !ev[i].After(cut) {
		i++
	}
	ev = ev[i:]
	if len(ev) == 0 {
		delete(l.events, key)
		return nil
	}
	return ev
}

// sweep drops idle keys at most once per window so memory stays bounded.
func (l *Limiter) sweep(now time.Time) {
	if now.Sub(l.lastSwep) < l.window {
		return
	}
	l.lastSwep = now
	for k := range l.events {
		l.prune(k, now)
	}
}
