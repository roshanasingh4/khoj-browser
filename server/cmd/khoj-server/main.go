// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Command khoj-server is the self-hosted Khoj dashboard server.
//
//	khoj-server [serve] [flags]                 run the server (default)
//	khoj-server admin create --email ADDR       create an admin account
//	khoj-server admin reset-password --email ADDR
//	khoj-server backup FILE                     write a copy of the database
//	khoj-server healthcheck                     exit 0 if the server is healthy
//	khoj-server version
package main

import (
	"bufio"
	"context"
	"crypto/tls"
	"errors"
	"flag"
	"fmt"
	"io"
	"log/slog"
	"net"
	"net/http"
	"net/mail"
	"os"
	"os/signal"
	"strings"
	"syscall"
	"time"
	_ "time/tzdata" // the container image has no zoneinfo; TZ still works

	"golang.org/x/term"

	"github.com/roshanasingh4/khoj-browser/server/internal/auth"
	"github.com/roshanasingh4/khoj-browser/server/internal/config"
	"github.com/roshanasingh4/khoj-browser/server/internal/server"
	"github.com/roshanasingh4/khoj-browser/server/internal/store"
	"github.com/roshanasingh4/khoj-browser/server/internal/store/sqlite"
)

// version is set at build time with -ldflags "-X main.version=...".
var version = "dev"

func main() {
	if err := run(os.Args[1:]); err != nil {
		fmt.Fprintln(os.Stderr, "khoj-server:", err)
		os.Exit(1)
	}
}

const usage = `Usage:
  khoj-server [serve] [flags]                  run the dashboard server
  khoj-server admin create --email ADDR        create an admin account
  khoj-server admin reset-password --email ADDR
  khoj-server backup [--data-dir DIR] FILE     write a consistent copy of the database
  khoj-server healthcheck                      exit 0 if the local server is healthy
  khoj-server version

Passwords are read from the terminal, or from the first line of standard input.
Run "khoj-server serve -h" for server flags and environment variables.
`

func run(args []string) error {
	cmd := "serve"
	if len(args) > 0 && !strings.HasPrefix(args[0], "-") {
		cmd, args = args[0], args[1:]
	}
	switch cmd {
	case "serve":
		return serve(args)
	case "admin":
		return admin(args)
	case "backup":
		return backup(args)
	case "healthcheck":
		return healthcheck(args)
	case "version":
		fmt.Println("khoj-server", version)
		return nil
	case "help":
		fmt.Print(usage)
		return nil
	}
	fmt.Fprint(os.Stderr, usage)
	return fmt.Errorf("unknown command %q", cmd)
}

func newFlags(name string) (*config.Config, *flag.FlagSet) {
	fs := flag.NewFlagSet(name, flag.ContinueOnError)
	return config.RegisterFlags(fs, os.Getenv), fs
}

func newLogger(level string) *slog.Logger {
	var l slog.Level
	_ = l.UnmarshalText([]byte(level))
	return slog.New(slog.NewTextHandler(os.Stderr, &slog.HandlerOptions{Level: l}))
}

func openStore(ctx context.Context, cfg *config.Config) (*sqlite.DB, error) {
	if err := os.MkdirAll(cfg.DataDir, 0o700); err != nil {
		return nil, err
	}
	return sqlite.Open(ctx, cfg.DBPath())
}

func serve(args []string) error {
	cfg, fs := newFlags("serve")
	if err := fs.Parse(args); err != nil {
		return err
	}
	if fs.NArg() > 0 {
		return fmt.Errorf("unexpected argument %q", fs.Arg(0))
	}
	if err := cfg.Validate(); err != nil {
		return err
	}
	log := newLogger(cfg.LogLevel)
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	st, err := openStore(ctx, cfg)
	if err != nil {
		return fmt.Errorf("open database: %w", err)
	}
	defer st.Close()
	return server.Run(ctx, *cfg, st, log, version)
}

func admin(args []string) error {
	if len(args) == 0 || (args[0] != "create" && args[0] != "reset-password") {
		return errors.New("usage: khoj-server admin create|reset-password --email ADDR")
	}
	sub := args[0]
	cfg, fs := newFlags("admin " + sub)
	email := fs.String("email", "", "email address of the account")
	if err := fs.Parse(args[1:]); err != nil {
		return err
	}
	if err := cfg.Validate(); err != nil {
		return err
	}
	addr := strings.ToLower(strings.TrimSpace(*email))
	if a, err := mail.ParseAddress(addr); err != nil || a.Address != addr || len(addr) > 254 {
		return errors.New("--email must be a valid email address")
	}
	ctx := context.Background()
	st, err := openStore(ctx, cfg)
	if err != nil {
		return err
	}
	defer st.Close()
	var existing store.User
	if sub == "reset-password" {
		if existing, err = st.UserByEmail(ctx, addr); err != nil {
			return fmt.Errorf("no account %s", addr)
		}
	}
	pw, err := readPassword()
	if err != nil {
		return err
	}
	if err := auth.CheckPasswordPolicy(pw); err != nil {
		return fmt.Errorf("password must have %d to %d characters", auth.MinPasswordLen, auth.MaxPasswordLen)
	}
	hash, err := auth.HashPassword(pw)
	if err != nil {
		return err
	}
	now := time.Now()
	if sub == "create" {
		if _, err := st.CreateUser(ctx, addr, hash, store.RoleAdmin, now); err != nil {
			if errors.Is(err, store.ErrDuplicate) {
				return fmt.Errorf("an account %s already exists; use 'admin reset-password'", addr)
			}
			return err
		}
		_ = st.AddAudit(ctx, store.AuditEntry{At: now, Actor: "command line", Action: "setup.admin", Detail: addr})
		fmt.Fprintln(os.Stderr, "Admin account created for", addr)
		return nil
	}
	if err := st.SetPassword(ctx, existing.ID, hash); err != nil {
		return err
	}
	if err := st.DeleteUserSessions(ctx, existing.ID, nil); err != nil {
		return err
	}
	_ = st.AddAudit(ctx, store.AuditEntry{At: now, Actor: "command line", Action: "account.password", Detail: addr})
	fmt.Fprintln(os.Stderr, "Password reset for", addr, "and all of its sessions signed out")
	return nil
}

// readPassword prompts twice on a terminal, or reads one line from stdin.
func readPassword() (string, error) {
	fd := int(os.Stdin.Fd())
	if term.IsTerminal(fd) {
		fmt.Fprint(os.Stderr, "Password: ")
		a, err := term.ReadPassword(fd)
		fmt.Fprintln(os.Stderr)
		if err != nil {
			return "", err
		}
		fmt.Fprint(os.Stderr, "Type it again: ")
		b, err := term.ReadPassword(fd)
		fmt.Fprintln(os.Stderr)
		if err != nil {
			return "", err
		}
		if string(a) != string(b) {
			return "", errors.New("the passwords do not match")
		}
		return string(a), nil
	}
	line, err := bufio.NewReader(io.LimitReader(os.Stdin, 1024)).ReadString('\n')
	if err != nil && !errors.Is(err, io.EOF) {
		return "", err
	}
	return strings.TrimRight(line, "\r\n"), nil
}

func backup(args []string) error {
	cfg, fs := newFlags("backup")
	if err := fs.Parse(args); err != nil {
		return err
	}
	if fs.NArg() != 1 {
		return errors.New("usage: khoj-server backup [--data-dir DIR] FILE")
	}
	if err := cfg.Validate(); err != nil {
		return err
	}
	if _, err := os.Stat(cfg.DBPath()); err != nil {
		return fmt.Errorf("no database at %s", cfg.DBPath())
	}
	ctx := context.Background()
	st, err := sqlite.Open(ctx, cfg.DBPath())
	if err != nil {
		return err
	}
	defer st.Close()
	if err := st.Backup(ctx, fs.Arg(0)); err != nil {
		return err
	}
	_ = os.Chmod(fs.Arg(0), 0o600)
	fmt.Fprintln(os.Stderr, "Backup written to", fs.Arg(0))
	return nil
}

func healthcheck(args []string) error {
	cfg, fs := newFlags("healthcheck")
	if err := fs.Parse(args); err != nil {
		return err
	}
	host, port, err := net.SplitHostPort(cfg.Listen)
	if err != nil {
		return err
	}
	if host == "" || host == "0.0.0.0" || host == "::" {
		host = "127.0.0.1"
	}
	scheme := "http"
	tr := &http.Transport{Proxy: nil}
	if cfg.TLSCert != "" {
		scheme = "https"
		// Liveness check over loopback only; the certificate is for the
		// public name, not 127.0.0.1.
		tr.TLSClientConfig = &tls.Config{InsecureSkipVerify: true} //nolint:gosec
	}
	c := &http.Client{Timeout: 3 * time.Second, Transport: tr}
	resp, err := c.Get(scheme + "://" + net.JoinHostPort(host, port) + "/healthz")
	if err != nil {
		return err
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		return fmt.Errorf("unhealthy: %s", resp.Status)
	}
	return nil
}
