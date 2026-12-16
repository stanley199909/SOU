import bpy, sys, bmesh
from mathutils.bvhtree import BVHTree
# Validation for the armored dummy's breastplate (2026-12-16).
# usage: blender -b --disable-autoexec -P validate_breastplate.py -- Medieval_Combat_Dummy.obj Breastplate.obj
# PASS needs all of:
#   1) no edge of the dummy (Torso / Hips / Head) crosses the steel        -> "dummy edges crossing steel: 0"
#   2) no dummy vertex lies inside the steel's solid                       -> "dummy verts inside steel: 0"
#   3) every dummy vertex is at least MIN_CLEARANCE from the steel surface -> "closest dummy vertex to steel" >= MIN_CLEARANCE
#   4) the plate is closed: 0 non-manifold edges
#   5) the plate's separate shells do not pass through each other         -> "shell edges crossing other shells: 0"
MIN_CLEARANCE = 0.005   # m

a = sys.argv[sys.argv.index("--") + 1:]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.wm.obj_import(filepath=a[0]); dummy = {o.name: o for o in bpy.context.scene.objects if o.type == 'MESH'}
bpy.ops.wm.obj_import(filepath=a[1]); plate = [o for o in bpy.context.scene.objects if o.name.startswith("Breastplate")][0]

bm = bmesh.new(); bm.from_mesh(plate.data); bm.transform(plate.matrix_world)
nonman = sum(1 for e in bm.edges if not e.is_manifold)
tree = BVHTree.FromBMesh(bm)

def inside(p):   # even-odd ray parity
    from mathutils import Vector
    d = Vector((0.37, 0.52, 0.77)).normalized(); o = p.copy(); n = 0
    while True:
        h = tree.ray_cast(o, d)
        if h[0] is None: return n % 2 == 1
        n += 1; o = h[0] + d * 1e-5

cross = 0; vin = 0; closest = 1e9
for name in ("Torso", "Hips", "Head"):
    o = dummy[name]
    vs = [o.matrix_world @ v.co for v in o.data.vertices]
    for e in o.data.edges:
        p0, p1 = vs[e.vertices[0]], vs[e.vertices[1]]
        d = p1 - p0; L = d.length
        if L > 1e-6 and tree.ray_cast(p0, d / L, L)[0] is not None: cross += 1
    for p in vs:
        loc, nrm, i, dist = tree.find_nearest(p)
        if loc is None: continue
        closest = min(closest, dist)
        if dist < 0.05 and inside(p): vin += 1

# shells against each other
shells = []
bm.verts.ensure_lookup_table()
seen = set()
for v in bm.verts:
    if v.index in seen: continue
    stack = [v]; comp = set()
    while stack:
        x = stack.pop()
        if x.index in comp: continue
        comp.add(x.index)
        for e in x.link_edges: stack.append(e.other_vert(x))
    seen |= comp; shells.append(comp)
shell_cross = 0
if len(shells) > 1:
    for si, comp in enumerate(shells):
        other = bmesh.new()
        for sj, c2 in enumerate(shells):
            if sj == si: continue
            faces = [f for f in bm.faces if f.verts[0].index in c2]
            for f in faces: other.faces.new([other.verts.new(v.co) for v in f.verts])
        if not other.faces: other.free(); continue
        t2 = BVHTree.FromBMesh(other)
        for e in bm.edges:
            if e.verts[0].index not in comp: continue
            p0, p1 = e.verts[0].co, e.verts[1].co; d = p1 - p0; L = d.length
            if L > 1e-6 and t2.ray_cast(p0, d / L, L)[0] is not None: shell_cross += 1
        other.free()

print("plate tris:", len(bm.faces), " shells:", len(shells), " non-manifold edges:", nonman)
print("dummy edges crossing steel:", cross)
print("dummy verts inside steel:", vin)
print("closest dummy vertex to steel: %.4f m (need >= %.3f)" % (closest, MIN_CLEARANCE))
print("shell edges crossing other shells:", shell_cross)
ok = cross == 0 and vin == 0 and closest >= MIN_CLEARANCE and nonman == 0 and shell_cross == 0
print("RESULT:", "PASS" if ok else "FAIL")
