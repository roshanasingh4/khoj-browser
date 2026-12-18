// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package auth

import (
	"crypto/rand"
	"crypto/sha256"
	"crypto/subtle"
	"encoding/base64"
	"fmt"
	"strings"
)

// NewToken returns 32 random bytes encoded as unpadded base64url
// (43 characters). Used for device tokens, sessions, invites and CSRF.
func NewToken() string {
	b := make([]byte, 32)
	if _, err := rand.Read(b); err != nil {
		// crypto/rand never fails on supported platforms (Go 1.24+ panics
		// internally); keep the explicit check for clarity.
		panic(err)
	}
	return base64.RawURLEncoding.EncodeToString(b)
}

// HashToken returns the SHA-256 of a token. Tokens have 256 bits of entropy,
// so an unsalted fast hash is appropriate: it lets the server look a token up
// without storing it.
func HashToken(tok string) []byte {
	h := sha256.Sum256([]byte(tok))
	return h[:]
}

// Equal compares two secrets in constant time.
func Equal(a, b string) bool {
	return subtle.ConstantTimeCompare([]byte(a), []byte(b)) == 1
}

// CodeAlphabet is the pairing code alphabet: no 0/O, 1/I/L or U, so codes
// survive being read aloud or copied from a whiteboard.
const CodeAlphabet = "ABCDEFGHJKMNPQRSTVWXYZ23456789"

// CodeLen is the number of significant characters in a pairing code.
const CodeLen = 8

// NewPairingCode returns a random code in display form, "ABCD-EFGH", and
// the normalized form that is hashed for storage.
func NewPairingCode() (display, normalized string) {
	// Rejection sampling avoids modulo bias: 30 symbols, accept bytes < 240.
	out := make([]byte, 0, CodeLen)
	buf := make([]byte, 16)
	for len(out) < CodeLen {
		if _, err := rand.Read(buf); err != nil {
			panic(err)
		}
		for _, b := range buf {
			if b < 240 && len(out) < CodeLen {
				out = append(out, CodeAlphabet[int(b)%len(CodeAlphabet)])
			}
		}
	}
	n := string(out)
	return fmt.Sprintf("%s-%s", n[:4], n[4:]), n
}

// NormalizePairingCode upper-cases s and drops '-' and spaces. It reports
// false if the result is not CodeLen characters from CodeAlphabet.
func NormalizePairingCode(s string) (string, bool) {
	if len(s) > 32 {
		return "", false
	}
	var b strings.Builder
	for _, r := range strings.ToUpper(s) {
		switch {
		case r == '-' || r == ' ':
			continue
		case r < 128 && strings.IndexByte(CodeAlphabet, byte(r)) >= 0:
			b.WriteRune(r)
		default:
			return "", false
		}
	}
	if b.Len() != CodeLen {
		return "", false
	}
	return b.String(), true
}

// NewUUID returns a random (version 4) UUID string.
func NewUUID() string {
	b := make([]byte, 16)
	if _, err := rand.Read(b); err != nil {
		panic(err)
	}
	b[6] = (b[6] & 0x0f) | 0x40
	b[8] = (b[8] & 0x3f) | 0x80
	return fmt.Sprintf("%x-%x-%x-%x-%x", b[0:4], b[4:6], b[6:8], b[8:10], b[10:16])
}
