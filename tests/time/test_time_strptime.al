#!al
# Guard: time.strptime parses text under a format into the dictionary of
# time.localTime, and time.mkTime turns that dictionary back into epoch
# seconds as local time. The parser is written in the module, so every
# platform gives the same results.
import time

# Every supported directive.
t = time.strptime("2026-12-21 14:35:47", "%Y-%m-%d %H:%M:%S")
assert(t["year"] == 2026 && t["month"] == 12 && t["day"] == 21, "date fields")
assert(t["hour"] == 14 && t["min"] == 35 && t["sec"] == 47, "time fields")
assert(t["wday"] == 1, "2026-12-21 is a Monday, got " + str(t["wday"]))
assert(t["yday"] == 354, "day of the year counted from zero, as in localTime, got " + str(t["yday"]))

# Two-digit years, month and weekday names, AM/PM, the day of the year, a
# literal percent sign.
assert(time.strptime("26/01/02", "%y/%m/%d")["year"] == 2026, "%y below 69 is this century")
assert(time.strptime("99/01/02", "%y/%m/%d")["year"] == 1999, "%y from 69 is the previous century")
assert(time.strptime("Dec 21 2026", "%b %d %Y")["month"] == 12, "abbreviated month name")
assert(time.strptime("December 21 2026", "%B %d %Y")["month"] == 12, "full month name")
assert(time.strptime("monday 21 12 2026", "%A %d %m %Y")["day"] == 21, "weekday name, any letter case")
assert(time.strptime("2026-12-21 02:30 PM", "%Y-%m-%d %H:%M %p")["hour"] == 14, "PM adds twelve hours")
assert(time.strptime("2026-12-21 12:05 AM", "%Y-%m-%d %H:%M %p")["hour"] == 0, "12 AM is midnight")
assert(time.strptime("2026 355", "%Y %j")["month"] == 12, "%j gives the month")
assert(time.strptime("2026 355", "%Y %j")["day"] == 21, "%j gives the day")
assert(time.strptime("21%", "%d%%")["day"] == 21, "%% matches a literal percent sign")

# Fields the format leaves out take their default values.
partial = time.strptime("March", "%B")
assert(partial["year"] == 1900 && partial["month"] == 3 && partial["day"] == 1, "default date")
assert(partial["hour"] == 0 && partial["min"] == 0 && partial["sec"] == 0, "default time")
assert(partial["yday"] == 59, "1900-03-01 is the 60th day, zero-based, got " + str(partial["yday"]))
assert(partial["wday"] == time.localTime(time.mkTime(partial))["wday"], "the weekday matches the date")

# A weekday name without a full date is reported as given.
assert(time.strptime("Sunday 2026", "%A %Y")["wday"] == 0, "weekday name without a full date")

# Round trip: strptime followed by mkTime gives the epoch of localTime.
stamp = 1766324147
local = time.localTime(stamp)
text = time.strftime("%Y-%m-%d %H:%M:%S", stamp)
parsed = time.strptime(text, "%Y-%m-%d %H:%M:%S")
assert(time.mkTime(parsed) == stamp, "strptime and mkTime invert localTime")
assert(time.mkTime(local) == stamp, "mkTime accepts the dictionary of localTime")

# Missing keys take the same defaults as strptime.
assert(time.mkTime({"year": 1970, "month": 1, "day": 1}) == time.mkTime({"year": 1970, "month": 1, "day": 1,
    "hour": 0, "min": 0, "sec": 0}), "mkTime defaults")

# A timezone offset: the result describes the same instant in local time.
withOffset = time.strptime("1970-01-01 00:00:00 +00:00", "%Y-%m-%d %H:%M:%S %z")
assert(time.mkTime(withOffset) == 0, "UTC midnight 1970 read as local time")
compact = time.strptime("1970-01-01 02:00 +0200", "%Y-%m-%d %H:%M %z")
assert(compact["yday"] == withOffset["yday"] && compact["hour"] == withOffset["hour"], "a compact offset")
zulu = time.strptime("1970-01-01T00:00:00Z", "%Y-%m-%dT%H:%M:%S%z")
assert(time.mkTime(zulu) == 0, "Z stands for UTC")

# Errors name the problem and its position.
function StrptimeError(text, fmt) {
    try {
        time.strptime(text, fmt)
    } catch e : ValueError {
        return e.message
    }
    return ""
}
assert(StrptimeError("2026-13-01", "%Y-%m-%d").contains("valid date"), "month 13 is rejected")
assert(StrptimeError("2026-02-30", "%Y-%m-%d").contains("valid date"), "February 30 is rejected")
assert(StrptimeError("2026-02-29", "%Y-%m-%d").contains("valid date"), "2026 is not a leap year")
assert(time.strptime("2024-02-29", "%Y-%m-%d")["day"] == 29, "2024 is a leap year")
assert(StrptimeError("2026/12/21", "%Y-%m-%d").contains("position 4"), "a mismatched separator")
assert(StrptimeError("2026-12-21 extra", "%Y-%m-%d").contains("unconverted"), "trailing text")
assert(StrptimeError("2026-12-21", "%Y-%m-%d %H").contains("expected an hour"), "missing field")
assert(StrptimeError("someday 2026", "%A %Y").contains("weekday name"), "not a weekday name")
assert(StrptimeError("tuesday 2026-12-21", "%A %Y-%m-%d").contains("does not match"), "the weekday name must fit the date")
assert(StrptimeError("2026-12-21", "%Y-%m-%d %q").contains("unsupported"), "an unknown directive")
assert(StrptimeError("2026-12-21 10:61", "%Y-%m-%d %H:%M").contains("valid"), "minute 61")
assert(StrptimeError("2026 366", "%Y %j").contains("out of range"), "day 366 of a common year")

# mkTime rejects invalid dates and wrong field types.
function MkError(d) {
    try {
        time.mkTime(d)
    } catch e {
        return type(e).name
    }
    return ""
}
assert(MkError({"year": 2026, "month": 2, "day": 30}) == "ValueError", "February 30 in mkTime")
assert(MkError({"year": "2026", "month": 2, "day": 1}) == "TypeError", "a string field in mkTime")
assert(MkError("2026-01-01") == "TypeError", "mkTime requires a dict")

<: "PASS strptime and mkTime"
