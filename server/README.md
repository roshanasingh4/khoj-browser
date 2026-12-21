# Khoj dashboard server

`khoj-server` is the self-hosted dashboard for [Khoj Browser](../README.md). A school or a family runs it on their own computer or server, links students' Khoj browsers to it, and sees how much time each student spent learning, by subject and by day.

Khoj runs no server of its own. There is no Khoj cloud: you run this, and the data stays with you.

It is one static binary with SQLite built in. There is nothing else to install.

## What it receives, and what it never receives

A linked browser sends **daily totals only**, as described in [docs/dashboard-protocol.md](../docs/dashboard-protocol.md):

- minutes of learning per subject per day (NCERT subjects, Classes 6 to 12), and
- the number of pages the family filter blocked that day.

It **never** sends website addresses, page titles, searches, browsing history, screenshots or anything a student types. The server has no way to ask for them.

The one exception is a **website request**. If a guardian blocked a site in `khoj://guardian` and the student needs it, the student can tap *Ask my guardian* on the block page and send a request. The dashboard then receives that site's name (for example `www.example.com`, never the full address), the time, and an optional note of up to 140 characters. Nothing is sent unless the student sends it.

If teachers use **class sessions** (below), linked browsers also ask the dashboard for their group's current lesson and school time, every minute during school time and every 10 minutes otherwise. They send only their device token. The server answers and keeps no record of the request: these requests are logged only at debug level, and the request log never names a browser.

The server also keeps as little as possible about children:

- A student is known only by a **nickname** the admin chooses (for example "Ravi" or "Roll 14"). Full names, emails and dates of birth are not needed and are not asked for.
- The browser suggests a computer name (for example "Ravi's laptop"), which the guardian can change before linking.
- Client IP addresses are held **in memory only**, for a few minutes, to rate-limit sign-in and linking attempts. They are not logged or stored.
- Daily totals older than the retention period (400 days by default) are deleted automatically every day.
- Website requests are deleted 30 days after they were made, whatever the retention period.
- Ended class sessions are deleted after 30 days.
- Removing a browser, or unlinking it from `khoj://guardian`, deletes it and all of its data.

Accounts (admins, teachers and guardians) are stored with an email and an argon2id password hash.

## Quick start

### With the binary

Download `khoj-server` for your system from the [releases page](https://github.com/roshanasingh4/khoj-browser/releases) (tags named `server-v*`) and check it against `SHA256SUMS`. Then:

```sh
./khoj-server
```

The server listens on port 8080 and keeps its database in `./data`. On first start it prints a **one-time setup link**:

```
level=WARN msg="no admin account yet: open this one-time link ..." setup_url="http://localhost:8080/setup?token=..."
```

Open it to create the first admin account. The link stops working once an admin exists. You can create the admin from the command line instead:

```sh
./khoj-server admin create --email you@yourschool.in
```

Browsers only link to a dashboard over **HTTPS** (plain `http://` works only for `localhost`, for testing). Put the server behind a reverse proxy that handles HTTPS, such as Caddy or nginx, or use the built-in TLS support (`--tls-cert`, `--tls-key`).

### With Docker and automatic HTTPS

[`compose.yaml`](compose.yaml) runs the server behind [Caddy](https://caddyserver.com), which gets and renews a certificate automatically. Point a domain name at the machine, open ports 80 and 443, then:

```sh
cd server
KHOJ_DOMAIN=khoj.yourschool.in docker compose up -d
docker compose logs khoj    # shows the one-time setup link
```

To create the admin from the command line instead:

```sh
docker compose exec khoj khoj-server admin create --email you@yourschool.in
```

The image is built on a distroless base, runs as a non-root user, keeps its data in the `/data` volume and has a built-in health check (`khoj-server healthcheck`).

## Using the dashboard

1. **Create a group** for a class or a family.
2. **Link browsers.** On the group page choose *Link a browser*, type the student's nickname and create a pairing code (for example `K7MX-3QPA`). A code works once, within 24 hours. On the student's computer, open `khoj://guardian` in Khoj, find *School or family dashboard*, enter the dashboard address and the code, and choose *Link*.
3. **Invite teachers and guardians.** On *People*, create an invitation link (no email is sent; copy the link and share it privately). Links work once and expire after 7 days. A **viewer** sees only the groups they are added to. An **admin** manages everything.
4. **Look at the data.** Each group shows learning time by subject and by day for the last 7 or 30 days, and each linked browser has its own page. Charts have a table view for screen readers. *Export CSV* downloads `date, device_nickname, subject, minutes, blocked_count`.

5. **Answer website requests.** Pending requests appear on the group page and on the student's page. Choose *Allow today*, *Always allow* or *Say no*; the browser picks up the answer within a few minutes. Anyone who can see the group (admins, and the teachers and guardians added to it) can answer. The guardian can review and remove allowed sites at `khoj://guardian` on the student's computer.
6. **Class sessions and school time.** *Class sessions* on a group page starts a lesson now: a title, the sites the lesson needs (`example.com` or `*.example.com`, one per line), whether Khoj's learning sites stay open, and how long (10 to 240 minutes) or until when. Linked browsers in the group then open only those sites until the lesson ends or you choose *End now*. On the same page, *School time* sets up to two time ranges per weekday and the group's own sites; during school time browsers open only learning sites and those sites. Times are in the time zone shown (from `TZ`, or `Asia/Kolkata`). Browsers that can reach the dashboard follow a new lesson within about a minute during school time and within 10 minutes otherwise; they keep the last answer, so school time works offline. Teachers never see students' screens or tabs ([ADR 0026](../docs/adr/0026-classroom-sessions.md)).
7. **Weekly summary.** *Weekly summary* on a group page shows, for each student, the last 7 days: total learning time, time by subject, the change from the week before, and recent website requests. It prints cleanly (*Print*) for a parent meeting or a notice board. It uses only the daily totals the dashboard already has.

The dashboard works in English and Hindi, follows the browser's language by default, and works without JavaScript.

Admin actions, and browsers linking and unlinking, are recorded in the **audit log**.

## Configuration

Every setting can be given as a flag or an environment variable. Flags win.

| Flag | Environment variable | Default | Meaning |
|---|---|---|---|
| `--listen` | `KHOJ_LISTEN` | `:8080` | Address and port to listen on. |
| `--data-dir` | `KHOJ_DATA_DIR` | `./data` | Directory for the database (`khoj.db`). |
| `--base-url` | `KHOJ_BASE_URL` | (from the request) | Public address, for example `https://khoj.yourschool.in`. Used in invitation links and pairing instructions. Set it in production. |
| `--trusted-proxies` | `KHOJ_TRUSTED_PROXIES` | (none) | Comma-separated IPs or CIDRs of reverse proxies whose `X-Forwarded-For` and `X-Forwarded-Proto` headers are trusted. |
| `--tls-cert`, `--tls-key` | `KHOJ_TLS_CERT`, `KHOJ_TLS_KEY` | (none) | Serve HTTPS directly with this certificate and key. |
| `--secure-cookies` | `KHOJ_SECURE_COOKIES` | `auto` | `auto` marks cookies Secure when the request came over HTTPS (directly or through a trusted proxy). `true` or `false` forces it. |
| `--log-level` | `KHOJ_LOG_LEVEL` | `info` | `debug`, `info`, `warn` or `error`. |
| | `TZ` | system | Time zone used for "last 7 days" and times shown on the dashboard, for example `Asia/Kolkata`. New school times use it too (`Asia/Kolkata` if it is not set). |

In the dashboard, admins can change under *Settings*:

- **Dashboard name**, shown to guardians when they link a browser (`server_name` in the protocol).
- **Keep data for** (default 400 days, 30 to 3650). A daily job deletes older daily totals, expired sessions, pairing codes and invitations, and old audit entries.
- **Report every** (default 6 hours, 1 to 24): how often browsers send their totals.

## Backups

All data is in one SQLite file, `khoj.db` in the data directory.

- **While the server runs**, write a consistent copy with:

  ```sh
  khoj-server backup --data-dir ./data /backups/khoj-$(date +%F).db
  # Docker:
  docker compose exec khoj khoj-server backup /data/backup.db
  ```

  This uses SQLite's `VACUUM INTO`, so the copy is complete and compact.
- **Or stop the server** and copy `khoj.db`. Do not copy the file of a running server with `cp`; the copy may be incomplete.

To restore, stop the server, replace `khoj.db` with the backup (and delete any `khoj.db-wal` and `khoj.db-shm` next to it), and start the server.

Backups contain children's learning data and account password hashes: keep them as private as the server.

## Upgrading

1. Make a backup.
2. Replace the binary (or `docker compose pull && docker compose up -d --build`).
3. Start the server. Database changes are applied automatically on start. A newer database cannot be opened by an older server, so keep the backup if you may need to roll back.

## Security notes

- Passwords are hashed with argon2id (64 MiB, 2 passes). Sign-in is rate limited per account and per address.
- Sessions are random tokens; only their SHA-256 is stored. Cookies are `HttpOnly`, `SameSite=Lax` and, over HTTPS, `Secure` with the `__Host-` prefix. Sessions end after 12 hours idle or 7 days at most. *Account* has *Sign out everywhere*.
- Every form is protected with a CSRF token, and cross-site form posts are refused.
- Pages are served with a strict Content Security Policy (no inline scripts or styles), `frame-ancestors 'none'`, `Referrer-Policy: no-referrer`, `nosniff`, and HSTS over HTTPS.
- Device tokens, pairing codes, invitation links and session tokens are stored only as SHA-256 hashes. A leaked database does not let anyone report as a device or sign in.
- The log never contains tokens, codes or passwords, with one exception: the first-run setup link, which works only until the first admin exists.
- The database file is created readable by the server's user only.
- Forgot a password? An admin can delete the account and send a new invitation, or on the server run `khoj-server admin reset-password --email ...`.

Report security problems privately, as described in [SECURITY.md](../SECURITY.md).

## Development

```sh
cd server
go test -race ./...
go run ./cmd/khoj-server --data-dir /tmp/khoj
```

Storage is behind the `store.Store` interface (`internal/store`); SQLite (`internal/store/sqlite`) is the only implementation today. Schema migrations live in `internal/store/sqlite/migrations` and are embedded in the binary.

---

## हिन्दी में शुरुआत

`khoj-server` Khoj Browser का डैशबोर्ड है, जिसे स्कूल या परिवार खुद अपने कंप्यूटर या सर्वर पर चलाते हैं। Khoj का अपना कोई सर्वर नहीं है: डेटा आपके पास ही रहता है।

**डैशबोर्ड क्या पाता है:** केवल रोज़ के कुल आंकड़े, यानी हर विषय में पढ़ाई के मिनट और ब्लॉक हुए पेजों की संख्या। यह कभी भी वेबसाइटें, खोजें या ब्राउज़िंग इतिहास नहीं पाता। छात्र की पहचान केवल एक उपनाम से होती है, जिसे एडमिन चुनते हैं।

**शुरू करने के लिए:**

1. रिलीज़ पेज से अपने सिस्टम के लिए `khoj-server` डाउनलोड करें और चलाएं: `./khoj-server`
2. पहली बार चलाने पर लॉग में एक सेटअप लिंक छपता है। उसे खोलकर पहला एडमिन खाता बनाएं। या कमांड चलाएं: `./khoj-server admin create --email aap@school.in`
3. ब्राउज़र केवल HTTPS पते से जुड़ते हैं। सबसे आसान तरीका Docker है, जो Caddy से अपने आप HTTPS सर्टिफ़िकेट लेता है:

   ```sh
   cd server
   KHOJ_DOMAIN=khoj.aapkaschool.in docker compose up -d
   docker compose logs khoj
   ```

4. डैशबोर्ड में एक **समूह** (कक्षा या परिवार) बनाएं, फिर *ब्राउज़र जोड़ें* से हर छात्र के लिए **पेयरिंग कोड** बनाएं। कोड एक ही बार, 24 घंटे के अंदर काम करता है।
5. छात्र के कंप्यूटर पर Khoj में `khoj://guardian` खोलें, "स्कूल या परिवार डैशबोर्ड" में डैशबोर्ड का पता और कोड लिखें, और "जोड़ें" चुनें।
6. शिक्षकों और अभिभावकों को *लोग* पेज से आमंत्रण लिंक भेजें। वे केवल वही समूह देख पाएंगे जिनमें उन्हें जोड़ा गया है।

**बैकअप:** सर्वर चलते हुए `khoj-server backup /backups/khoj.db` चलाएं, या सर्वर बंद करके `data/khoj.db` फ़ाइल कॉपी करें। बैकअप को भी सर्वर जितना ही सुरक्षित रखें, क्योंकि उसमें बच्चों की पढ़ाई का डेटा होता है।
