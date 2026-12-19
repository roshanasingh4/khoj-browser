// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package subjects

import (
	"os"
	"regexp"
	"strings"
	"testing"
)

// TestMatchesProtocol checks the list against the table in
// docs/dashboard-protocol.md, which the browser also follows.
func TestMatchesProtocol(t *testing.T) {
	doc, err := os.ReadFile("../../../docs/dashboard-protocol.md")
	if err != nil {
		t.Skip("protocol document not available:", err)
	}
	// Only the subject table: other tables (such as the features table)
	// have rows of the same shape.
	text := string(doc)
	start := strings.Index(text, "## Subject ids")
	if start < 0 {
		t.Fatal("protocol has no \"## Subject ids\" section")
	}
	text = text[start:]
	if end := strings.Index(text[1:], "\n## "); end >= 0 {
		text = text[:end+1]
	}
	rows := regexp.MustCompile("(?m)^\\| `([a-z_]+)` \\| ([^|]+?) \\| ([^|]+?) \\|$").FindAllStringSubmatch(text, -1)
	if len(rows) != len(All) {
		t.Fatalf("protocol lists %d subjects, server has %d", len(rows), len(All))
	}
	for i, r := range rows {
		if s := All[i]; s.ID != r[1] || s.EN != r[2] || s.HI != r[3] {
			t.Errorf("subject %d: server %+v, protocol %q %q %q", i, s, r[1], r[2], r[3])
		}
	}
	if !Valid("maths") || Valid("Maths") || Valid("") {
		t.Error("Valid is wrong")
	}
}
