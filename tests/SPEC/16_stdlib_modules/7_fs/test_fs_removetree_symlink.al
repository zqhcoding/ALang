#!al
# fs.removeTree on a path whose ROOT is a symbolic link must not delete the
# link's target tree. Intended behavior: removeTree either refuses a symlink
# root with a clear error (the shutil.rmtree precedent) or removes only the
# link itself; the target tree always survives either way.
#
# Observed (defect): FsRemoveTree (modules/fs/fs_adapter.cc) resolves the
# path through weakly_canonical first and hands the resolved target to
# std::filesystem::remove_all, so the removal follows the link and deletes
# the target tree wholesale. The symlink itself survives as a dangling link
# and removeTree reports success.
#
# Measured impact: a downstream test fixture that cleans a same-named /tmp
# path before recreating it deleted an entire sibling checkout of the
# workspace twice (2026-11-26, 2026-11-27), because a symlink at the fixture
# path pointed at the checkout.
#
# Setup (the stdlib cannot create symlinks):
#   ln -sfn /tmp/spec_removetree_link_victim /tmp/spec_removetree_link
import fs

victim = "/tmp/spec_removetree_link_victim"
link = "/tmp/spec_removetree_link"

assert(fs.isLink(link), "setup missing: ln -sfn /tmp/spec_removetree_link_victim /tmp/spec_removetree_link")

if fs.exists(victim) {
    fs.removeTree(victim)
}
fs.mkDir(victim + "/deep", true, false)
fs.writeFile(victim + "/deep/data.txt", "precious")
fs.writeFile(victim + "/keep.txt", "precious")

fs.removeTree(link)

# Intended: whatever removeTree did to the link, the target tree survives.
assert(fs.exists(victim), "victim tree deleted: removeTree dereferenced the symlink root")
assert(fs.exists(victim + "/deep/data.txt"), "victim content deleted through the symlink root")
assert(fs.isLink(link), "symlink root unexpectedly removed along with the target")

print("removeTree kept the symlink target intact")
fs.removeFile(link)
if fs.exists(victim) {
    fs.removeTree(victim)
}
