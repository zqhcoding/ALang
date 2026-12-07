import http
import time

# A HEAD response carries the same header set the matching GET would return -
# including the Content-Length of the would-be body - while the body itself
# is never sent. Zeroing the length would make every HEAD response claim an
# empty resource even when the resource has content.

srv = http.server("127.0.0.1", 19151, function(req) {
    if req["path"] == "/res" {
        return {"status": 200, "body": "HelloHEAD", "contentType": "text/plain"}
    }
    if req["path"] == "/empty" {
        return {"status": 200, "body": "", "contentType": "text/plain"}
    }
    return {"status": 404, "body": "Not Found"}
})
co { srv.serve() }
time.sleep(0.3)

headResp = http.head("http://127.0.0.1:19151/res", timeout=3, connectTimeout=3)
assert(headResp != void, "HEAD must return a Response")
assert(headResp.status == 200, %"HEAD status must be 200, got: {headResp.status}")
assert(headResp.body == "", "HEAD body must stay empty")
cl = headResp.headers.get("Content-Length", "")
assert(cl == "9", %"HEAD Content-Length must mirror the GET body size, got: '{cl}'")

getResp = http.get("http://127.0.0.1:19151/res", timeout=3, connectTimeout=3)
assert(getResp.body == "HelloHEAD", "GET control body must be intact")
assert(getResp.headers.get("Content-Length", "") == "9", "GET Content-Length control")

# a handler answering an empty body keeps Content-Length at 0 for HEAD
headEmpty = http.head("http://127.0.0.1:19151/empty", timeout=3, connectTimeout=3)
assert(headEmpty != void && headEmpty.status == 200, "empty-body HEAD must answer 200")
assert(headEmpty.headers.get("Content-Length", "") == "0", "empty-body HEAD Content-Length must be 0")

srv.stop()
print("test_http_head_content_length passed")
