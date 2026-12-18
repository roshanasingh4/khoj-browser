// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package auth

import (
	"strings"
	"testing"
)

func TestPasswordHashing(t *testing.T) {
	CurrentParams = Params{MemoryKiB: 1024, Time: 1, Threads: 1}
	t.Cleanup(func() { CurrentParams = DefaultParams })

	h, err := HashPassword("correct horse battery")
	if err != nil {
		t.Fatal(err)
	}
	if !strings.HasPrefix(h, "$argon2id$v=19$m=1024,t=1,p=1$") {
		t.Fatalf("unexpected hash format %q", h)
	}
	h2, _ := HashPassword("correct horse battery")
	if h == h2 {
		t.Fatal("two hashes of one password are equal: salt not random")
	}
	tests := []struct {
		name string
		hash string
		pw   string
		want bool
	}{
		{"right password", h, "correct horse battery", true},
		{"wrong password", h, "correct horse batterz", false},
		{"empty password", h, "", false},
		{"too long password", h, strings.Repeat("a", MaxPasswordLen+1), false},
		{"garbage hash", "not-a-hash", "x", false},
		{"bcrypt hash", "$2a$10$abcdefghijklmnopqrstuv", "x", false},
		{"absurd memory", "$argon2id$v=19$m=99999999,t=1,p=1$c2FsdHNhbHQ$" + strings.Repeat("A", 43), "x", false},
	}
	for _, tc := range tests {
		t.Run(tc.name, func(t *testing.T) {
			if got := VerifyPassword(tc.hash, tc.pw); got != tc.want {
				t.Errorf("VerifyPassword = %v, want %v", got, tc.want)
			}
		})
	}
	if NeedsRehash(h) {
		t.Error("NeedsRehash true for current params")
	}
	CurrentParams = DefaultParams
	if !NeedsRehash(h) {
		t.Error("NeedsRehash false after params changed")
	}
}

func TestPasswordPolicy(t *testing.T) {
	for pw, want := range map[string]error{
		"short":      ErrPasswordTooShort,
		"exactly10!": nil,
		"पासवर्डपासवर्ड":         nil, // 14 characters, counted as runes
		strings.Repeat("x", 257): ErrPasswordTooLong,
		strings.Repeat("x", 256): nil,
	} {
		if got := CheckPasswordPolicy(pw); got != want {
			t.Errorf("CheckPasswordPolicy(%q) = %v, want %v", pw, got, want)
		}
	}
}

func TestPairingCodes(t *testing.T) {
	seen := map[string]bool{}
	for i := 0; i < 500; i++ {
		disp, norm := NewPairingCode()
		if len(disp) != 9 || disp[4] != '-' || disp[:4]+disp[5:] != norm {
			t.Fatalf("bad code %q / %q", disp, norm)
		}
		for _, r := range norm {
			if !strings.ContainsRune(CodeAlphabet, r) {
				t.Fatalf("code %q has %q outside the alphabet", norm, r)
			}
		}
		seen[norm] = true
	}
	if len(seen) < 495 {
		t.Fatalf("too many repeated codes: %d unique of 500", len(seen))
	}
	tests := []struct {
		in, want string
		ok       bool
	}{
		{"ABCD-EFGH", "ABCDEFGH", true},
		{"abcd efgh", "ABCDEFGH", true},
		{" a-b-c-d-e-f-g-h ", "ABCDEFGH", true},
		{"ABCD-EFG", "", false},
		{"ABCD-EFGHJ", "", false},
		{"ABCD-EFG0", "", false}, // 0 is not in the alphabet
		{"ABCD-EFGI", "", false}, // nor is I
		{"ABCD_EFGH", "", false},
		{"ÄBCD-EFGH", "", false},
		{"", "", false},
	}
	for _, tc := range tests {
		got, ok := NormalizePairingCode(tc.in)
		if got != tc.want || ok != tc.ok {
			t.Errorf("NormalizePairingCode(%q) = %q, %v; want %q, %v", tc.in, got, ok, tc.want, tc.ok)
		}
	}
}

func TestTokens(t *testing.T) {
	a, b := NewToken(), NewToken()
	if len(a) != 43 || a == b || strings.ContainsAny(a, "+/=") {
		t.Fatalf("bad tokens %q %q", a, b)
	}
	if len(HashToken(a)) != 32 {
		t.Fatal("hash is not SHA-256 sized")
	}
	if !Equal(a, a) || Equal(a, b) {
		t.Fatal("Equal is wrong")
	}
	u := NewUUID()
	if len(u) != 36 || u[14] != '4' || !strings.ContainsRune("89ab", rune(u[19])) {
		t.Fatalf("bad uuid %q", u)
	}
}
