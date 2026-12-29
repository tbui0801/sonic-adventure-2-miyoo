"""mesh_fix.py FILE: collision/mesh.src marks the list's own address by negating it, and tells it from a mesh's by the
sign. That holds only at the console's addresses (0x8c...), so here the mark is bit 0, which no address uses."""
import sys
p = sys.argv[1]; s = open(p).read()
for old, new in (("L_collision_mesh_alloc_first:;\n    ST32(r4, r0);\n    r4 = -r4;", "L_collision_mesh_alloc_first:;\n    ST32(r4, r0);\n    r4 |= 1u;"),
                 ("L_mesh_release_last:;\n    t = (s32)r3 >= 0;", "L_mesh_release_last:;\n    t = r3 & 1u;"),
                 ("L_mesh_release_first:;\n    r3 = -r3;", "L_mesh_release_first:;\n    r3 &= ~1u;")):
    if s.count(old) != 1: sys.exit('mesh_fix.py: not found once: ' + old)
    s = s.replace(old, new)
open(p, 'w').write(s)
