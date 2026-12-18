// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package ratelimit

import (
	"testing"
	"time"
)

func TestLimiter(t *testing.T) {
	now := time.Unix(1_800_000_000, 0)
	l := New(3, time.Minute)
	l.SetClock(func() time.Time { return now })
	for i := 0; i < 3; i++ {
		if !l.Allow("a") {
			t.Fatalf("event %d refused", i+1)
		}
	}
	if l.Allow("a") {
		t.Fatal("4th event allowed")
	}
	if !l.Allow("b") {
		t.Fatal("other key affected")
	}
	if !l.Blocked("a") {
		t.Fatal("Blocked false at limit")
	}
	now = now.Add(time.Minute + time.Second)
	if !l.Allow("a") {
		t.Fatal("not allowed after the window passed")
	}
	l.Add("c")
	l.Reset("c")
	if l.Blocked("c") {
		t.Fatal("Reset did not clear")
	}
	now = now.Add(time.Hour)
	l.Allow("z") // triggers a sweep
	if len(l.events) != 1 {
		t.Fatalf("idle keys not swept: %d left", len(l.events))
	}
}
