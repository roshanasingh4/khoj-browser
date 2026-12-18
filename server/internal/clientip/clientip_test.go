// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package clientip

import (
	"crypto/tls"
	"net/http/httptest"
	"testing"
)

func TestIP(t *testing.T) {
	r, err := New("10.0.0.0/8, 192.0.2.1")
	if err != nil {
		t.Fatal(err)
	}
	tests := []struct {
		name, remote, xff, want string
	}{
		{"direct client", "203.0.113.5:1234", "", "203.0.113.5"},
		{"untrusted peer cannot spoof", "203.0.113.5:1234", "1.2.3.4", "203.0.113.5"},
		{"trusted proxy", "10.1.2.3:80", "198.51.100.9", "198.51.100.9"},
		{"chain of trusted proxies", "192.0.2.1:80", "198.51.100.9, 10.0.0.7", "198.51.100.9"},
		{"spoofed left-most entry ignored", "10.1.2.3:80", "6.6.6.6, 198.51.100.9", "198.51.100.9"},
		{"garbage header", "10.1.2.3:80", "not-an-ip", "10.1.2.3"},
		{"ipv6 client", "[2001:db8::1]:443", "", "2001:db8::1"},
		{"ipv4-mapped proxy", "[::ffff:10.0.0.1]:80", "198.51.100.9", "198.51.100.9"},
	}
	for _, tc := range tests {
		t.Run(tc.name, func(t *testing.T) {
			req := httptest.NewRequest("GET", "/", nil)
			req.RemoteAddr = tc.remote
			if tc.xff != "" {
				req.Header.Set("X-Forwarded-For", tc.xff)
			}
			if got := r.IP(req); got != tc.want {
				t.Errorf("IP = %q, want %q", got, tc.want)
			}
		})
	}
	if _, err := New("not-an-ip"); err == nil {
		t.Error("bad proxy list accepted")
	}
}

func TestIsHTTPS(t *testing.T) {
	r, _ := New("10.0.0.1")
	req := httptest.NewRequest("GET", "/", nil)
	req.RemoteAddr = "10.0.0.1:80"
	req.Header.Set("X-Forwarded-Proto", "https")
	if !r.IsHTTPS(req) {
		t.Error("trusted proxy's X-Forwarded-Proto ignored")
	}
	req.RemoteAddr = "203.0.113.5:80"
	if r.IsHTTPS(req) {
		t.Error("untrusted X-Forwarded-Proto believed")
	}
	req.TLS = &tls.ConnectionState{}
	if !r.IsHTTPS(req) {
		t.Error("direct TLS not detected")
	}
}
