#!al
# Guard (macOS Seatbelt / Linux Landlock / Windows AppContainer): the sandbox
# policy's network mode is enforced. With net "none" an outbound connection to
# a loopback listener fails, with net "all" the same connection succeeds, and
# net "loopback" confines the sandbox to the loopback addresses (macOS); the
# backends that cannot scope TCP to the loopback fail closed (Linux, Windows).
import os
import sys
import path
import fs
import socket
import time

function SysExec() {
    return sys.executable
}

if sys.platform != "darwin" && sys.platform != "linux" && sys.platform != "windows" {
    print("SKIP safety sandbox network on this platform")
} else {
    bin = SysExec()
    dir = path.dirName(sys.argv[0])
    child = dir + "/sandbox_net_child.al"
    loopChild = dir + "/sandbox_loopback_child.al"
    scratch = os.mkTmpDir()
    real = fs.realpath(scratch).replace("\\", "/")
    rootReal = fs.realpath(path.dirName(path.dirName(path.dirName(bin)))).replace("\\", "/")

    port = 40000 + (os.pid() % 20000)
    listener = void
    attempts = 0
    while listener == void && attempts < 20 {
        try {
            listener = socket.tcpListen("127.0.0.1", port)
        } catch e {
            port = port + 1
        }
        attempts = attempts + 1
    }
    assert(listener != void, "no loopback port was available for the sandbox network probe")

    function PolicyPath(name, netMode) {
        policyPath = scratch + "/" + name
        if sys.platform == "darwin" {
            fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + real +
                                     "\"]},\"net\":\"" + netMode + "\",\"exec\":[\"/bin/sh\"]}")
        } else if sys.platform == "windows" {
            fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"" + real +
                                     "\"],\"write\":[\"" + real + "\"]},\"net\":\"" + netMode + "\"}")
        } else {
            fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"" + rootReal +
                                     "\",\"/usr\",\"/etc\",\"/proc\",\"/dev\",\"/sys\"],\"write\":[\"" + real +
                                     "\"]},\"net\":\"" + netMode + "\"}")
        }
        return policyPath

    }

    # A host whose kernel does not enable the Landlock LSM fail-closes every
    # policy (the filesystem rules cannot be enforced), so the network
    # assertions cannot run there.
    landlockEnabled = true
    if sys.platform == "linux" {
        probe = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("probe.json", "none") +
                         "\" --code \"print(1)\" 2>&1")
        landlockEnabled = probe.find("Landlock is unavailable") < 0
    }

    if !landlockEnabled {
        socket.tcpClose(listener)
        fs.removeTree(scratch)
        print("SKIP safety sandbox network: this kernel does not enable the Landlock LSM")
    } else if sys.platform == "windows" {
        # The AppContainer blocks loopback with and without the outbound
        # network capabilities (the documented platform limitation): net=none
        # and net=all must both fail the loopback connect, while the sandboxed
        # child itself runs fine under both policies.
        blocked = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("none.json", "none") + "\" \"" + child +
                           "\" " + str(port) + " blocked 2>&1")
        assert(blocked.find("NET-BLOCKED-OK") >= 0, "net none must block loopback in the container: " + blocked)
        allowed = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("all.json", "all") + "\" \"" + child +
                           "\" " + str(port) + " blocked 2>&1")
        assert(allowed.find("NET-BLOCKED-OK") >= 0, "net all must still block loopback in the container: " + allowed)
        # Loopback-only networking: the launcher enrolls the container's
        # loopback exemption, a machine-wide registration its token can only
        # write when elevated. A launcher without that token fails closed
        # with the elevation diagnostic; an elevated one must pass the
        # loopback connect inside the container.
        loopOut = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("loop.json", "loopback") + "\" \"" + child +
                           "\" " + str(port) + " allowed 2>&1")
        if loopOut.find("needs an elevated launcher") >= 0 {
            print("NOTE safety sandbox network: loopback enrollment needs an elevated launcher here")
        } else {
            assert(loopOut.find("NET-ALLOWED-OK") >= 0,
                   "an enrolled loopback mode must let the container reach the loopback listener: " + loopOut)
        }
        socket.tcpClose(listener)
        fs.removeTree(scratch)
        print("PASS safety sandbox network")
    } else {
        blocked = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("none.json", "none") + "\" \"" + child +
                           "\" " + str(port) + " blocked 2>&1")
        assert(blocked.find("NET-BLOCKED-OK") >= 0, "net none must block outbound connections: " + blocked)

        allowed = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("all.json", "all") + "\" \"" + child +
                           "\" " + str(port) + " allowed 2>&1")
        assert(allowed.find("NET-ALLOWED-OK") >= 0, "net all must allow outbound connections: " + allowed)
        # The parent's own listener owns the port (with the built-in echo
        # service); it must go away before the loopback section binds the
        # same address inside a sandbox.
        socket.tcpClose(listener)

        if sys.platform == "linux" {
            # Loopback mode is a network namespace holding nothing but the
            # loopback interface: a sandboxed server and client reach each
            # other on the loopback address, and an address outside the
            # loopback is unreachable. The host stays outside the namespace,
            # so both ends run inside the sandbox.
            loopPolicy = PolicyPath("loop.json", "loopback")
            inner = os.popen("\"" + bin + "\" --sandbox-os=\"" + loopPolicy + "\" \"" + loopChild + "\" self " +
                             str(port) + " 2>&1")
            assert(inner.find("LOOP-SELF-OK") >= 0, "loopback mode must carry traffic on the loopback address: " + inner)
            outer = os.popen("\"" + bin + "\" --sandbox-os=\"" + loopPolicy + "\" \"" + loopChild +
                             "\" connect 203.0.113.1 9 2>&1")
            assert(outer.find("CONNECT-DENIED") >= 0, "loopback mode must deny non-loopback connects: " + outer)
        }

        if sys.platform == "darwin" {
            # Loopback mode: a sandboxed server binds 127.0.0.1 and answers,
            # a sandboxed loopback connect succeeds, and a non-loopback
            # connect is denied by the sandbox.
            loopPolicy = PolicyPath("loop.json", "loopback")
            srv = os.spawn([bin, "--sandbox-os=" + loopPolicy, loopChild, "serve", str(port)])
            served = false
            lastErr = ""
            for i : range(40) {
                try {
                    conn = socket.tcpConnect("127.0.0.1", port, 5)
                    socket.tcpSend(conn, "ping")
                    reply = socket.tcpRecv(conn, 10)
                    socket.tcpClose(conn)
                    served = reply.find("LOOP-SERVE-OK") >= 0
                    lastErr = reply
                    break
                } catch e {
                    lastErr = type(e).name
                    time.sleep(0.2)
                }
            }
            assert(served, "a loopback-mode sandboxed server must answer: " + lastErr)

            inner = os.popen("\"" + bin + "\" --sandbox-os=\"" + loopPolicy + "\" \"" + loopChild + "\" connect 127.0.0.1 " +
                             str(port) + " 2>&1")
            assert(inner.find("CONNECT-ALLOWED") >= 0, "loopback mode must allow loopback connects: " + inner)

            outer = os.popen("\"" + bin + "\" --sandbox-os=\"" + loopPolicy + "\" \"" + loopChild +
                             "\" connect 203.0.113.1 9 2>&1")
            assert(outer.find("CONNECT-DENIED") >= 0, "loopback mode must deny non-loopback connects: " + outer)

            # The IPv6 loopback address belongs to the loopback mode as well:
            # a host listener on ::1 answers a sandboxed connect. This policy
            # carries no executable allowlist because the probe runs netcat.
            port6 = port + 1
            loop6Policy = scratch + "/loop6.json"
            fs.writeFile(loop6Policy, "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + real +
                                     "\"]},\"net\":\"loopback\"}")
            nc6 = os.spawn(["nc", "-6", "-l", "::1", str(port6)])
            time.sleep(0.3)
            inner6 = os.popen("\"" + bin + "\" --sandbox-os=\"" + loop6Policy + "\" \"" + loopChild + "\" connect6 " +
                              str(port6) + " 2>&1")
            assert(inner6.find("CONNECT6-ALLOWED") >= 0, "loopback mode must allow the ::1 loopback address: " + inner6)
            nc6.wait()
        }

        fs.removeTree(scratch)
        print("PASS safety sandbox network")
    }
}
