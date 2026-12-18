// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Package auth holds the server's credential primitives: argon2id password
// hashing, random tokens, pairing codes and their hashes.
package auth

import (
	"crypto/rand"
	"crypto/subtle"
	"encoding/base64"
	"errors"
	"fmt"
	"strings"
	"unicode/utf8"

	"golang.org/x/crypto/argon2"
)

// Argon2id parameters. 64 MiB, 2 passes, 2 lanes is above the OWASP minimum
// and takes well under a second on a small school server. Hashing is gated
// by a semaphore so a burst of logins cannot exhaust memory.
const (
	argonMemoryKiB = 64 * 1024
	argonTime      = 2
	argonThreads   = 2
	argonKeyLen    = 32
	argonSaltLen   = 16

	// MinPasswordLen and MaxPasswordLen bound passwords, in characters
	// and bytes respectively.
	MinPasswordLen = 10
	MaxPasswordLen = 256

	maxConcurrentHashes = 4
)

var hashSem = make(chan struct{}, maxConcurrentHashes)

// Params controls argon2id cost. Tests use cheaper params.
type Params struct {
	MemoryKiB uint32
	Time      uint32
	Threads   uint8
}

// DefaultParams are the production argon2id parameters.
var DefaultParams = Params{MemoryKiB: argonMemoryKiB, Time: argonTime, Threads: argonThreads}

// CurrentParams is used for new hashes. It is a variable so tests can make
// hashing fast; production code must not change it.
var CurrentParams = DefaultParams

// ErrPasswordTooShort and ErrPasswordTooLong are returned by CheckPasswordPolicy.
var (
	ErrPasswordTooShort = errors.New("password too short")
	ErrPasswordTooLong  = errors.New("password too long")
)

// CheckPasswordPolicy validates a new password's length.
func CheckPasswordPolicy(pw string) error {
	if len(pw) > MaxPasswordLen {
		return ErrPasswordTooLong
	}
	if utf8.RuneCountInString(pw) < MinPasswordLen {
		return ErrPasswordTooShort
	}
	return nil
}

func derive(pw string, salt []byte, p Params) []byte {
	hashSem <- struct{}{}
	defer func() { <-hashSem }()
	return argon2.IDKey([]byte(pw), salt, p.Time, p.MemoryKiB, p.Threads, argonKeyLen)
}

// HashPassword returns a PHC-format argon2id hash of pw.
func HashPassword(pw string) (string, error) {
	if len(pw) > MaxPasswordLen {
		return "", ErrPasswordTooLong
	}
	salt := make([]byte, argonSaltLen)
	if _, err := rand.Read(salt); err != nil {
		return "", err
	}
	p := CurrentParams
	key := derive(pw, salt, p)
	b64 := base64.RawStdEncoding
	return fmt.Sprintf("$argon2id$v=%d$m=%d,t=%d,p=%d$%s$%s",
		argon2.Version, p.MemoryKiB, p.Time, p.Threads, b64.EncodeToString(salt), b64.EncodeToString(key)), nil
}

// VerifyPassword reports whether pw matches the encoded hash. It runs in
// time independent of where a mismatch occurs.
func VerifyPassword(encoded, pw string) bool {
	if len(pw) > MaxPasswordLen {
		return false
	}
	p, salt, key, err := parseHash(encoded)
	if err != nil {
		return false
	}
	got := derive(pw, salt, p)
	return subtle.ConstantTimeCompare(got, key) == 1
}

// NeedsRehash reports whether encoded uses parameters other than CurrentParams.
func NeedsRehash(encoded string) bool {
	p, _, _, err := parseHash(encoded)
	return err != nil || p != CurrentParams
}

// dummyHash is verified against when an account does not exist, so that
// login takes the same time whether or not the email is known.
var dummyHash string

// BurnTime performs one password verification against a fixed hash.
func BurnTime(pw string) {
	if dummyHash == "" {
		dummyHash, _ = HashPassword("khoj-dummy-password-for-timing")
	}
	VerifyPassword(dummyHash, pw)
}

func parseHash(s string) (Params, []byte, []byte, error) {
	var p Params
	parts := strings.Split(s, "$")
	if len(parts) != 6 || parts[1] != "argon2id" {
		return p, nil, nil, errors.New("not an argon2id hash")
	}
	var v int
	if _, err := fmt.Sscanf(parts[2], "v=%d", &v); err != nil || v != argon2.Version {
		return p, nil, nil, errors.New("unsupported argon2 version")
	}
	if _, err := fmt.Sscanf(parts[3], "m=%d,t=%d,p=%d", &p.MemoryKiB, &p.Time, &p.Threads); err != nil {
		return p, nil, nil, err
	}
	if p.MemoryKiB == 0 || p.MemoryKiB > 1<<21 || p.Time == 0 || p.Time > 16 || p.Threads == 0 {
		return p, nil, nil, errors.New("argon2 parameters out of range")
	}
	b64 := base64.RawStdEncoding
	salt, err := b64.DecodeString(parts[4])
	if err != nil || len(salt) < 8 {
		return p, nil, nil, errors.New("bad salt")
	}
	key, err := b64.DecodeString(parts[5])
	if err != nil || len(key) != argonKeyLen {
		return p, nil, nil, errors.New("bad key")
	}
	return p, salt, key, nil
}
