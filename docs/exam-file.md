# The exam file (`.khojexam`)

An exam file tells Khoj's exam mode ([ADR 0025](adr/0025-exam-mode.md))
which test to open, which sites the test needs, how long it lasts and how
to end it early. Teachers normally make one on `khoj://exam` ("Make an exam
file"), which builds the file in the page and saves it as a download. This
page describes the format for people who want to make files by hand or with
their own tools, and for test sites that want to check the exam key.

## Example

```json
{
  "khojExam": 1,
  "title": "Class 9 Maths: unit test",
  "startUrl": "https://tests.example.in/maths/9",
  "allowedSites": [
    "forms.example.in",
    "*.examplecdn.com"
  ],
  "durationMinutes": 45,
  "quitCode": {
    "algorithm": "PBKDF2-SHA256",
    "iterations": 200000,
    "salt": "xb2ZutLLl57Yc/vzKV/Pog==",
    "hash": "XQRhKgmyakIZa2CBMBw8ueFw0BAtmmYdItj9j/Pcy2M="
  },
  "allowPrinting": false,
  "clearSiteData": true
}
```

## The file

A UTF-8 JSON object of at most 64 KiB, with no byte order mark. Khoj refuses
the whole file if anything is wrong; it never guesses.

| Key | Required | Value |
|---|---|---|
| `khojExam` | Yes | The format version: `1`. |
| `title` | Yes | Shown on the exam page. Runs of spaces become one space; 1 to 120 characters after that. |
| `startUrl` | Yes | The page the test starts on. Must be `https`, with a host name and no user name or password; at most 2048 characters. Its host is always allowed. |
| `allowedSites` | No | Up to 100 more sites. `forms.example.in` allows that host only; `*.example.in` allows `example.in` and every subdomain. No schemes, paths, ports or IP addresses. |
| `durationMinutes` | One of these two | Whole minutes from the start, 5 to 300. |
| `endTime` | One of these two | A fixed end in UTC, written `YYYY-MM-DDTHH:MM:SSZ`, for example `2027-03-04T05:30:00Z` (11:00 in India). A file whose end time has passed cannot be started. |
| `quitCode` | Yes | The quit code, hashed (below). |
| `allowPrinting` | No | `true` or `false`. Default `false`. |
| `clearSiteData` | No | `true` or `false`. Default `true`: at the end, cookies, site storage and cache of the exam's sites are cleared. |

Any other key is refused, so a file made for a later version is not
half understood. If both `durationMinutes` and `endTime` are given, the exam
ends at whichever comes first. An exam never runs longer than 300 minutes
from its start.

List every site the test loads in its pages and frames: sign-in pages,
content delivery networks, video hosts. Khoj blocks the rest, and the
student sees "This site is not part of the exam". Try the file on one device
before the test.

## The quit code

The quit code ends an exam early. It is never stored, only this:

| Key | Value |
|---|---|
| `algorithm` | `"PBKDF2-SHA256"` |
| `iterations` | 100000 to 2000000. `khoj://exam` uses 200000. |
| `salt` | 16 to 64 random bytes, base64. |
| `hash` | PBKDF2-HMAC-SHA256 of the code's UTF-8 bytes, exactly as typed, with that salt and iteration count: 32 bytes, base64. |

To make one by hand (Python 3):

```python
import base64, hashlib, os
code = "your quit code"
salt = os.urandom(16)
hash = hashlib.pbkdf2_hmac("sha256", code.encode("utf-8"), salt, 200000)
print(base64.b64encode(salt).decode(), base64.b64encode(hash).decode())
```

After 5 wrong codes in a row, Khoj waits 30 seconds before the next try,
doubling up to 10 minutes. The guardian PIN, if the device has one, also
ends an exam.

## The config key and the exam key header

The **config key** is the lower-case hex SHA-256 of the exact bytes of the
file. `khoj://exam` shows it after saving and before starting. Any change to
the file, even a space, gives a different key.

While an exam runs, every page request (the main page of a tab, and each
redirect) to an `https` address on the exam's sites carries:

```
X-Khoj-Exam-Key: <lower-case hex SHA-256 of (address + config key)>
```

The address is the full URL the browser asked for, without its `#fragment`,
in its normal form (lower-case scheme and host, no default port), for
example `https://tests.example.in/maths/9?part=2`. The config key is
appended as text. A test site rebuilds the address from its own public
origin and the request's path and query, and compares.

Node.js:

```js
const crypto = require('node:crypto');
const fs = require('node:fs');

const configKey = crypto.createHash('sha256')
    .update(fs.readFileSync('class-9-maths-unit-test.khojexam')).digest('hex');
const ORIGIN = 'https://tests.example.in';  // As the students' browsers see it.

function isKhojExam(req) {
  const address = ORIGIN + req.url;  // Path and query as requested.
  const want = crypto.createHash('sha256')
      .update(address + configKey).digest('hex');
  const got = String(req.headers['x-khoj-exam-key'] || '');
  return got.length === want.length &&
      crypto.timingSafeEqual(Buffer.from(got), Buffer.from(want));
}
```

Python:

```python
import hashlib, hmac

with open("class-9-maths-unit-test.khojexam", "rb") as f:
    config_key = hashlib.sha256(f.read()).hexdigest()
ORIGIN = "https://tests.example.in"

def is_khoj_exam(path_and_query: str, header: str) -> bool:
    want = hashlib.sha256((ORIGIN + path_and_query + config_key).encode()).hexdigest()
    return hmac.compare_digest(want, header or "")
```

Behind a proxy or load balancer, use the address the students' browsers
used, not the internal one.

What the header proves, and what it does not:

- It shows that the request came from a browser that has this exact exam
  file and builds the key for this address. Khoj sends it only in exam mode
  and only to the exam's sites.
- Anyone who has the file can compute the key, so it is not a secret. In a
  lab where the teacher starts the file and students never get it, it is
  good evidence that the test is open in Khoj's exam mode. When students
  start the file themselves, treat it as a check against honest mistakes
  (the wrong browser, exam mode not started), not as proof against a
  student who writes a tool to add the header.
- It is sent on page requests only, not on images, scripts or `fetch`
  calls from the page.
- It names no student and no device.

## Files Khoj keeps

While an exam runs, `<user data dir>/Khoj Guardian/exam.json` holds the
exam file, when it started, when it ends and how many times Khoj was left,
and `<user data dir>/Khoj Guardian/managed/zz-exam.json` holds the exam's
browser policies. Both are deleted when the exam ends. Nothing about the
exam is sent anywhere by Khoj.
