# 0012. Learning time is classified on the device against NCERT

Status: Accepted, 2026-12

## Context

To show learning time by subject and topic, pages must be classified. Cloud AI would see students' browsing; large local models are too heavy for 4 GB school computers.

## Decision

A small taxonomy of learning sites and NCERT subjects and topics (with English and Hindi keywords) ships inside the browser. Pages are matched by site and by whole-word keywords in the title and address. Mixed sites such as YouTube need a stronger match. A Python reference implementation and shared test cases keep the algorithm honest. The student sees the result at `khoj://learning` and can correct any site. No quizzes for now.

## Consequences

- Works offline, costs nothing and sends nothing.
- Keyword matching is approximate; the student can correct it, and the taxonomy can grow.
