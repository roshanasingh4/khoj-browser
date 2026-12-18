// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package web

import (
	"fmt"
	"html"
	"html/template"
	"strings"
)

// Charts are drawn on the server, so the dashboard needs no JavaScript.
// They avoid a viewBox and use percentage coordinates instead, so labels
// render at their real CSS size on any screen width rather than shrinking
// with the chart. Colors come from CSS classes (static/style.css), which
// keeps light and dark themes in one place. Every chart is paired with a
// table in the page for screen readers and exact values.

type bar struct {
	Label string
	Value int
	Note  string // tooltip text
}

func esc(s string) string { return html.EscapeString(s) }

func pct(v, max int) float64 {
	if max <= 0 {
		return 0
	}
	return float64(v) / float64(max) * 100
}

// hbarChart draws a horizontal bar chart as a list: each row has an HTML
// label, a bar and an HTML value, so it reads naturally to screen readers.
func hbarChart(label string, items []bar, valueFmt func(int) string) template.HTML {
	max := 0
	for _, it := range items {
		if it.Value > max {
			max = it.Value
		}
	}
	var b strings.Builder
	fmt.Fprintf(&b, `<ul class="hbars" role="list" aria-label="%s">`, esc(label))
	for _, it := range items {
		w := pct(it.Value, max)
		if it.Value > 0 && w < 1 {
			w = 1
		}
		fmt.Fprintf(&b, `<li class="hbar"><span class="hbar-label">%s</span>`, esc(it.Label))
		fmt.Fprintf(&b, `<svg class="hbar-track" width="100%%" height="18" aria-hidden="true" focusable="false"><title>%s</title>`, esc(it.Note))
		if w > 0 {
			fmt.Fprintf(&b, `<rect class="chart-bar" x="0" y="0" width="%.2f%%" height="18" rx="3"/>`, w)
		}
		fmt.Fprintf(&b, `</svg><span class="hbar-value">%s</span></li>`, esc(valueFmt(it.Value)))
	}
	b.WriteString(`</ul>`)
	return template.HTML(b.String()) //nolint:gosec // all dynamic text is escaped
}

// columnChart draws one column per item, oldest on the left. It is made of
// a fixed-width tick column and a fluid plot, both in real pixels for text.
func columnChart(id, title, desc string, cols []bar, tickFmt func(int) string, labelEvery int) template.HTML {
	const (
		h      = 200 // total height
		top    = 10  // space above the plot
		plotH  = 160 // plot height
		tickW  = 52
		labelY = h - 8
	)
	max := 0
	for _, c := range cols {
		if c.Value > max {
			max = c.Value
		}
	}
	step := niceStep(max, 4)
	yMax := step * 4
	for yMax-step >= max && yMax > step {
		yMax -= step
	}
	var b strings.Builder
	b.WriteString(`<div class="colchart">`)
	// Y-axis tick labels.
	fmt.Fprintf(&b, `<svg class="colchart-ticks" width="%d" height="%d" aria-hidden="true" focusable="false"><svg y="%d" height="%d" width="100%%" overflow="visible">`, tickW, h, top, plotH)
	for v := 0; v <= yMax; v += step {
		fmt.Fprintf(&b, `<text class="chart-tick" x="%d" y="%.2f%%" text-anchor="end" dominant-baseline="central">%s</text>`,
			tickW-8, 100-pct(v, yMax), esc(tickFmt(v)))
	}
	b.WriteString(`</svg></svg>`)
	// Plot.
	fmt.Fprintf(&b, `<svg class="colchart-plot" id="%s" width="100%%" height="%d" role="img" aria-labelledby="%s-t %s-d">`, id, h, id, id)
	fmt.Fprintf(&b, `<title id="%s-t">%s</title><desc id="%s-d">%s</desc>`, id, esc(title), id, esc(desc))
	fmt.Fprintf(&b, `<svg y="%d" height="%d" width="100%%" overflow="visible">`, top, plotH)
	for v := 0; v <= yMax; v += step {
		cls := "chart-grid"
		if v == 0 {
			cls = "chart-axis"
		}
		y := 100 - pct(v, yMax)
		fmt.Fprintf(&b, `<line class="%s" x1="0" x2="100%%" y1="%.2f%%" y2="%.2f%%"/>`, cls, y, y)
	}
	n := len(cols)
	slot := 100.0
	if n > 0 {
		slot = 100.0 / float64(n)
	}
	bw := slot * 0.6
	for i, c := range cols {
		x := slot * float64(i)
		fmt.Fprintf(&b, `<g class="chart-col"><title>%s</title>`, esc(c.Note))
		fmt.Fprintf(&b, `<rect class="chart-hit" x="%.3f%%" y="0" width="%.3f%%" height="100%%"/>`, x, slot)
		if c.Value > 0 {
			ph := pct(c.Value, yMax)
			if ph < 1 {
				ph = 1
			}
			fmt.Fprintf(&b, `<rect class="chart-bar" x="%.3f%%" y="%.2f%%" width="%.3f%%" height="%.2f%%" rx="3"/>`,
				x+(slot-bw)/2, 100-ph, bw, ph)
		}
		b.WriteString(`</g>`)
	}
	b.WriteString(`</svg>`)
	for i, c := range cols {
		if labelEvery <= 1 || (n-1-i)%labelEvery == 0 {
			cls := "chart-tick"
			if labelEvery <= 1 && (n-1-i)%2 == 1 {
				cls += " chart-tick-minor" // hidden on narrow screens
			}
			fmt.Fprintf(&b, `<text class="%s" x="%.3f%%" y="%d" text-anchor="middle">%s</text>`,
				cls, slot*(float64(i)+0.5), labelY, esc(c.Label))
		}
	}
	b.WriteString(`</svg></div>`)
	return template.HTML(b.String()) //nolint:gosec // all dynamic text is escaped
}

// niceStep returns a round tick step (minutes) so that n steps cover max.
// Steps of an hour or more are whole hours so labels read "2 h", not "90 min".
func niceStep(max, n int) int {
	if max <= 0 {
		return 15
	}
	raw := (max + n - 1) / n
	for _, s := range []int{5, 10, 15, 30, 60, 120, 180, 240, 300, 360, 480, 600, 720, 1200, 1800, 2400, 3000, 6000, 12000} {
		if s >= raw {
			return s
		}
	}
	return raw
}
