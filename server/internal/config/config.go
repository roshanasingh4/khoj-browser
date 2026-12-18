// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Package config reads server settings from flags and environment variables.
// A flag, when given, overrides the matching environment variable.
package config

import (
	"errors"
	"flag"
	"fmt"
	"net/url"
	"path/filepath"
	"strconv"
	"strings"
)

// Config is the server's start-up configuration.
type Config struct {
	Listen         string // KHOJ_LISTEN, default ":8080"
	DataDir        string // KHOJ_DATA_DIR, default "./data"
	BaseURL        string // KHOJ_BASE_URL, public URL such as https://khoj.school.example
	TrustedProxies string // KHOJ_TRUSTED_PROXIES, comma-separated IPs or CIDRs
	TLSCert        string // KHOJ_TLS_CERT
	TLSKey         string // KHOJ_TLS_KEY
	// SecureCookies is "auto" (Secure when the request arrived over
	// HTTPS, directly or via a trusted proxy), "true" or "false".
	SecureCookies string // KHOJ_SECURE_COOKIES
	LogLevel      string // KHOJ_LOG_LEVEL: debug, info, warn, error
}

// DBPath is the SQLite database file.
func (c Config) DBPath() string { return filepath.Join(c.DataDir, "khoj.db") }

// TLS reports whether built-in TLS is configured.
func (c Config) TLS() bool { return c.TLSCert != "" }

// RegisterFlags adds the server flags to fs, with defaults from getenv.
func RegisterFlags(fs *flag.FlagSet, getenv func(string) string) *Config {
	env := func(k, def string) string {
		if v := getenv(k); v != "" {
			return v
		}
		return def
	}
	c := &Config{}
	fs.StringVar(&c.Listen, "listen", env("KHOJ_LISTEN", ":8080"), "address to listen on (KHOJ_LISTEN)")
	fs.StringVar(&c.DataDir, "data-dir", env("KHOJ_DATA_DIR", "./data"), "directory for the database (KHOJ_DATA_DIR)")
	fs.StringVar(&c.BaseURL, "base-url", env("KHOJ_BASE_URL", ""), "public URL of this server, e.g. https://khoj.example.org (KHOJ_BASE_URL)")
	fs.StringVar(&c.TrustedProxies, "trusted-proxies", env("KHOJ_TRUSTED_PROXIES", ""), "comma-separated reverse proxy IPs or CIDRs (KHOJ_TRUSTED_PROXIES)")
	fs.StringVar(&c.TLSCert, "tls-cert", env("KHOJ_TLS_CERT", ""), "TLS certificate file for built-in HTTPS (KHOJ_TLS_CERT)")
	fs.StringVar(&c.TLSKey, "tls-key", env("KHOJ_TLS_KEY", ""), "TLS key file for built-in HTTPS (KHOJ_TLS_KEY)")
	fs.StringVar(&c.SecureCookies, "secure-cookies", env("KHOJ_SECURE_COOKIES", "auto"), "auto, true or false (KHOJ_SECURE_COOKIES)")
	fs.StringVar(&c.LogLevel, "log-level", env("KHOJ_LOG_LEVEL", "info"), "debug, info, warn or error (KHOJ_LOG_LEVEL)")
	return c
}

// Validate checks the configuration and normalizes BaseURL.
func (c *Config) Validate() error {
	if (c.TLSCert == "") != (c.TLSKey == "") {
		return errors.New("--tls-cert and --tls-key must be given together")
	}
	switch c.SecureCookies {
	case "auto", "true", "false":
	default:
		if b, err := strconv.ParseBool(c.SecureCookies); err == nil {
			c.SecureCookies = strconv.FormatBool(b)
		} else {
			return fmt.Errorf("KHOJ_SECURE_COOKIES must be auto, true or false, not %q", c.SecureCookies)
		}
	}
	switch c.LogLevel {
	case "debug", "info", "warn", "error":
	default:
		return fmt.Errorf("unknown log level %q", c.LogLevel)
	}
	if c.BaseURL != "" {
		u, err := url.Parse(c.BaseURL)
		if err != nil || (u.Scheme != "http" && u.Scheme != "https") || u.Host == "" || u.User != nil || u.RawQuery != "" || u.Fragment != "" {
			return fmt.Errorf("KHOJ_BASE_URL must be an absolute http(s) URL, not %q", c.BaseURL)
		}
		c.BaseURL = strings.TrimRight(u.String(), "/")
	}
	if c.DataDir == "" {
		return errors.New("data directory must not be empty")
	}
	return nil
}
