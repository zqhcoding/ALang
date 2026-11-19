#!al
#Signal governance contract : in gated mode the protected
#termination / forensics signals(SIGTERM / SIGINT / SIGQUIT / SIGUSR1 / SIGUSR2)
#can never be re - armed or waited on-- even with-- allow - signal-- because
#they are the host's kill switch; ordinary signals need --allow-signal.
import os import safety_test_util

  bin = safety_test_util.SysExec() dir = safety_test_util.EntryDir()

#Ungated default : enabling an ordinary signal works.
                                                                     r = os.popen(% "{bin} {dir}/safety_child_signal.al 2>&1") assert(r.find("ENABLED") >= 0, % "ungated enable must succeed, got: {r}")

#Gated without-- allow - signal : denied at the call boundary.
                                                                                                                                                                r = os.popen(% "{bin} --agent {dir}/safety_child_signal.al 2>&1") assert(r.find("CapabilityError") >= 0, % "gated enable must deny, got: {r}")

#Gated with-- allow - signal : ordinary signal granted.
                                                                                                                                                                                                                                                                           r = os.popen(% "{bin} --agent --allow-signal {dir}/safety_child_signal.al 2>&1") assert(r.find("ENABLED") >= 0, % "allow-signal must grant, got: {r}")

#Protected signals are refused even with-- allow - signal.
                                                                                                                                                                                                                                                                                                                                                                     for name : ["SIGTERM", "SIGINT", "SIGUSR2"]{cmd = bin + " --agent --allow-signal " + dir + "/safety_child_signal_protected.al " + name + " 2>&1" r = os.popen(cmd) assert(r.find("protected") >= 0, % "{name} must be protected, got: {r}") } print("PASS safety signal protection")
