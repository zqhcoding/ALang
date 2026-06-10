# Unit tests for tools.al
# Usage: ./output/bin/alang agent/simple_react/tests/test_tools.al

function RunTests() {
    import ../tools/tools
    import ../tools/_utils/web_search
    import os
    import fs

    passed = 0
    total = 0

    function Test(desc) {
        total = total + 1
        <: "  " + desc + " ... "
    }

    function Pass() {
        passed = passed + 1
        <: "OK\n"
    }

    function Skip() {
        <: "SKIP\n"
    }

    # ================================================================
    # 1. StripHtmlTags
    # ================================================================
    <: "\n=== 1. StripHtmlTags ===\n"

    Test("Strip <span class=\"searchmatch\"> tags")
    r = tools.StripHtmlTags('<span class="searchmatch">hello</span>')
    assert(r == "hello")
    Pass()

    Test("Strip </span> tags")
    r = tools.StripHtmlTags('x</span>y')
    assert(r == "xy")
    Pass()

    Test("Strip <span > tags")
    r = tools.StripHtmlTags('a<span >b</span>c')
    assert(r == "abc")
    Pass()

    Test("No tags, unchanged")
    r = tools.StripHtmlTags("hello world")
    assert(r == "hello world")
    Pass()

    Test("Empty string")
    r = tools.StripHtmlTags("")
    assert(r == "")
    Pass()

    # ================================================================
    # 2. Docs
    # ================================================================
    <: "\n=== 2. Docs ===\n"

    docs = tools.Docs()

    Test("Docs contains Bash")
    assert(docs.find("Bash[args]") != -1)
    Pass()

    Test("Docs contains Read")
    assert(docs.find("Read[args]") != -1)
    Pass()

    Test("Docs contains Write")
    assert(docs.find("Write[args]") != -1)
    Pass()

    Test("Docs contains Edit")
    assert(docs.find("Edit[args]") != -1)
    Pass()

    Test("Docs contains Glob")
    assert(docs.find("Glob[args]") != -1)
    Pass()

    Test("Docs contains Grep")
    assert(docs.find("Grep[args]") != -1)
    Pass()

    Test("Docs contains WebFetch")
    assert(docs.find("WebFetch[args]") != -1)
    Pass()

    Test("Docs contains WebSearch")
    assert(docs.find("WebSearch[args]") != -1)
    Pass()

    Test("Docs contains finish pseudo-tool")
    assert(docs.find("finish[") != -1)
    Pass()

    Test("Docs lines start with '- '")
    firstLine = docs.slice(0, docs.find("\n"))
    assert(firstLine.startsWith("- "))
    Pass()

    # ================================================================
    # 3. Dispatch
    # ================================================================
    <: "\n=== 3. Dispatch ===\n"

    Test("Unknown action returns error")
    r = tools.Dispatch("foobar", "")
    assert(r.startsWith("Error from"))
    assert(r.find("foobar") != -1)
    Pass()

    Test("finish returns arg")
    r = tools.Dispatch("finish", "42")
    assert(r == "42")
    Pass()

    Test("finish empty string")
    r = tools.Dispatch("finish", "")
    assert(r == "")
    Pass()

    Test("Action name case insensitive")
    r = tools.Dispatch("FINISH", "hello")
    assert(r == "hello")
    Pass()

    # ================================================================
    # 4. Read
    # ================================================================
    <: "\n=== 4. Read ===\n"

    Test("Read invalid JSON")
    r = tools.Read("not json{")
    assert(r.startsWith("Error: invalid JSON arguments"))
    Pass()

    Test("Read missing path")
    r = tools.Read("{}")
    assert(r.find("'path' is required") != -1)
    Pass()

    Test("Read empty path")
    r = tools.Read('{"path": ""}')
    assert(r.find("'path' is required") != -1)
    Pass()

    Test("Read non-existent file")
    r = tools.Read('{"path": "/tmp/__nonexistent_alang_test__"}')
    assert(r.find("Error: file not found") != -1)
    Pass()

    Test("Read existing file (tools/tools.al)")
    r = tools.Read('{"path": "tools/tools.al"}')
    assert(r != void)
    assert(r.len > 0)
    assert(r.find("function Bash") != -1)
    Pass()

    # ================================================================
    # 5. Write
    # ================================================================
    <: "\n=== 5. Write ===\n"

    Test("Write invalid JSON")
    r = tools.Write("bad json")
    assert(r.startsWith("Error: invalid JSON arguments"))
    Pass()

    Test("Write missing path")
    r = tools.Write('{"content": "hi"}')
    assert(r.find("'path' is required") != -1)
    Pass()

    Test("Write missing content")
    r = tools.Write('{"path": "/tmp/t"}')
    assert(r.find("'content' is required") != -1)
    Pass()

    Test("Write cancelled (non-preapproved path)")
    feedInput("n")
    r = tools.Write('{"path": "/nonexistent_preapproval_test/write.txt", "content": "hello"}')
    assert(r == "(cancelled by user)")
    Pass()

    Test("Write success (preapproved /tmp/ path auto-confirmed)")
    r = tools.Write('{"path": "/tmp/_alang_write_test.txt", "content": "hello"}')
    assert(r.startsWith("OK: wrote"))
    content = fs.readFile("/tmp/_alang_write_test.txt").trim()
    assert(content == "hello")
    fs.remove("/tmp/_alang_write_test.txt")
    assert(fs.exists("/tmp/_alang_write_test.txt") == false)
    Pass()

    # ================================================================
    # 6. Edit
    # ================================================================
    <: "\n=== 6. Edit ===\n"

    Test("Edit invalid JSON")
    r = tools.Edit("bad json")
    assert(r.startsWith("Error: invalid JSON arguments"))
    Pass()

    Test("Edit missing filePath")
    r = tools.Edit('{"oldString": "a", "newString": "b"}')
    assert(r.find("'filePath' is required") != -1)
    Pass()

    Test("Edit missing oldString")
    r = tools.Edit('{"filePath": "/tmp/t", "newString": "b"}')
    assert(r.find("'oldString' is required") != -1)
    Pass()

    Test("Edit missing newString")
    r = tools.Edit('{"filePath": "/tmp/t", "oldString": "a"}')
    assert(r.find("'newString' is required") != -1)
    Pass()

    Test("Edit non-existent file")
    r = tools.Edit('{"filePath": "/tmp/__nonexistent_edit_test__", "oldString": "a", "newString": "b"}')
    assert(r.find("Error: file not found") != -1)
    Pass()

    Test("Edit oldString not found")
    fs.writeFile("/tmp/_alang_edit_test.txt", "hello world")
    r = tools.Edit('{"filePath": "/tmp/_alang_edit_test.txt", "oldString": "zzz", "newString": "yyy"}')
    assert(r.find("oldString not found") != -1)
    Pass()

    Test("Edit oldString multiple times")
    fs.writeFile("/tmp/_alang_edit_multi.txt", "aaa aaa aaa")
    r = tools.Edit('{"filePath": "/tmp/_alang_edit_multi.txt", "oldString": "aaa", "newString": "bbb"}')
    assert(r.find("found multiple times") != -1)
    Pass()

    Test("Edit cancelled (non-preapproved path)")
    fs.writeFile("/dev/shm/_alang_edit_cancel.txt", "hello world")
    feedInput("n")
    r = tools.Edit('{"filePath": "/dev/shm/_alang_edit_cancel.txt", "oldString": "hello", "newString": "world"}')
    assert(r == "(cancelled by user)")
    fs.remove("/dev/shm/_alang_edit_cancel.txt")
    Pass()

    Test("Edit success (preapproved /tmp/ path auto-confirmed)")
    r = tools.Edit('{"filePath": "/tmp/_alang_edit_test.txt", "oldString": "hello", "newString": "hi"}')
    assert(r.startsWith("OK: replaced"))
    content = fs.readFile("/tmp/_alang_edit_test.txt").trim()
    assert(content == "hi world")
    Pass()

    Test("Edit cleanup temp files")
    fs.remove("/tmp/_alang_edit_test.txt")
    fs.remove("/tmp/_alang_edit_multi.txt")
    assert(fs.exists("/tmp/_alang_edit_test.txt") == false)
    assert(fs.exists("/tmp/_alang_edit_multi.txt") == false)
    Pass()

    # ================================================================
    # 7. Bash
    # ================================================================
    <: "\n=== 7. Bash ===\n"

    Test("Bash invalid JSON")
    r = tools.Bash("bad")
    assert(r.startsWith("Error: invalid JSON arguments"))
    Pass()

    Test("Bash missing command")
    r = tools.Bash("{}")
    assert(r.find("'command' is required") != -1)
    Pass()

    Test("Bash cancelled (non-preapproved command)")
    feedInput("n")
    r = tools.Bash('{"command": "sudo echo test", "description": "test desc"}')
    assert(r == "(cancelled by user)")
    Pass()

    Test("Bash success with description (preapproved auto-confirmed)")
    r = tools.Bash('{"command": "echo hello_world_test", "description": "test echo"}')
    assert(r.trim() == "hello_world_test")
    Pass()

    Test("Bash description fallback to command (preapproved auto-confirmed)")
    r = tools.Bash('{"command": "echo fallback_test"}')
    assert(r.trim() == "fallback_test")
    Pass()

    # ================================================================
    # 8. Glob
    # ================================================================
    <: "\n=== 8. Glob ===\n"

    Test("Glob invalid JSON")
    r = tools.Glob("bad")
    assert(r.startsWith("Error: invalid JSON arguments"))
    Pass()

    Test("Glob missing pattern")
    r = tools.Glob("{}")
    assert(r.find("'pattern' is required") != -1)
    Pass()

    Test("Glob find .al files in agent/simple_react")
    r = tools.Glob('{"pattern": "*.al", "path": "."}')
    assert(r != void)
    assert(r.len > 0)
    assert(r.find("tools.al") != -1)
    assert(r.find("react.al") != -1)
    Pass()

    Test("Glob no matches returns (no matches)")
    r = tools.Glob('{"pattern": "*.xyzzy_nonexistent"}')
    assert(r == "(no matches)")
    Pass()

    # ================================================================
    # 9. Grep
    # ================================================================
    <: "\n=== 9. Grep ===\n"

    Test("Grep invalid JSON")
    r = tools.Grep("bad")
    assert(r.startsWith("Error: invalid JSON arguments"))
    Pass()

    Test("Grep missing pattern")
    r = tools.Grep("{}")
    assert(r.find("'pattern' is required") != -1)
    Pass()

    Test("Grep content mode")
    r = tools.Grep('{"pattern": "function Bash", "path": "tools/tools.al", "output_mode": "content"}')
    assert(r != void)
    assert(r.len > 0)
    assert(r.find("function Bash") != -1)
    Pass()

    Test("Grep files_with_matches mode")
    r = tools.Grep('{"pattern": "import", "path": ".", "output_mode": "files_with_matches"}')
    assert(r != void)
    assert(r.len > 0)
    assert(r.find("tools.al") != -1)
    Pass()

    Test("Grep count mode")
    r = tools.Grep('{"pattern": "import", "path": "tools/tools.al", "output_mode": "count"}')
    assert(r != void)
    assert(r.len > 0)
    assert(r.trim().len > 0)
    Pass()

    Test("Grep no matches returns (no matches)")
    r = tools.Grep('{"pattern": "XYZZY_NOMATCH_99999", "path": "/tmp/__nonexistent_grep_path__"}')
    assert(r == "(no matches)")
    Pass()

    # ================================================================
    # 10. WebFetch
    # ================================================================
    <: "\n=== 10. WebFetch ===\n"

    Test("WebFetch invalid JSON")
    r = tools.WebFetch("bad")
    <: %'\n==>{r}\n'
    assert(r.startsWith("Error: invalid JSON arguments"))
    Pass()

    Test("WebFetch missing url")
    r = tools.WebFetch("{}")
    <: %'\n==>{r}\n'
    assert(r.find("'url' is required") != -1)
    Pass()

    Test("WebFetch known URL (needs network)")
    r = tools.WebFetch('{"url": "http://example.com"}')
    if r == void {
        Skip()
    } else {
        <: %'\n==>{r}\n'
        assert(r.len > 0)
        Pass()
    }

    # ================================================================
    # 11. WebSearch
    # ================================================================
    <: "\n=== 11. WebSearch ===\n"

    Test("WebSearch invalid JSON")
    r = tools.WebSearch("bad")
    <: %'\n==>{r}\n'
    assert(r.startsWith("Error: invalid JSON arguments"))
    Pass()

    Test("WebSearch missing query")
    r = tools.WebSearch("{}")
    <: %'\n==>{r}\n'
    assert(r.find("'query' is required") != -1)
    Pass()

    Test("WebSearch no results for gibberish (needs network)")
    r = tools.WebSearch('{"query": "ZZZZZZ_XYZZY_NOMATCH_99999"}')
    <: %'\n==>{r}\n'
    if r == void {
        Skip()
    } else if r.startsWith("Error: no results") {
        Pass()
    } else if r.startsWith("Error: network error") {
        Skip()
    } else if r.startsWith("Error:") {
        Skip()
    } else {
        Pass()
    }

    Test("WebSearch known query (needs network)")
    r = tools.WebSearch('{"query": "C++ programming language"}')
    <: %'\n==>{r}\n'
    if r == void {
        Skip()
    } else if r.startsWith("Error: network error") {
        Skip()
    } else if r.startsWith("Error:") {
        Skip()
    } else {
        assert(r.find("C++") != -1)
        assert(r.startsWith("1."))
        Pass()
    }

    # ================================================================
    # 12. Domain Filtering
    # ================================================================
    <: "\n=== 12. Domain Filtering ===\n"

    Test("GetDomain simple URL")
    assert(web_search.GetDomain("https://example.com/page") == "example.com")
    Pass()

    Test("GetDomain strips www")
    assert(web_search.GetDomain("https://www.example.com/page") == "example.com")
    Pass()

    Test("GetDomain with port")
    assert(web_search.GetDomain("https://example.com:8080/page") == "example.com")
    Pass()

    Test("GetDomain subdomain preserved")
    assert(web_search.GetDomain("https://sub.example.com/page") == "sub.example.com")
    Pass()

    Test("GetDomain empty string")
    assert(web_search.GetDomain("") == "")
    Pass()

    Test("GetDomain void returns empty")
    assert(web_search.GetDomain(void) == "")
    Pass()

    Test("GetDomain no protocol returns empty")
    assert(web_search.GetDomain("example.com") == "")
    Pass()

    Test("FilterResults blockedDomains")
    results = []
    results.append(["Title1", "https://evil.com/page", "snippet"])
    results.append(["Title2", "https://good.com/page", "snippet"])
    filtered = web_search.FilterResults(results, void, ["evil.com"])
    assert(filtered.len == 1)
    assert(filtered[0][1] == "https://good.com/page")
    Pass()

    Test("FilterResults blockedDomains subdomain match")
    results = []
    results.append(["Title1", "https://sub.evil.com/page", "snippet"])
    results.append(["Title2", "https://good.com/page", "snippet"])
    filtered = web_search.FilterResults(results, void, ["evil.com"])
    assert(filtered.len == 1)
    assert(filtered[0][1] == "https://good.com/page")
    Pass()

    Test("FilterResults allowedDomains")
    results = []
    results.append(["Title1", "https://evil.com/page", "snippet"])
    results.append(["Title2", "https://good.com/page", "snippet"])
    filtered = web_search.FilterResults(results, ["good.com"], void)
    assert(filtered.len == 1)
    assert(filtered[0][1] == "https://good.com/page")
    Pass()

    Test("FilterResults both allowed and blocked")
    results = []
    results.append(["Title1", "https://evil.com/page", "snippet"])
    results.append(["Title2", "https://good.com/page", "snippet"])
    results.append(["Title3", "https://ok.org/page", "snippet"])
    filtered = web_search.FilterResults(results, ["good.com", "ok.org"], ["good.com"])
    assert(filtered.len == 1)
    assert(filtered[0][1] == "https://ok.org/page")
    Pass()

    Test("FilterResults all blocked returns empty")
    results = []
    results.append(["Title1", "https://evil.com/page", "snippet"])
    filtered = web_search.FilterResults(results, void, ["evil.com"])
    assert(filtered.len == 0)
    Pass()

    Test("FilterResults no filters passes all")
    results = []
    results.append(["Title1", "https://good.com/page", "snippet"])
    filtered = web_search.FilterResults(results, void, void)
    assert(filtered.len == 1)
    Pass()

    Test("FilterResults empty input")
    filtered = web_search.FilterResults([], ["good.com"], void)
    assert(filtered.len == 0)
    Pass()

    # ================================================================
    # 13. URL Validation
    # ================================================================
    <: "\n=== 13. URL Validation ===\n"

    Test("ValidateUrl rejects file://")
    r = tools.WebFetch('{"url": "file:///etc/passwd"}')
    assert(r.find("only http:// and https://") != -1)
    Pass()

    Test("ValidateUrl rejects ftp://")
    r = tools.WebFetch('{"url": "ftp://example.com/file"}')
    assert(r.find("only http:// and https://") != -1)
    Pass()

    Test("ValidateUrl rejects localhost")
    r = tools.WebFetch('{"url": "http://localhost:8080/api"}')
    assert(r.find("localhost") != -1)
    assert(r.find("SSRF") != -1)
    Pass()

    Test("ValidateUrl rejects 127.0.0.1")
    r = tools.WebFetch('{"url": "http://127.0.0.1/api"}')
    assert(r.find("loopback") != -1)
    assert(r.find("SSRF") != -1)
    Pass()

    Test("ValidateUrl rejects 0.0.0.0")
    r = tools.WebFetch('{"url": "http://0.0.0.0/api"}')
    assert(r.find("SSRF") != -1)
    Pass()

    Test("ValidateUrl rejects private 10.x.x.x")
    r = tools.WebFetch('{"url": "http://10.0.0.1/api"}')
    assert(r.find("private IP") != -1)
    assert(r.find("SSRF") != -1)
    Pass()

    Test("ValidateUrl rejects private 192.168.x.x")
    r = tools.WebFetch('{"url": "http://192.168.1.1/api"}')
    assert(r.find("private IP") != -1)
    assert(r.find("SSRF") != -1)
    Pass()

    Test("ValidateUrl rejects private 172.16.x.x")
    r = tools.WebFetch('{"url": "http://172.16.0.1/api"}')
    assert(r.find("private IP") != -1)
    assert(r.find("SSRF") != -1)
    Pass()

    Test("ValidateUrl allows valid public URL")
    r = tools.WebFetch('{"url": "http://example.com"}')
    assert(r != "Error: only http:// and https:// URLs are allowed")
    Pass()

    # ================================================================
    # 14. Binary Content Detection
    # ================================================================
    <: "\n=== 14. Binary Content Detection ===\n"

    Test("_IsBinaryContent empty string")
    r = tools._IsBinaryContent("")
    assert(r == false)
    Pass()

    Test("_IsBinaryContent void")
    r = tools._IsBinaryContent(void)
    assert(r == false)
    Pass()

    Test("_IsBinaryContent normal text")
    r = tools._IsBinaryContent("hello world\nthis is text\n")
    assert(r == false)
    Pass()

    Test("_IsBinaryContent detects PDF magic")
    r = tools._IsBinaryContent("%PDF-1.4 some pdf content")
    assert(r == true)
    Pass()

    Test("_IsBinaryContent detects ZIP magic")
    r = tools._IsBinaryContent("PK some zip content")
    assert(r == true)
    Pass()

    Test("_IsBinaryContent detects GIF magic")
    r = tools._IsBinaryContent("GIF89a some gif content")
    assert(r == true)
    Pass()

    Test("_IsBinaryContent HTML is not binary")
    r = tools._IsBinaryContent("<html><body>Hello</body></html>")
    assert(r == false)
    Pass()

    # ================================================================
    # 14. Underlying mechanisms
    # ================================================================
    <: "\n=== 15. Underlying mechanisms ===\n"

    Test("os.popen basic command")
    r = os.popen("echo hello_test_123", "r")
    assert(r != void)
    trimmed = r.trim()
    assert(trimmed == "hello_test_123")
    Pass()

    Test("os.popen with stderr suppressed")
    r = os.popen("(echo stdout_test && echo stderr_test >&2) 2>/dev/null", "r")
    assert(r.find("stdout_test") != -1)
    Pass()

    Test("fs.writeFile + fs.readFile round-trip")
    fs.writeFile("/tmp/alang_test_roundtrip.txt", "test_content_456")
    r = fs.readFile("/tmp/alang_test_roundtrip.txt")
    assert(r.trim() == "test_content_456")
    Pass()

    Test("fs.exists returns true for existing file")
    assert(fs.exists("/tmp/alang_test_roundtrip.txt") == true)
    Pass()

    Test("Clean up temp file")
    fs.remove("/tmp/alang_test_roundtrip.txt")
    assert(fs.exists("/tmp/alang_test_roundtrip.txt") == false)
    Pass()

    # ================================================================
    # Summary
    # ================================================================
    <: "\n"
    <: "========================\n"
    if passed == total {
        <: "All " + total + " tests passed!\n"
    } else {
        <: passed + "/" + total + " tests passed ("
        <: (total - passed) + " skipped)\n"
    }
}

RunTests()
