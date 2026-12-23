# victim.al -- session 2: compiles the downstream findbar module fresh; the
# AUI modules come from the shared entry-directory cache. The class lives in
# the MODULE (the real downstream shape), the entry only drives it.
import fa/findbar.FindBar as DownFindBar

print("victim: " + str(DownFindBar().Chain()))
