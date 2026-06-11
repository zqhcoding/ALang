# Domain, file path, and command preapproval lists - pure A-Lang
# Preapproved items skip user confirmation for common safe operations.

_PREAPPROVED_INIT = false
PREAPPROVED_DOMAINS = []
PREAPPROVED_FILE_PATHS = []
PREAPPROVED_COMMANDS = []

function InitPreapproved() {
    if _PREAPPROVED_INIT { return void }
    _PREAPPROVED_INIT = true

    PREAPPROVED_DOMAINS.append("docs.python.org")
    PREAPPROVED_DOMAINS.append("en.cppreference.com")
    PREAPPROVED_DOMAINS.append("developer.mozilla.org")
    PREAPPROVED_DOMAINS.append("docs.oracle.com")
    PREAPPROVED_DOMAINS.append("learn.microsoft.com")
    PREAPPROVED_DOMAINS.append("go.dev")
    PREAPPROVED_DOMAINS.append("pkg.go.dev")
    PREAPPROVED_DOMAINS.append("www.php.net")
    PREAPPROVED_DOMAINS.append("docs.swift.org")
    PREAPPROVED_DOMAINS.append("kotlinlang.org")
    PREAPPROVED_DOMAINS.append("ruby-doc.org")
    PREAPPROVED_DOMAINS.append("doc.rust-lang.org")
    PREAPPROVED_DOMAINS.append("www.typescriptlang.org")
    PREAPPROVED_DOMAINS.append("isocpp.org")
    PREAPPROVED_DOMAINS.append("open-std.org")
    PREAPPROVED_DOMAINS.append("react.dev")
    PREAPPROVED_DOMAINS.append("angular.io")
    PREAPPROVED_DOMAINS.append("vuejs.org")
    PREAPPROVED_DOMAINS.append("nextjs.org")
    PREAPPROVED_DOMAINS.append("expressjs.com")
    PREAPPROVED_DOMAINS.append("nodejs.org")
    PREAPPROVED_DOMAINS.append("bun.sh")
    PREAPPROVED_DOMAINS.append("jquery.com")
    PREAPPROVED_DOMAINS.append("getbootstrap.com")
    PREAPPROVED_DOMAINS.append("tailwindcss.com")
    PREAPPROVED_DOMAINS.append("d3js.org")
    PREAPPROVED_DOMAINS.append("threejs.org")
    PREAPPROVED_DOMAINS.append("redux.js.org")
    PREAPPROVED_DOMAINS.append("webpack.js.org")
    PREAPPROVED_DOMAINS.append("jestjs.io")
    PREAPPROVED_DOMAINS.append("reactrouter.com")
    PREAPPROVED_DOMAINS.append("docs.djangoproject.com")
    PREAPPROVED_DOMAINS.append("flask.palletsprojects.com")
    PREAPPROVED_DOMAINS.append("fastapi.tiangolo.com")
    PREAPPROVED_DOMAINS.append("pandas.pydata.org")
    PREAPPROVED_DOMAINS.append("numpy.org")
    PREAPPROVED_DOMAINS.append("www.tensorflow.org")
    PREAPPROVED_DOMAINS.append("pytorch.org")
    PREAPPROVED_DOMAINS.append("scikit-learn.org")
    PREAPPROVED_DOMAINS.append("matplotlib.org")
    PREAPPROVED_DOMAINS.append("requests.readthedocs.io")
    PREAPPROVED_DOMAINS.append("jupyter.org")
    PREAPPROVED_DOMAINS.append("laravel.com")
    PREAPPROVED_DOMAINS.append("symfony.com")
    PREAPPROVED_DOMAINS.append("wordpress.org")
    PREAPPROVED_DOMAINS.append("docs.spring.io")
    PREAPPROVED_DOMAINS.append("hibernate.org")
    PREAPPROVED_DOMAINS.append("tomcat.apache.org")
    PREAPPROVED_DOMAINS.append("gradle.org")
    PREAPPROVED_DOMAINS.append("maven.apache.org")
    PREAPPROVED_DOMAINS.append("asp.net")
    PREAPPROVED_DOMAINS.append("dotnet.microsoft.com")
    PREAPPROVED_DOMAINS.append("nuget.org")
    PREAPPROVED_DOMAINS.append("blazor.net")
    PREAPPROVED_DOMAINS.append("reactnative.dev")
    PREAPPROVED_DOMAINS.append("docs.flutter.dev")
    PREAPPROVED_DOMAINS.append("developer.apple.com")
    PREAPPROVED_DOMAINS.append("developer.android.com")
    PREAPPROVED_DOMAINS.append("keras.io")
    PREAPPROVED_DOMAINS.append("spark.apache.org")
    PREAPPROVED_DOMAINS.append("huggingface.co")
    PREAPPROVED_DOMAINS.append("www.kaggle.com")
    PREAPPROVED_DOMAINS.append("www.mongodb.com")
    PREAPPROVED_DOMAINS.append("redis.io")
    PREAPPROVED_DOMAINS.append("www.postgresql.org")
    PREAPPROVED_DOMAINS.append("dev.mysql.com")
    PREAPPROVED_DOMAINS.append("www.sqlite.org")
    PREAPPROVED_DOMAINS.append("graphql.org")
    PREAPPROVED_DOMAINS.append("prisma.io")
    PREAPPROVED_DOMAINS.append("docs.aws.amazon.com")
    PREAPPROVED_DOMAINS.append("cloud.google.com")
    PREAPPROVED_DOMAINS.append("kubernetes.io")
    PREAPPROVED_DOMAINS.append("www.docker.com")
    PREAPPROVED_DOMAINS.append("www.terraform.io")
    PREAPPROVED_DOMAINS.append("www.ansible.com")
    PREAPPROVED_DOMAINS.append("vercel.com")
    PREAPPROVED_DOMAINS.append("docs.netlify.com")
    PREAPPROVED_DOMAINS.append("devcenter.heroku.com")
    PREAPPROVED_DOMAINS.append("cypress.io")
    PREAPPROVED_DOMAINS.append("selenium.dev")
    PREAPPROVED_DOMAINS.append("docs.unity.com")
    PREAPPROVED_DOMAINS.append("docs.unrealengine.com")
    PREAPPROVED_DOMAINS.append("git-scm.com")
    PREAPPROVED_DOMAINS.append("nginx.org")
    PREAPPROVED_DOMAINS.append("httpd.apache.org")
    PREAPPROVED_DOMAINS.append("platform.claude.com")
    PREAPPROVED_DOMAINS.append("code.claude.com")
    PREAPPROVED_DOMAINS.append("modelcontextprotocol.io")
    PREAPPROVED_DOMAINS.append("github.com")
    PREAPPROVED_DOMAINS.append("developer.aliyun.com")
    PREAPPROVED_DOMAINS.append("cloud.tencent.com")
    PREAPPROVED_DOMAINS.append("docs.pingcode.com")
    PREAPPROVED_DOMAINS.append("wiki.archlinuxcn.org")
    PREAPPROVED_DOMAINS.append("oi-wiki.org")
    PREAPPROVED_DOMAINS.append("arxiv.org")
    PREAPPROVED_DOMAINS.append("wikipedia.zyhorg.ac.cn")
    PREAPPROVED_DOMAINS.append("cn.bing.com")
    PREAPPROVED_DOMAINS.append("www.so.com")
    PREAPPROVED_DOMAINS.append("www.sogou.com")

    PREAPPROVED_FILE_PATHS.append("/tmp/")
    PREAPPROVED_FILE_PATHS.append("/media/zqh/data/repo/alang/")

    PREAPPROVED_COMMANDS.append("ls")
    PREAPPROVED_COMMANDS.append("find")
    PREAPPROVED_COMMANDS.append("grep")
    PREAPPROVED_COMMANDS.append("cat")
    PREAPPROVED_COMMANDS.append("head")
    PREAPPROVED_COMMANDS.append("tail")
    PREAPPROVED_COMMANDS.append("echo")
    PREAPPROVED_COMMANDS.append("diff")
    PREAPPROVED_COMMANDS.append("sort")
    PREAPPROVED_COMMANDS.append("uniq")
    PREAPPROVED_COMMANDS.append("wc")
    PREAPPROVED_COMMANDS.append("git")
    PREAPPROVED_COMMANDS.append("curl")
    PREAPPROVED_COMMANDS.append("which")
    PREAPPROVED_COMMANDS.append("pwd")
    PREAPPROVED_COMMANDS.append("date")
    PREAPPROVED_COMMANDS.append("id")
    PREAPPROVED_COMMANDS.append("mkdir")
    PREAPPROVED_COMMANDS.append("cp")
    PREAPPROVED_COMMANDS.append("mv")
    PREAPPROVED_COMMANDS.append("rm")
    PREAPPROVED_COMMANDS.append("ps")
    PREAPPROVED_COMMANDS.append("top")
    PREAPPROVED_COMMANDS.append("df")
    PREAPPROVED_COMMANDS.append("du")
    PREAPPROVED_COMMANDS.append("free")
    PREAPPROVED_COMMANDS.append("uptime")
    PREAPPROVED_COMMANDS.append("file")
    PREAPPROVED_COMMANDS.append("stat")
    PREAPPROVED_COMMANDS.append("basename")
    PREAPPROVED_COMMANDS.append("dirname")
    PREAPPROVED_COMMANDS.append("realpath")
    PREAPPROVED_COMMANDS.append("readlink")
    PREAPPROVED_COMMANDS.append("timeout")
    PREAPPROVED_COMMANDS.append("tee")
    PREAPPROVED_COMMANDS.append("touch")
    PREAPPROVED_COMMANDS.append("chmod")
    PREAPPROVED_COMMANDS.append("chown")
}

function IsDomainPreapproved(domain) {
    if not _PREAPPROVED_INIT {
        InitPreapproved()
    }
    d = domain.lower()
    for approved : PREAPPROVED_DOMAINS {
        if d == approved.lower() { return true }
        dotApproved = "." + approved.lower()
        if d.endsWith(dotApproved) { return true }
    }
    return false
}

function IsFilePathPreapproved(path) {
    if path == void || path.len == 0 { return false }
    if not _PREAPPROVED_INIT {
        InitPreapproved()
    }
    for approved : PREAPPROVED_FILE_PATHS {
        if path.startsWith(approved) { return true }
    }
    return false
}

function IsCommandPreapproved(command) {
    if command == void || command.len == 0 { return false }
    if not _PREAPPROVED_INIT {
        InitPreapproved()
    }
    parts = command.split(" ")
    firstWord = parts[0]
    lc = firstWord.lower()
    for approved : PREAPPROVED_COMMANDS {
        if lc == approved.lower() { return true }
    }
    return false
}

function GetPreapprovedDomains() {
    if not _PREAPPROVED_INIT { InitPreapproved() }
    return PREAPPROVED_DOMAINS
}

function GetPreapprovedFilePaths() {
    if not _PREAPPROVED_INIT { InitPreapproved() }
    return PREAPPROVED_FILE_PATHS
}

function GetPreapprovedCommands() {
    if not _PREAPPROVED_INIT { InitPreapproved() }
    return PREAPPROVED_COMMANDS
}
