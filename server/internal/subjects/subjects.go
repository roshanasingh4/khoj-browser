// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Package subjects lists the NCERT subject ids that browsers report learning
// time against. The list must match docs/dashboard-protocol.md and the
// browser exactly: reports that use an unknown id are rejected.
package subjects

// Subject is one reportable subject.
type Subject struct {
	ID string
	EN string
	HI string
}

// All is the ordered list of subjects, as in the protocol document.
var All = []Subject{
	{"maths", "Mathematics", "गणित"},
	{"science", "Science", "विज्ञान"},
	{"physics", "Physics", "भौतिकी"},
	{"chemistry", "Chemistry", "रसायन विज्ञान"},
	{"biology", "Biology", "जीव विज्ञान"},
	{"history", "History", "इतिहास"},
	{"geography", "Geography", "भूगोल"},
	{"political_science", "Political Science", "राजनीति विज्ञान"},
	{"economics", "Economics", "अर्थशास्त्र"},
	{"english", "English", "अंग्रेज़ी"},
	{"hindi", "Hindi", "हिन्दी"},
	{"sanskrit", "Sanskrit", "संस्कृत"},
	{"computer_science", "Computer Science", "कंप्यूटर विज्ञान"},
	{"accountancy", "Accountancy", "लेखाशास्त्र"},
	{"business_studies", "Business Studies", "व्यवसाय अध्ययन"},
	{"general", "General learning", "सामान्य अध्ययन"},
}

var byID = func() map[string]Subject {
	m := make(map[string]Subject, len(All))
	for _, s := range All {
		m[s.ID] = s
	}
	return m
}()

// Valid reports whether id is a known subject id.
func Valid(id string) bool {
	_, ok := byID[id]
	return ok
}

// Name returns the display name of id in lang ("en" or "hi"). Unknown ids
// are returned unchanged.
func Name(id, lang string) string {
	s, ok := byID[id]
	if !ok {
		return id
	}
	if lang == "hi" {
		return s.HI
	}
	return s.EN
}

// Order returns the position of id in All, or len(All) if unknown.
func Order(id string) int {
	for i, s := range All {
		if s.ID == id {
			return i
		}
	}
	return len(All)
}
