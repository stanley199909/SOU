import bpy, sys, math, bmesh, json
from mathutils import Vector, Matrix
from mathutils.bvhtree import BVHTree
# usage: blender -b --disable-autoexec -P fit.py -- armor.blend dummy.obj out_dir params.json
a = sys.argv[sys.argv.index("--") + 1:]
ARMOR_BLEND, DUMMY_OBJ, OUT, PARAMS = a
P = json.load(open(PARAMS))

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.wm.obj_import(filepath=DUMMY_OBJ)
dummy = {o.name: o for o in bpy.context.scene.objects if o.type == 'MESH'}
with bpy.data.libraries.load(ARMOR_BLEND, link=False) as (src, dst):
    dst.objects = ["Cube"]
armor = dst.objects[0]
bpy.context.scene.collection.objects.link(armor)
armor.name = "Breastplate"
vl = bpy.context.view_layer

def select_only(o):
    for x in bpy.context.scene.objects: x.select_set(False)
    o.select_set(True); vl.objects.active = o

def apply_all_mods(o):
    select_only(o)
    for m in list(o.modifiers):
        bpy.ops.object.modifier_apply(modifier=m.name)

apply_all_mods(armor)
# edges shared by 3+ faces (pauldrons hinged on the shell) make Solidify throw spikes: split them so each
# plate is its own shell
bm = bmesh.new(); bm.from_mesh(armor.data)
bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=P["merge"])
wire = [e for e in bm.edges if not e.link_faces]
if wire: bmesh.ops.delete(bm, geom=wire, context='EDGES')
multi = [e for e in bm.edges if len(e.link_faces) > 2]
print("SPLIT multi-face edges", len(multi))
if multi: bmesh.ops.split_edges(bm, edges=multi)
bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
bm.to_mesh(armor.data); bm.free(); armor.data.update()
COLORS = {"Metal014": (0.55, 0.57, 0.6, 1), "Metal016": (0.3, 0.32, 0.36, 1), "Metal036": (0.7, 0.6, 0.4, 1), "couro023": (0.45, 0.25, 0.1, 1)}
for m in armor.data.materials:
    if m and m.name in COLORS: m.diffuse_color = COLORS[m.name]

# 1) orient: armor left-right = its Y, up = Z, front/back = X. Dummy (after OBJ import): left-right X, up Z, front -Y.
armor.data.transform(Matrix.Rotation(math.radians(P["rot_z_deg"]), 4, 'Z'))
armor.data.update()

def verts_world(o):
    return [o.matrix_world @ v.co for v in o.data.vertices]

# 2) size: armor body (no pauldrons) vs dummy torso body (no arm stubs)
av = verts_world(armor)
body = [v for v in av if abs(v.x) < P["armor_body_half_x"]]
amin = Vector([min(v[i] for v in av) for i in range(3)]); amax = Vector([max(v[i] for v in av) for i in range(3)])
bxmin = min(v.x for v in body); bxmax = max(v.x for v in body)
bymin = min(v.y for v in body); bymax = max(v.y for v in body)
tv = verts_world(dummy["Torso"])
chest = [v for v in tv if abs(v.x) < P["dummy_body_half_x"] and P["chest_z0"] < v.z < P["chest_z1"]]
dxmin = min(v.x for v in chest); dxmax = max(v.x for v in chest)
dymin = min(v.y for v in chest); dymax = max(v.y for v in chest)
print("ARMOR body x", round(bxmin,3), round(bxmax,3), "y", round(bymin,3), round(bymax,3), "z", round(amin.z,3), round(amax.z,3))
print("DUMMY chest x", round(dxmin,3), round(dxmax,3), "y", round(dymin,3), round(dymax,3))
g = P["gap"]
sx = (dxmax - dxmin + 2*g) / (bxmax - bxmin) * P["loose"]
sy = (dymax - dymin + 2*g) / (bymax - bymin) * P["loose"]
sz = (P["top_z"] - P["bottom_z"]) / (amax.z - amin.z)
cx = (bxmin + bxmax) / 2; cy = (bymin + bymax) / 2
M = Matrix.Translation(((dxmin+dxmax)/2, (dymin+dymax)/2 + P["shift_y"], P["bottom_z"])) @ \
    Matrix.Diagonal((sx, sy, sz, 1)) @ Matrix.Translation((-cx, -cy, -amin.z))
armor.data.transform(M); armor.data.update()
print("SCALE", round(sx,4), round(sy,4), round(sz,4))

# 3) refine + push out of the dummy, then give it thickness (outward)
select_only(armor)
if P["subdiv"] > 0:
    m = armor.modifiers.new("sub", 'SUBSURF'); m.subdivision_type = 'SIMPLE'; m.levels = m.render_levels = P["subdiv"]
target = bpy.data.objects.new("wrapTarget", None)
# join torso+head into one target copy
tgt_me = bpy.data.meshes.new("tgt"); bm = bmesh.new()
for n in P["wrap_parts"]:
    t = bmesh.new(); t.from_mesh(dummy[n].data); t.transform(dummy[n].matrix_world)
    tmp = bpy.data.meshes.new("t"); t.to_mesh(tmp); bm.from_mesh(tmp); t.free()
bm.to_mesh(tgt_me); bm.free()
tgt = bpy.data.objects.new("wrapTarget", tgt_me); bpy.context.scene.collection.objects.link(tgt)
sw = armor.modifiers.new("wrap", 'SHRINKWRAP'); sw.target = tgt; sw.wrap_method = 'NEAREST_SURFACEPOINT'
sw.wrap_mode = 'OUTSIDE'; sw.offset = g
if P["smooth"] > 0:
    sm = armor.modifiers.new("smooth", 'CORRECTIVE_SMOOTH'); sm.iterations = P["smooth"]; sm.factor = 0.5
    sw2 = armor.modifiers.new("wrap2", 'SHRINKWRAP'); sw2.target = tgt; sw2.wrap_method = 'NEAREST_SURFACEPOINT'
    sw2.wrap_mode = 'OUTSIDE'; sw2.offset = g
so = armor.modifiers.new("solid", 'SOLIDIFY'); so.thickness = P["thick"]; so.offset = 1.0; so.use_rim = True; so.use_even_offset = False; so.solidify_mode = P.get("solid_mode", "EXTRUDE")
apply_all_mods(armor)
# normals outward / consistent, triangulate, merge
bm = bmesh.new(); bm.from_mesh(armor.data)
pass  # no merge here: the split plates must stay separate closed shells
bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
bmesh.ops.triangulate(bm, faces=bm.faces)
nonman = sum(1 for e in bm.edges if not e.is_manifold)
bm.to_mesh(armor.data); bm.free(); armor.data.update()
print("TRIS", len(armor.data.polygons), "non-manifold edges", nonman)

# 4) clearance check: armor verts inside the dummy, and dummy verts inside the armor
def inside_dist(points, obj_me_world):
    bm = bmesh.new(); bm.from_mesh(obj_me_world); tree = BVHTree.FromBMesh(bm)
    worst = 0.0; count = 0
    for p in points:
        hit = tree.find_nearest(p)
        if hit[0] is None: continue
        loc, nrm, idx, d = hit
        if (p - loc).dot(nrm) < 0:  # behind the surface = inside
            count += 1; worst = max(worst, d)
    bm.free(); return count, worst
c, w = inside_dist([armor.matrix_world @ v.co for v in armor.data.vertices], tgt_me)
print("CLEAR armor verts inside dummy:", c, "deepest", round(w,4))
dv = [dummy[n].matrix_world @ v.co for n in ("Torso", "Head") for v in dummy[n].data.vertices]
c, w = inside_dist(dv, armor.data)
print("CLEAR dummy verts inside armor shell:", c, "deepest", round(w,4))
bpy.data.objects.remove(tgt)

bpy.ops.wm.save_as_mainfile(filepath=OUT + "/fitted.blend")

# renders: dummy + armor
sc = bpy.context.scene
sc.render.engine = 'BLENDER_WORKBENCH'
sc.display.shading.light = 'STUDIO'; sc.display.shading.color_type = 'MATERIAL'
sc.render.resolution_x = sc.render.resolution_y = 512
cam = bpy.data.objects.new("cam", bpy.data.cameras.new("cam")); sc.collection.objects.link(cam); sc.camera = cam
cam.data.type = 'ORTHO'
c = Vector((0, 0, 1.1)); size = 1.2
for nm, d in (("front", (0, 1, 0)), ("side", (1, 0, 0)), ("back3q", (-0.7, -1, -0.3)), ("front3q", (0.8, 1, -0.4))):
    d = Vector(d).normalized()
    cam.location = c - d * 5
    cam.rotation_euler = d.to_track_quat('-Z', 'Y').to_euler()
    cam.data.ortho_scale = size; cam.data.clip_end = 20
    sc.render.filepath = f"{OUT}/fit_{nm}.png"
    bpy.ops.render.render(write_still=True)

