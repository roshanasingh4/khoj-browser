// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package web

// Strings for class sessions and school time
// (docs/adr/0026-classroom-sessions.md), added to messages at start-up.
// The same rules apply as in messages.go.
var classroomMessages = map[string]map[string]string{
	"en": {
		"class.link":  "Class sessions",
		"class.title": "Class sessions",
		"class.h":     "Class sessions and school time: %s",
		"class.intro": "Keep the class on the lesson's websites. Khoj never shows you students' screens, tabs or the sites they visit; it only limits which sites open.",
		"class.now":   "Class now: %s",

		"class.until":       "Until",
		"class.started":     "Started",
		"class.by":          "Started by",
		"class.endedby":     "ended early by %s",
		"class.opens":       "Opens during the lesson",
		"class.learning.on": "Khoj's learning sites",
		"class.end":         "End the lesson now",
		"class.end.confirm": "End this lesson for the whole group now?",
		"class.reach":       "Browsers that can reach this dashboard follow a new lesson within about a minute during school time, and within 10 minutes at other times. They end it on time even if they go offline. A browser that is offline when the lesson starts does not get it.",

		"class.start.h":             "Start a lesson",
		"class.start.intro":         "While the lesson runs, the group's browsers open only the sites below. Other sites show \"This site is not part of the lesson\". The family filter, Safe Browsing and Khoj's adult list still apply.",
		"class.field.title":         "Lesson",
		"class.field.title.hint":    "Students see this, for example \"Photosynthesis\" or \"Class 8 Maths: fractions\".",
		"class.field.sites":         "Websites for the lesson",
		"class.field.sites.hint":    "One per line, for example diksha.gov.in. Write *.example.com for a site and all its subdomains. Add a search engine, such as www.google.com, if students need to search.",
		"class.field.learning":      "Also allow Khoj's learning sites",
		"class.field.learning.hint": "NCERT, DIKSHA, Wikipedia, Khan Academy and the other sites Khoj counts as learning. On YouTube, only videos that match a school topic open.",
		"class.field.minutes":       "Length",
		"class.field.until":         "Or until",
		"class.field.until.hint":    "Today, %s time. 10 minutes to 4 hours.",
		"class.start":               "Start the lesson",

		"class.recent.h":    "Recent lessons",
		"class.recent.none": "No lessons in the last 30 days.",
		"class.col.lesson":  "Lesson",
		"class.col.when":    "When",
		"class.col.sites":   "Websites",
		"class.privacy":     "Browsers ask this dashboard for the lesson and the school time with their device token only. The dashboard does not record when a browser asked, and learns nothing about the sites students open.",

		"school.h":                "School time",
		"school.intro":            "Each week during these times, the group's browsers open only Khoj's learning sites and the websites listed here. A lesson narrows it further. Browsers keep the schedule, so it works offline too.",
		"school.now":              "School time now, until %s.",
		"school.notnow":           "Not school time right now.",
		"school.table":            "School time for each day of the week",
		"school.table.hint":       "Leave a day empty for no school time. Two ranges a day at most, for example 08:00 to 12:30 and 13:00 to 14:30.",
		"school.col.day":          "Day",
		"school.col.range1":       "Time",
		"school.col.range2":       "Second time (optional)",
		"school.from":             "%s, time %d, from",
		"school.to":               "%s, time %d, to",
		"school.field.sites":      "Other websites allowed in school time",
		"school.field.sites.hint": "Learning sites are always allowed. One per line; *.example.com for a site and all its subdomains.",
		"school.field.zone":       "Time zone",
		"school.field.zone.hint":  "For example Asia/Kolkata. The times above are in this zone.",
		"school.save":             "Save school time",
		"school.clear":            "Turn off school time",
		"school.clear.confirm":    "Turn off school time for this group?",

		"day.1": "Monday", "day.2": "Tuesday", "day.3": "Wednesday", "day.4": "Thursday",
		"day.5": "Friday", "day.6": "Saturday", "day.7": "Sunday",

		"flash.class_started":  "The lesson has started. Browsers follow it within about a minute.",
		"flash.class_ended":    "The lesson has ended. Browsers open their usual sites again within about a minute.",
		"flash.class_already":  "This lesson has already ended.",
		"flash.school_saved":   "School time saved. Browsers pick it up within 15 minutes.",
		"flash.school_cleared": "School time is off for this group.",

		"err.class.title":    "Type a lesson name of up to 80 characters.",
		"err.class.sites":    "One of the websites is not a site name. Write names like diksha.gov.in or *.example.com, one per line.",
		"err.class.nosites":  "Add at least one website, or allow Khoj's learning sites.",
		"err.class.length":   "A lesson lasts from 10 minutes to 4 hours. Check the length or the end time.",
		"err.class.until":    "Type the end time as hours and minutes, for example 11:40.",
		"err.school.period":  "A school time is not valid. Each needs a start and an end, and the end must be after the start.",
		"err.school.overlap": "Two school times on the same day overlap.",
		"err.school.none":    "Add at least one school time, or turn school time off.",
		"err.school.zone":    "That time zone is not known. Use a name like Asia/Kolkata.",
	},
	"hi": {
		"class.link":  "कक्षा सत्र",
		"class.title": "कक्षा सत्र",
		"class.h":     "कक्षा सत्र और स्कूल का समय: %s",
		"class.intro": "कक्षा को पाठ की वेबसाइटों पर रखें। खोज आपको छात्रों की स्क्रीन, टैब या उनकी खोली गई साइटें कभी नहीं दिखाता; यह केवल तय करता है कि कौन सी साइटें खुलें।",
		"class.now":   "अभी कक्षा: %s",

		"class.until":       "कब तक",
		"class.started":     "शुरू हुआ",
		"class.by":          "किसने शुरू किया",
		"class.endedby":     "%s ने जल्दी खत्म किया",
		"class.opens":       "पाठ के दौरान खुलती हैं",
		"class.learning.on": "खोज की पढ़ाई वाली साइटें",
		"class.end":         "पाठ अभी खत्म करें",
		"class.end.confirm": "क्या पूरे समूह के लिए यह पाठ अभी खत्म करें?",
		"class.reach":       "जो ब्राउज़र इस डैशबोर्ड तक पहुंच सकते हैं, वे स्कूल के समय में लगभग एक मिनट में, और बाकी समय 10 मिनट के अंदर नया पाठ मान लेते हैं। ऑफ़लाइन होने पर भी वे उसे समय पर खत्म करते हैं। पाठ शुरू होते समय जो ब्राउज़र ऑफ़लाइन है, उसे यह पाठ नहीं मिलता।",

		"class.start.h":             "पाठ शुरू करें",
		"class.start.intro":         "पाठ चलने तक समूह के ब्राउज़र केवल नीचे दी गई साइटें खोलते हैं। बाकी साइटों पर \"यह साइट पाठ का हिस्सा नहीं है\" दिखता है। फ़ैमिली फ़िल्टर, सेफ़ ब्राउज़िंग और खोज की वयस्क सूची लागू रहती हैं।",
		"class.field.title":         "पाठ",
		"class.field.title.hint":    "छात्र इसे देखते हैं, जैसे \"प्रकाश संश्लेषण\" या \"कक्षा 8 गणित: भिन्न\"।",
		"class.field.sites":         "पाठ की वेबसाइटें",
		"class.field.sites.hint":    "हर पंक्ति में एक, जैसे diksha.gov.in। किसी साइट और उसके सभी सबडोमेन के लिए *.example.com लिखें। अगर छात्रों को खोजना है तो कोई सर्च इंजन जोड़ें, जैसे www.google.com।",
		"class.field.learning":      "खोज की पढ़ाई वाली साइटें भी खुलने दें",
		"class.field.learning.hint": "NCERT, DIKSHA, विकिपीडिया, ख़ान अकैडमी और वे साइटें जिन्हें खोज पढ़ाई मानता है। YouTube पर केवल वे वीडियो खुलते हैं जो किसी स्कूल विषय से मेल खाते हैं।",
		"class.field.minutes":       "अवधि",
		"class.field.until":         "या कब तक",
		"class.field.until.hint":    "आज, %s समय। 10 मिनट से 4 घंटे।",
		"class.start":               "पाठ शुरू करें",

		"class.recent.h":    "हाल के पाठ",
		"class.recent.none": "पिछले 30 दिनों में कोई पाठ नहीं।",
		"class.col.lesson":  "पाठ",
		"class.col.when":    "कब",
		"class.col.sites":   "वेबसाइटें",
		"class.privacy":     "ब्राउज़र पाठ और स्कूल का समय केवल अपने डिवाइस टोकन से पूछते हैं। डैशबोर्ड यह दर्ज नहीं करता कि ब्राउज़र ने कब पूछा, और छात्रों की खोली गई साइटों के बारे में कुछ नहीं जानता।",

		"school.h":                "स्कूल का समय",
		"school.intro":            "हर हफ़्ते इन समयों में समूह के ब्राउज़र केवल खोज की पढ़ाई वाली साइटें और यहां लिखी वेबसाइटें खोलते हैं। पाठ इसे और सीमित करता है। ब्राउज़र यह समय-सारणी अपने पास रखते हैं, इसलिए यह ऑफ़लाइन भी काम करती है।",
		"school.now":              "अभी स्कूल का समय है, %s तक।",
		"school.notnow":           "अभी स्कूल का समय नहीं है।",
		"school.table":            "हफ़्ते के हर दिन का स्कूल का समय",
		"school.table.hint":       "जिस दिन स्कूल का समय नहीं है, उसे खाली छोड़ें। एक दिन में ज़्यादा से ज़्यादा दो समय, जैसे 08:00 से 12:30 और 13:00 से 14:30।",
		"school.col.day":          "दिन",
		"school.col.range1":       "समय",
		"school.col.range2":       "दूसरा समय (वैकल्पिक)",
		"school.from":             "%s, समय %d, से",
		"school.to":               "%s, समय %d, तक",
		"school.field.sites":      "स्कूल के समय में खुलने वाली अन्य वेबसाइटें",
		"school.field.sites.hint": "पढ़ाई वाली साइटें हमेशा खुलती हैं। हर पंक्ति में एक; किसी साइट और उसके सभी सबडोमेन के लिए *.example.com।",
		"school.field.zone":       "समय क्षेत्र",
		"school.field.zone.hint":  "जैसे Asia/Kolkata। ऊपर के समय इसी क्षेत्र के हैं।",
		"school.save":             "स्कूल का समय सहेजें",
		"school.clear":            "स्कूल का समय बंद करें",
		"school.clear.confirm":    "क्या इस समूह के लिए स्कूल का समय बंद करें?",

		"day.1": "सोमवार", "day.2": "मंगलवार", "day.3": "बुधवार", "day.4": "गुरुवार",
		"day.5": "शुक्रवार", "day.6": "शनिवार", "day.7": "रविवार",

		"flash.class_started":  "पाठ शुरू हो गया। ब्राउज़र लगभग एक मिनट में इसे मान लेंगे।",
		"flash.class_ended":    "पाठ खत्म हो गया। ब्राउज़र लगभग एक मिनट में फिर से अपनी सामान्य साइटें खोलेंगे।",
		"flash.class_already":  "यह पाठ पहले ही खत्म हो चुका है।",
		"flash.school_saved":   "स्कूल का समय सहेज लिया गया। ब्राउज़र इसे 15 मिनट के भीतर ले लेंगे।",
		"flash.school_cleared": "इस समूह के लिए स्कूल का समय बंद है।",

		"err.class.title":    "80 अक्षरों तक का पाठ का नाम लिखें।",
		"err.class.sites":    "एक वेबसाइट साइट का नाम नहीं है। diksha.gov.in या *.example.com जैसे नाम लिखें, हर पंक्ति में एक।",
		"err.class.nosites":  "कम से कम एक वेबसाइट जोड़ें, या खोज की पढ़ाई वाली साइटें खुलने दें।",
		"err.class.length":   "पाठ 10 मिनट से 4 घंटे तक का होता है। अवधि या खत्म होने का समय जांचें।",
		"err.class.until":    "खत्म होने का समय घंटे और मिनट में लिखें, जैसे 11:40।",
		"err.school.period":  "स्कूल का एक समय सही नहीं है। हर समय में शुरुआत और अंत चाहिए, और अंत शुरुआत के बाद होना चाहिए।",
		"err.school.overlap": "एक ही दिन के दो स्कूल समय आपस में टकराते हैं।",
		"err.school.none":    "कम से कम एक स्कूल समय जोड़ें, या स्कूल का समय बंद करें।",
		"err.school.zone":    "यह समय क्षेत्र मालूम नहीं है। Asia/Kolkata जैसा नाम लिखें।",
	},
}

func init() {
	for lang, m := range classroomMessages {
		for k, v := range m {
			messages[lang][k] = v
		}
	}
}
