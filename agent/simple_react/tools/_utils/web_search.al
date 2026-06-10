# Multi-engine web search module - pure A-Lang, zero external dependencies
# Engine order (fallback): Bing CN -> 360 (so.com) -> Sogou
# Each engine is tried sequentially until results are found.

import os
import time

function ExtractAttr(html, attrName) {
    target = attrName + "="
    pos = html.find(target)
    if pos == -1 { return void }
    valStart = pos + target.len
    if valStart >= html.len { return "" }
    quote = html[valStart]
    if quote == '"' || quote == "'" {
        valStart = valStart + 1
        valEnd = html.find(quote, valStart)
        if valEnd == -1 { return html.slice(valStart) }
        return html.slice(valStart, valEnd)
    }
    valEnd = html.find(" ", valStart)
    if valEnd == -1 { valEnd = html.len }
    return html.slice(valStart, valEnd)
}

function StripHtmlTags(s) {
    result = ""
    while true {
        tagStart = s.find("<")
        if tagStart == -1 {
            result = result + s
            break
        }
        tagEnd = s.find(">", tagStart)
        if tagEnd == -1 {
            result = result + s.slice(0, tagStart)
            s = s.slice(tagStart)
            break
        }
        result = result + s.slice(0, tagStart)
        s = s.slice(tagEnd + 1)
    }
    return result
}

function DecodeEntities(s) {
    s = s.replace("&amp;", "&")
    s = s.replace("&lt;", "<")
    s = s.replace("&gt;", ">")
    s = s.replace("&quot;", "\"")
    s = s.replace("&#39;", "'")
    s = s.replace("&#x27;", "'")
    s = s.replace("&#x2F;", "/")
    s = s.replace("&nbsp;", " ")
    return s
}

function Trim(s) {
    start = 0
    while start < s.len && (s[start] == ' ' || s[start] == '\n' || s[start] == '\t' || s[start] == '\r') {
        start = start + 1
    }
    en = s.len - 1
    while en >= start && (s[en] == ' ' || s[en] == '\n' || s[en] == '\t' || s[en] == '\r') {
        en = en - 1
    }
    if start > en { return "" }
    return s.slice(start, en + 1)
}

function CurlGet(url) {
    cmd = %"curl -s --connect-timeout 5 --max-time 10 -L -A 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36' '{url}'"
    return os.popen(cmd, "r")
}

function CurlGetSearch(baseUrl, query, extraParams) {
    cmd = %"curl -s --connect-timeout 5 --max-time 10 -L -A 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36' -G '{baseUrl}' --data-urlencode 'q={query}'"
    if extraParams != void && extraParams.len > 0 {
        pairs = extraParams.split("&")
        for p : pairs {
            eqPos = p.find("=")
            if eqPos != -1 {
                key = p.slice(0, eqPos)
                val = p.slice(eqPos + 1)
                cmd = cmd + %" --data-urlencode '{key}={val}'"
            }
        }
    }
    return os.popen(cmd, "r")
}

function RetryCurlGetSearch(baseUrl, query, extraParams, maxRetries, initialDelaySecs) {
    delaySecs = initialDelaySecs
    attempt = 0
    total = maxRetries + 1
    while attempt < total {
        response = CurlGetSearch(baseUrl, query, extraParams)
        if response != void && response.len > 0 {
            return response
        }
        attempt = attempt + 1
        if attempt < total {
            time.sleep(delaySecs)
            delaySecs = delaySecs * 2.0
        }
    }
    return response
}

function ParseBingResults(html) {
    results = []
    hadAny = false
    searchPos = 0
    marker = "<li class=\"b_algo"
    while true {
        pos = html.find(marker, searchPos)
        if pos == -1 { break }
        hadAny = true
        liEnd = html.find(">", pos)
        if liEnd == -1 { break }
        itemEnd = html.find("</li>", liEnd)
        if itemEnd == -1 { break }
        itemHtml = html.slice(liEnd + 1, itemEnd)
        title = ""
        url = ""
        snippet = ""
        h2Start = itemHtml.find("<h2")
        if h2Start != -1 {
            aStart = itemHtml.find("<a", h2Start)
            if aStart != -1 {
                aEnd = itemHtml.find(">", aStart)
                if aEnd != -1 {
                    aTagContent = itemHtml.slice(aStart + 2, aEnd)
                    url = ExtractAttr(aTagContent, "href")
                    closeA = "</a>"
                    aCloseEnd = itemHtml.find(closeA, aEnd)
                    if aCloseEnd != -1 {
                        title = itemHtml.slice(aEnd + 1, aCloseEnd)
                    }
                }
            }
        }
        capStart = itemHtml.find("b_caption")
        if capStart != -1 {
            pStart = itemHtml.find("<p", capStart)
            if pStart != -1 {
                pEndOpen = itemHtml.find(">", pStart)
                if pEndOpen != -1 {
                    closeP = "</p>"
                    pCloseEnd = itemHtml.find(closeP, pEndOpen)
                    if pCloseEnd != -1 {
                        snippet = itemHtml.slice(pEndOpen + 1, pCloseEnd)
                    }
                }
            }
        }
        title = DecodeEntities(StripHtmlTags(title))
        snippet = DecodeEntities(StripHtmlTags(snippet))
        url = DecodeEntities(url)
        title = Trim(title)
        snippet = Trim(snippet)
        if title.len > 0 && url.len > 0 {
            results.append([title, url, snippet])
        }
        searchPos = itemEnd + 5
    }
    return results
}

function Parse360Results(html) {
    results = []
    searchPos = 0
    marker = "<li class=\"res-list"
    while true {
        pos = html.find(marker, searchPos)
        if pos == -1 { 
            marker = "<li class=\"rb"
            pos = html.find(marker, searchPos)
            if pos == -1 { break }
        }
        liEnd = html.find(">", pos)
        if liEnd == -1 { break }
        itemEnd = html.find("</li>", liEnd)
        if itemEnd == -1 { break }
        itemHtml = html.slice(liEnd + 1, itemEnd)
        title = ""
        url = ""
        snippet = ""
        h3Start = itemHtml.find("<h3")
        if h3Start == -1 { h3Start = itemHtml.find("<h2") }
        if h3Start != -1 {
            aStart = itemHtml.find("<a", h3Start)
            if aStart != -1 {
                aEnd = itemHtml.find(">", aStart)
                if aEnd != -1 {
                    aTagContent = itemHtml.slice(aStart + 2, aEnd)
                    url = ExtractAttr(aTagContent, "href")
                    if url == void { url = ExtractAttr(aTagContent, "data-url") }
                    closeA = "</a>"
                    aCloseEnd = itemHtml.find(closeA, aEnd)
                    if aCloseEnd != -1 {
                        title = itemHtml.slice(aEnd + 1, aCloseEnd)
                    }
                }
            }
        }
        pStart = itemHtml.find("class=\"res-desc")
        if pStart == -1 { pStart = itemHtml.find("class=\"str-text") }
        if pStart == -1 { pStart = itemHtml.find("class=\"mohe-search-desc") }
        if pStart != -1 {
            closeP = "</p>"
            pStart = itemHtml.find("<p", pStart - 20)
            if pStart != -1 && pStart < itemHtml.len {
                pEndOpen = itemHtml.find(">", pStart)
                if pEndOpen != -1 {
                    pCloseEnd = itemHtml.find(closeP, pEndOpen)
                    if pCloseEnd != -1 {
                        snippet = itemHtml.slice(pEndOpen + 1, pCloseEnd)
                    }
                }
            }
        }
        if snippet.len == 0 {
            descStart = itemHtml.find("class=\"res-desc")
            if descStart != -1 {
                closeP = "</p>"
                pCloseEnd = itemHtml.find(closeP, descStart)
                if pCloseEnd != -1 {
                    pEndOpen = itemHtml.rFind("<p", descStart)
                    if pEndOpen != -1 {
                        snippet = itemHtml.slice(pEndOpen + 1, pCloseEnd)
                    }
                }
            }
        }
        title = DecodeEntities(StripHtmlTags(title))
        snippet = DecodeEntities(StripHtmlTags(snippet))
        url = DecodeEntities(url)
        title = Trim(title)
        snippet = Trim(snippet)
        if title.len > 0 && url.len > 0 {
            results.append([title, url, snippet])
        }
        searchPos = itemEnd + 5
    }
    return results
}

function ParseSogouResults(html) {
    results = []
    searchPos = 0
    marker = "<div class=\"rb"
    while true {
        pos = html.find(marker, searchPos)
        if pos == -1 { break }
        divEnd = html.find(">", pos)
        if divEnd == -1 { break }
        depth = 1
        itemEnd = -1
        j = divEnd + 1
        while j < html.len {
            if html[j] == '<' {
                if j + 1 < html.len {
                    if html[j + 1] == '/' { 
                        if html.find("div", j + 2) == j + 2 {
                            depth = depth - 1
                            if depth == 0 {
                                itemEnd = j - 1
                                break
                            }
                        }
                    } else if html.find("div", j + 1) == j + 1 {
                        depth = depth + 1
                    }
                }
            }
            j = j + 1
        }
        if itemEnd == -1 { break }
        itemHtml = html.slice(divEnd + 1, itemEnd + 1)
        title = ""
        url = ""
        snippet = ""
        h3Start = itemHtml.find("<h3")
        h3Start2 = itemHtml.find("<h2")
        if h3Start == -1 || (h3Start2 != -1 && h3Start2 < h3Start) { h3Start = h3Start2 }
        if h3Start != -1 {
            aStart = itemHtml.find("<a", h3Start)
            if aStart != -1 {
                aEnd = itemHtml.find(">", aStart)
                if aEnd != -1 {
                    aTagContent = itemHtml.slice(aStart + 2, aEnd)
                    url = ExtractAttr(aTagContent, "href")
                    closeA = "</a>"
                    aCloseEnd = itemHtml.find(closeA, aEnd)
                    if aCloseEnd != -1 {
                        title = itemHtml.slice(aEnd + 1, aCloseEnd)
                    }
                }
            }
        }
        pStart = itemHtml.find("class=\"str-text")
        if pStart != -1 {
            closeP = "</p>"
            pStart2 = itemHtml.rFind("<p", pStart)
            if pStart2 != -1 {
                pEndOpen = itemHtml.find(">", pStart2)
                if pEndOpen != -1 {
                    pCloseEnd = itemHtml.find(closeP, pEndOpen)
                    if pCloseEnd != -1 {
                        snippet = itemHtml.slice(pEndOpen + 1, pCloseEnd)
                    }
                }
            }
        }
        title = DecodeEntities(StripHtmlTags(title))
        snippet = DecodeEntities(StripHtmlTags(snippet))
        url = DecodeEntities(url)
        title = Trim(title)
        snippet = Trim(snippet)
        if title.len > 0 && url.len > 0 {
            results.append([title, url, snippet])
        }
        searchPos = itemEnd + 7
    }
    return results
}

function IsDuplicate(results, title) {
    for r : results {
        if r[0] == title { return true }
    }
    return false
}

function FormatResults(results) {
    output = ""
    idx = 1
    for r : results {
        if idx > 5 { break }
        if output.len > 0 { output = output + "\n" }
        entry = r[0]
        if r[2].len > 0 {
            entry = entry + "\n   " + r[2]
        }
        entry = entry + "\n   " + r[1]
        output = output + idx + ". " + entry
        idx = idx + 1
    }
    return output
}

function GetDomain(url) {
    if url == void || url.len == 0 { return "" }
    protocolEnd = url.find("://")
    if protocolEnd == -1 { return "" }
    afterProto = protocolEnd + 3
    pathStart = url.find("/", afterProto)
    if pathStart == -1 { pathStart = url.len }
    colonPos = url.find(":", afterProto)
    if colonPos != -1 && colonPos < pathStart {
        pathStart = colonPos
    }
    domain = url.slice(afterProto, pathStart)
    if domain.startsWith("www.") {
        domain = domain.slice(4)
    }
    return domain
}

function FilterResults(results, allowedDomains, blockedDomains) {
    filtered = []
    for r : results {
        domain = GetDomain(r[1])
        if blockedDomains != void {
            blocked = false
            for b : blockedDomains {
                if domain == b || domain.endsWith("." + b) {
                    blocked = true
                    break
                }
            }
            if blocked { continue }
        }
        if allowedDomains != void {
            allowed = false
            for a : allowedDomains {
                if domain == a || domain.endsWith("." + a) {
                    allowed = true
                    break
                }
            }
            if not allowed { continue }
        }
        filtered.append(r)
    }
    return filtered
}

function SearchResults(query) {
    if query == void || query.len == 0 {
        return []
    }
    allResults = []
    hadAnyValidResponse = false

    # Engine 1: Bing CN
    response = RetryCurlGetSearch("https://cn.bing.com/search", query, "count=10", 2, 1)
    if response != void && response.len > 0 {
        results = ParseBingResults(response)
        if results.len > 0 {
            hadAnyValidResponse = true
            for r : results {
                if not IsDuplicate(allResults, r[0]) {
                    allResults.append(r)
                }
            }
        } else {
            hadAnyValidResponse = true
        }
    }

    # Engine 2: 360 Search (so.com)
    if allResults.len < 5 {
        response = RetryCurlGetSearch("https://www.so.com/s", query, "", 2, 1)
        if response != void && response.len > 0 {
            results = Parse360Results(response)
            if results.len > 0 {
                hadAnyValidResponse = true
                for r : results {
                    if not IsDuplicate(allResults, r[0]) {
                        allResults.append(r)
                    }
                }
            } else {
                hadAnyValidResponse = true
            }
        }
    }

    # Engine 3: Sogou
    if allResults.len < 5 {
        response = RetryCurlGetSearch("https://www.sogou.com/web", query, "", 2, 1)
        if response != void && response.len > 0 {
            results = ParseSogouResults(response)
            if results.len > 0 {
                hadAnyValidResponse = true
                for r : results {
                    if not IsDuplicate(allResults, r[0]) {
                        allResults.append(r)
                    }
                }
            } else {
                hadAnyValidResponse = true
            }
        }
    }
    return allResults
}

function WebSearch(query) {
    if query == void || query.len == 0 {
        return "Error: query is required"
    }
    allResults = []
    hadAnyValidResponse = false

    # Engine 1: Bing CN
    response = RetryCurlGetSearch("https://cn.bing.com/search", query, "count=10", 2, 1)
    if response != void && response.len > 0 {
        results = ParseBingResults(response)
        if results.len > 0 {
            hadAnyValidResponse = true
            for r : results {
                if not IsDuplicate(allResults, r[0]) {
                    allResults.append(r)
                }
            }
        } else {
            hadAnyValidResponse = true
        }
    }

    # Engine 2: 360 Search (so.com)
    if allResults.len < 5 {
        response = RetryCurlGetSearch("https://www.so.com/s", query, "", 2, 1)
        if response != void && response.len > 0 {
            results = Parse360Results(response)
            if results.len > 0 {
                hadAnyValidResponse = true
                for r : results {
                    if not IsDuplicate(allResults, r[0]) {
                        allResults.append(r)
                    }
                }
            } else {
                hadAnyValidResponse = true
            }
        }
    }

    # Engine 3: Sogou
    if allResults.len < 5 {
        response = RetryCurlGetSearch("https://www.sogou.com/web", query, "", 2, 1)
        if response != void && response.len > 0 {
            results = ParseSogouResults(response)
            if results.len > 0 {
                hadAnyValidResponse = true
                for r : results {
                    if not IsDuplicate(allResults, r[0]) {
                        allResults.append(r)
                    }
                }
            } else {
                hadAnyValidResponse = true
            }
        }
    }

    if allResults.len == 0 {
        if hadAnyValidResponse {
            return "Error: no results found"
        }
        return "Error: network error: cannot reach search engine"
    }
    return FormatResults(allResults)
}
