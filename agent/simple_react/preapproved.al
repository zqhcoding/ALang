# Domain preapproval module - pure A-Lang
# List of preapproved domains for WebFetch that skip user confirmation.

_PREAPPROVED_INIT = false
PREAPPROVED_LIST = []

function InitPreapproved() {
    if _PREAPPROVED_INIT { return void }
    _PREAPPROVED_INIT = true
    PREAPPROVED_LIST.append("docs.python.org")
    PREAPPROVED_LIST.append("en.cppreference.com")
    PREAPPROVED_LIST.append("developer.mozilla.org")
    PREAPPROVED_LIST.append("docs.oracle.com")
    PREAPPROVED_LIST.append("learn.microsoft.com")
    PREAPPROVED_LIST.append("go.dev")
    PREAPPROVED_LIST.append("pkg.go.dev")
    PREAPPROVED_LIST.append("www.php.net")
    PREAPPROVED_LIST.append("docs.swift.org")
    PREAPPROVED_LIST.append("kotlinlang.org")
    PREAPPROVED_LIST.append("ruby-doc.org")
    PREAPPROVED_LIST.append("doc.rust-lang.org")
    PREAPPROVED_LIST.append("www.typescriptlang.org")
    PREAPPROVED_LIST.append("isocpp.org")
    PREAPPROVED_LIST.append("open-std.org")
    PREAPPROVED_LIST.append("react.dev")
    PREAPPROVED_LIST.append("angular.io")
    PREAPPROVED_LIST.append("vuejs.org")
    PREAPPROVED_LIST.append("nextjs.org")
    PREAPPROVED_LIST.append("expressjs.com")
    PREAPPROVED_LIST.append("nodejs.org")
    PREAPPROVED_LIST.append("bun.sh")
    PREAPPROVED_LIST.append("jquery.com")
    PREAPPROVED_LIST.append("getbootstrap.com")
    PREAPPROVED_LIST.append("tailwindcss.com")
    PREAPPROVED_LIST.append("d3js.org")
    PREAPPROVED_LIST.append("threejs.org")
    PREAPPROVED_LIST.append("redux.js.org")
    PREAPPROVED_LIST.append("webpack.js.org")
    PREAPPROVED_LIST.append("jestjs.io")
    PREAPPROVED_LIST.append("reactrouter.com")
    PREAPPROVED_LIST.append("docs.djangoproject.com")
    PREAPPROVED_LIST.append("flask.palletsprojects.com")
    PREAPPROVED_LIST.append("fastapi.tiangolo.com")
    PREAPPROVED_LIST.append("pandas.pydata.org")
    PREAPPROVED_LIST.append("numpy.org")
    PREAPPROVED_LIST.append("www.tensorflow.org")
    PREAPPROVED_LIST.append("pytorch.org")
    PREAPPROVED_LIST.append("scikit-learn.org")
    PREAPPROVED_LIST.append("matplotlib.org")
    PREAPPROVED_LIST.append("requests.readthedocs.io")
    PREAPPROVED_LIST.append("jupyter.org")
    PREAPPROVED_LIST.append("laravel.com")
    PREAPPROVED_LIST.append("symfony.com")
    PREAPPROVED_LIST.append("wordpress.org")
    PREAPPROVED_LIST.append("docs.spring.io")
    PREAPPROVED_LIST.append("hibernate.org")
    PREAPPROVED_LIST.append("tomcat.apache.org")
    PREAPPROVED_LIST.append("gradle.org")
    PREAPPROVED_LIST.append("maven.apache.org")
    PREAPPROVED_LIST.append("asp.net")
    PREAPPROVED_LIST.append("dotnet.microsoft.com")
    PREAPPROVED_LIST.append("nuget.org")
    PREAPPROVED_LIST.append("blazor.net")
    PREAPPROVED_LIST.append("reactnative.dev")
    PREAPPROVED_LIST.append("docs.flutter.dev")
    PREAPPROVED_LIST.append("developer.apple.com")
    PREAPPROVED_LIST.append("developer.android.com")
    PREAPPROVED_LIST.append("keras.io")
    PREAPPROVED_LIST.append("spark.apache.org")
    PREAPPROVED_LIST.append("huggingface.co")
    PREAPPROVED_LIST.append("www.kaggle.com")
    PREAPPROVED_LIST.append("www.mongodb.com")
    PREAPPROVED_LIST.append("redis.io")
    PREAPPROVED_LIST.append("www.postgresql.org")
    PREAPPROVED_LIST.append("dev.mysql.com")
    PREAPPROVED_LIST.append("www.sqlite.org")
    PREAPPROVED_LIST.append("graphql.org")
    PREAPPROVED_LIST.append("prisma.io")
    PREAPPROVED_LIST.append("docs.aws.amazon.com")
    PREAPPROVED_LIST.append("cloud.google.com")
    PREAPPROVED_LIST.append("kubernetes.io")
    PREAPPROVED_LIST.append("www.docker.com")
    PREAPPROVED_LIST.append("www.terraform.io")
    PREAPPROVED_LIST.append("www.ansible.com")
    PREAPPROVED_LIST.append("vercel.com")
    PREAPPROVED_LIST.append("docs.netlify.com")
    PREAPPROVED_LIST.append("devcenter.heroku.com")
    PREAPPROVED_LIST.append("cypress.io")
    PREAPPROVED_LIST.append("selenium.dev")
    PREAPPROVED_LIST.append("docs.unity.com")
    PREAPPROVED_LIST.append("docs.unrealengine.com")
    PREAPPROVED_LIST.append("git-scm.com")
    PREAPPROVED_LIST.append("nginx.org")
    PREAPPROVED_LIST.append("httpd.apache.org")
    PREAPPROVED_LIST.append("platform.claude.com")
    PREAPPROVED_LIST.append("code.claude.com")
    PREAPPROVED_LIST.append("modelcontextprotocol.io")
    PREAPPROVED_LIST.append("github.com")
    PREAPPROVED_LIST.append("developer.aliyun.com")
    PREAPPROVED_LIST.append("cloud.tencent.com")
    PREAPPROVED_LIST.append("docs.pingcode.com")
    PREAPPROVED_LIST.append("wiki.archlinuxcn.org")
    PREAPPROVED_LIST.append("oi-wiki.org")
    PREAPPROVED_LIST.append("arxiv.org")
    PREAPPROVED_LIST.append("wikipedia.zyhorg.ac.cn")
    PREAPPROVED_LIST.append("cn.bing.com")
    PREAPPROVED_LIST.append("www.so.com")
    PREAPPROVED_LIST.append("www.sogou.com")
}

function IsDomainPreapproved(domain) {
    if not _PREAPPROVED_INIT {
        InitPreapproved()
    }
    d = domain.lower()
    for approved : PREAPPROVED_LIST {
        if d == approved.lower() { return true }
        dotApproved = "." + approved.lower()
        if d.endsWith(dotApproved) { return true }
    }
    return false
}

function GetPreapprovedList() {
    if not _PREAPPROVED_INIT {
        InitPreapproved()
    }
    return PREAPPROVED_LIST
}
